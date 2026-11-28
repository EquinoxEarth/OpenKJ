#include "dlgregularsingers.h"
#include "ui_dlgregularsingers.h"
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>
#include <QTimer>
#include <QMenu>
#include <QMessageBox>
#include <QHeaderView>


DlgRegularSingers::DlgRegularSingers(TableModelRotation *rotationModel, QWidget *parent) :
    QDialog(parent),
    ui(new Ui::DlgRegularSingers)
{
    ui->setupUi(this);
    m_settings.restoreWindowState(this);
    connect(&m_historySingersModel, &QAbstractItemModel::modelAboutToBeReset, this, [this] {
        m_selectedSingerBeforeReload = selectedSinger().historySingerId;
    });
    ui->tableViewRegulars->setModel(&m_historySingersModel);
    connect(&m_historySingersModel, &QAbstractItemModel::modelReset, this, [this] {
        auto *table = ui->tableViewRegulars;
        for (int row = 0; m_selectedSingerBeforeReload > 0 && row < m_historySingersModel.rowCount({}); ++row) {
            if (m_historySingersModel.index(row, 0).data().toInt() == m_selectedSingerBeforeReload) {
                table->selectRow(row);
                break;
            }
        }
        updateVenueAssignmentButton();
    });
    connect(ui->tableViewRegulars->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, &DlgRegularSingers::updateVenueAssignmentButton);
    connect(&m_historySingersModel, &TableModelHistorySingers::venuesChanged,
            this, &DlgRegularSingers::refreshVenueFilter);
    connect(ui->comboBoxVenueFilter, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0)
            return;
        const int venueId = ui->comboBoxVenueFilter->itemData(index).toInt();
        m_settings.setRegularSingerVenueFilter(venueId);
        m_historySingersModel.setVenueFilter(venueId);
    });
    ui->tableViewRegulars->setItemDelegate(&m_historySingersDelegate);
    ui->comboBoxAddPos->addItem("Fair");
    ui->comboBoxAddPos->addItem("Bottom");
    ui->comboBoxAddPos->addItem("Next");
    ui->comboBoxAddPos->setCurrentIndex(m_settings.lastSingerAddPositionType());
    connect(ui->comboBoxAddPos, qOverload<int>(&QComboBox::currentIndexChanged), &m_settings, &Settings::setLastSingerAddPositionType);
    m_rotModel = rotationModel;
    ui->tableViewRegulars->hideColumn(0);
    ui->tableViewRegulars->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    ui->tableViewRegulars->horizontalHeader()->resizeSection(3, 32);
    ui->tableViewRegulars->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    ui->tableViewRegulars->horizontalHeader()->resizeSection(4, 20);
    ui->tableViewRegulars->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed);
    ui->tableViewRegulars->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
}

DlgRegularSingers::~DlgRegularSingers()
{
    delete ui;
}

void DlgRegularSingers::regularsChanged()
{
    if (!m_venuesLoaded)
        refreshVenueFilter();
    m_historySingersModel.loadSingers();
}

okj::HistorySinger DlgRegularSingers::selectedSinger() const
{
    const auto rows = ui->tableViewRegulars->selectionModel()->selectedRows(0);
    return rows.isEmpty() ? okj::HistorySinger{} : m_historySingersModel.getSinger(rows.first().data().toInt());
}

void DlgRegularSingers::refreshVenueFilter()
{
    QString error;
    const auto venues = m_historySingersModel.venues(&error);
    if (!error.isEmpty()) {
        showHistoryEditError(error);
        return;
    }

    auto *filter = ui->comboBoxVenueFilter;
    const QSignalBlocker block(filter);
    filter->clear();
    filter->addItem(tr("All Singers"), 0);
    filter->addItem(tr("Unassigned"), -1);
    for (const auto &venue : venues)
        filter->addItem(venue.name, venue.id);
    const int savedIndex = filter->findData(m_settings.regularSingerVenueFilter());
    filter->setCurrentIndex(savedIndex >= 0 ? savedIndex : 0);
    const int venueId = filter->currentData().toInt();
    if (savedIndex < 0)
        m_settings.setRegularSingerVenueFilter(venueId);
    m_venuesLoaded = true;
    m_historySingersModel.setVenueFilter(venueId);
    updateVenueAssignmentButton();
}

void DlgRegularSingers::updateVenueAssignmentButton()
{
    const bool venuesExist = ui->comboBoxVenueFilter->count() > 2;
    ui->btnSingerVenues->setEnabled(venuesExist && selectedSinger().historySingerId > 0);
}

void DlgRegularSingers::on_btnManageVenues_clicked()
{
    QString error;
    const auto venues = m_historySingersModel.venues(&error);
    if (!error.isEmpty()) {
        showHistoryEditError(error);
        return;
    }

    QDialog dialog(this);
    dialog.setWindowModality(Qt::WindowModal);
    dialog.setObjectName("manageVenuesDialog");
    dialog.setWindowTitle(tr("Manage Venues"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *list = new QListWidget(&dialog);
    list->setObjectName("managedVenueList");
    layout->addWidget(list);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *add = buttons->addButton(tr("Add…"), QDialogButtonBox::ActionRole);
    add->setObjectName("btnAddVenue");
    auto *edit = buttons->addButton(tr("Edit…"), QDialogButtonBox::ActionRole);
    auto *remove = buttons->addButton(tr("Remove…"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    connect(list, &QListWidget::currentItemChanged, &dialog, [edit, remove](QListWidgetItem *current) {
        edit->setEnabled(current != nullptr);
        remove->setEnabled(current != nullptr);
    });
    const auto populateList = [list](const QList<TableModelHistorySingers::Venue> &entries, int selectedId) {
        list->clear();
        for (const auto &venue : entries) {
            const auto label = venue.tag.isEmpty() ? venue.name : QStringLiteral("%1 [%2]").arg(venue.name, venue.tag);
            auto *item = new QListWidgetItem(label, list);
            item->setData(Qt::UserRole, venue.id);
            item->setData(Qt::UserRole + 1, venue.name);
            item->setData(Qt::UserRole + 2, venue.tag);
            if (venue.id == selectedId)
                list->setCurrentItem(item);
        }
        if (!list->currentItem() && list->count())
            list->setCurrentRow(0);
    };
    edit->setEnabled(false);
    remove->setEnabled(false);
    populateList(venues, ui->comboBoxVenueFilter->currentData().toInt());

    connect(&m_historySingersModel, &TableModelHistorySingers::venuesChanged, &dialog, [this, &dialog, list, populateList] {
        const auto *current = list->currentItem();
        const int selectedId = current ? current->data(Qt::UserRole).toInt() : 0;
        QString readError;
        const auto entries = m_historySingersModel.venues(&readError);
        if (readError.isEmpty())
            populateList(entries, selectedId);
        else
            showHistoryEditError(readError, &dialog);
    });
    const auto editVenue = [this, &dialog](int id, const QString &initialName, const QString &initialTag) {
        QDialog editor(&dialog);
        editor.setObjectName("venueEditor");
        editor.setWindowTitle(id > 0 ? tr("Edit Venue") : tr("Add Venue"));
        auto *form = new QFormLayout(&editor);
        auto *name = new QLineEdit(initialName, &editor);
        name->setObjectName("venueName");
        form->addRow(tr("Venue &name"), name);
        auto *tag = new QLineEdit(initialTag, &editor);
        tag->setObjectName("venueTag");
        tag->setPlaceholderText(tr("e.g. LEG"));
        form->addRow(tr("&Tag (optional)"), tag);
        auto *actions = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &editor);
        form->addRow(actions);
        connect(actions, &QDialogButtonBox::rejected, &editor, &QDialog::reject);
        connect(actions, &QDialogButtonBox::accepted, &editor, [&] {
            const auto saveError = m_historySingersModel.saveVenue(name->text(), id, tag->text());
            if (saveError.isEmpty())
                editor.accept();
            else
                showHistoryEditError(saveError, &editor);
        });
        name->setFocus();
        editor.exec();
    };
    connect(add, &QPushButton::clicked, &dialog, [editVenue] { editVenue(0, {}, {}); });
    connect(edit, &QPushButton::clicked, &dialog, [list, editVenue] {
        if (const auto *current = list->currentItem())
            editVenue(current->data(Qt::UserRole).toInt(), current->data(Qt::UserRole + 1).toString(),
                      current->data(Qt::UserRole + 2).toString());
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        const auto *current = list->currentItem();
        if (!current)
            return;
        const int venueId = current->data(Qt::UserRole).toInt();
        QMessageBox confirm(QMessageBox::Question, tr("Remove Venue"), tr("Remove %1?").arg(current->data(Qt::UserRole + 1).toString()),
                            QMessageBox::Yes | QMessageBox::Cancel, &dialog);
        confirm.setTextFormat(Qt::PlainText);
        confirm.setInformativeText(tr("Singers and their song history are kept. Their assignment to this venue is removed."));
        confirm.setDefaultButton(QMessageBox::Cancel);
        if (confirm.exec() == QMessageBox::Yes)
            showHistoryEditError(m_historySingersModel.deleteVenue(venueId), &dialog);
    });
    dialog.resize(380, 270);
    dialog.exec();
    restoreFocusAfterVenueDialog(ui->btnManageVenues);
}

void DlgRegularSingers::on_btnSingerVenues_clicked()
{
    const auto singer = selectedSinger();
    if (singer.historySingerId > 0)
        editSingerVenues(singer);
}

void DlgRegularSingers::editSingerVenues(const okj::HistorySinger &singer)
{
    QString error;
    const auto venues = m_historySingersModel.venues(&error);
    if (!error.isEmpty()) {
        showHistoryEditError(error);
        return;
    }
    const auto assigned = m_historySingersModel.singerVenueIds(singer.historySingerId, &error);
    if (!error.isEmpty()) {
        showHistoryEditError(error);
        return;
    }

    QDialog dialog(this);
    dialog.setWindowModality(Qt::WindowModal);
    dialog.setObjectName("singerVenuesDialog");
    dialog.setWindowTitle(tr("Singer Venues"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *label = new QLabel(tr("Choose the venues for %1.").arg(singer.name), &dialog);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    layout->addWidget(label);
    auto *list = new QListWidget(&dialog);
    list->setObjectName("singerVenueList");
    for (const auto &venue : venues) {
        auto *item = new QListWidgetItem(venue.name, list);
        item->setData(Qt::UserRole, venue.id);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(assigned.contains(venue.id) ? Qt::Checked : Qt::Unchecked);
    }
    layout->addWidget(list);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        QList<int> ids;
        for (int row = 0; row < list->count(); ++row) {
            const auto *item = list->item(row);
            if (item->checkState() == Qt::Checked)
                ids.append(item->data(Qt::UserRole).toInt());
        }
        const auto saveError = m_historySingersModel.setSingerVenues(singer, ids);
        if (saveError.isEmpty())
            dialog.accept();
        else
            showHistoryEditError(saveError, &dialog);
    });
    dialog.resize(360, 260);
    dialog.exec();
    restoreFocusAfterVenueDialog(ui->btnSingerVenues);
}

void DlgRegularSingers::restoreFocusAfterVenueDialog(QWidget *control)
{
    // Let Qt close the child window before reactivating this dialog.
    QTimer::singleShot(0, this, [this, control] {
        if (!isVisible())
            return;
        raise();
        activateWindow();
        (control->isEnabled() ? control : ui->tableViewRegulars)->setFocus(Qt::OtherFocusReason);
    });
}

void DlgRegularSingers::on_btnClose_clicked()
{
    close();
}

void DlgRegularSingers::on_tableViewRegulars_clicked(const QModelIndex &index)
{
    if (index.column() == 3) {
        on_tableViewRegulars_doubleClicked(index);
        return;
    }
    if (index.column() != 4)
        return;

    const auto singer = m_historySingersModel.getSinger(index.siblingAtColumn(0).data().toInt());
    if (singer.historySingerId <= 0)
        return;

    QMessageBox confirm(QMessageBox::Warning, tr("Delete singer history"),
                        tr("Delete all song history for %1?").arg(singer.name),
                        QMessageBox::Yes | QMessageBox::Cancel, this);
    confirm.setTextFormat(Qt::PlainText);
    confirm.setInformativeText(tr("This permanently removes the singer and their song history."));
    confirm.setDefaultButton(QMessageBox::Cancel);
    if (confirm.exec() == QMessageBox::Yes)
        showHistoryEditError(m_historySingersModel.deleteHistory(singer));
}

void DlgRegularSingers::on_tableViewRegulars_customContextMenuRequested(const QPoint &pos)
{
    const auto index = ui->tableViewRegulars->indexAt(pos);
    const auto singer = m_historySingersModel.getSinger(index.siblingAtColumn(0).data().toInt());
    if (singer.historySingerId <= 0)
        return;

    QMenu contextMenu(this);
    auto *viewHistory = contextMenu.addAction(tr("View History"), this, [this, singer] {
        emit viewHistoryRequested(singer.historySingerId, singer.name);
    });
    viewHistory->setObjectName("actionViewRegularHistory");
    contextMenu.addSeparator();
    contextMenu.addAction(tr("Rename"), this, [this, singer] { renameHistorySinger(singer); });
    if (ui->comboBoxVenueFilter->count() > 2)
        contextMenu.addAction(tr("Singer Venues…"), this, [this, singer] { editSingerVenues(singer); });
    contextMenu.exec(QCursor::pos());
}

void DlgRegularSingers::renameHistorySinger(const okj::HistorySinger &singer)
{
    bool accepted;
    const auto name = QInputDialog::getText(this, tr("Rename history singer"), tr("New name:"), QLineEdit::Normal,
                                            singer.name, &accepted).trimmed();
    if (!accepted || name == singer.name)
        return;

    int rotationSingerId = -1;
    if (!name.isEmpty()) {
        const auto matching = m_rotModel->getSingerByName(singer.name);
        if (matching.isValid()) {
            const auto answer = QMessageBox::question(this, tr("Rename matching rotation singer?"),
                tr("This singer is in the rotation. Choose Yes to rename both, or No to rename only the history."),
                QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Yes);
            if (answer == QMessageBox::Cancel)
                return;
            if (answer == QMessageBox::Yes)
                rotationSingerId = matching.id;
        }
    }

    const auto error = m_historySingersModel.rename(singer, name, rotationSingerId);
    if (!error.isEmpty()) {
        showHistoryEditError(error);
        return;
    }
    if (rotationSingerId > 0) {
        m_rotModel->loadData();
        emit rotationSingerRenamed(rotationSingerId, name);
    }
}

void DlgRegularSingers::showHistoryEditError(const QString &error, QWidget *parent)
{
    if (error.isEmpty())
        return;
    auto *notice = new QMessageBox(QMessageBox::Warning, tr("Regular Singers edit failed"), error,
                                   QMessageBox::Ok, parent ? parent : this);
    notice->setTextFormat(Qt::PlainText);
    notice->setAttribute(Qt::WA_DeleteOnClose);
    notice->open();
}

void DlgRegularSingers::on_lineEditSearch_textChanged(const QString &filter)
{
    m_historySingersModel.filter(filter);
}

void DlgRegularSingers::on_tableViewRegulars_doubleClicked(const QModelIndex &index)
{
    const auto singerName = index.siblingAtColumn(1).data().toString();
    if (singerName.isEmpty())
        return;
    if (m_rotModel->pausedSingerExists(singerName)) {
        QMessageBox::warning(this, tr("Singer paused"), tr("Resume this singer from the Paused list."));
        return;
    }
    const auto matching = m_rotModel->getSingerByName(singerName, Qt::CaseInsensitive);
    if (matching.isValid() || m_rotModel->singerExists(singerName)) {
        if (!matching.isValid() || !m_rotModel->regularHistoryMatches(singerName, matching.name)) {
            QMessageBox::warning(this, tr("Singer name conflict"),
                                 tr("This name matches a different or ambiguous singer in the rotation. Use distinct names to keep their histories separate."));
            return;
        }
        if (matching.regular) {
            QMessageBox::information(this, tr("Regular singer already loaded"),
                                     tr("This regular singer is already in the rotation."));
            return;
        }
        const auto answer = QMessageBox::question(this, tr("Use saved singer history?"),
            tr("A singer with this name is in the rotation. Load this regular's history for them?"),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);
        if (answer == QMessageBox::Yes) {
            const auto &current = m_rotModel->getSinger(matching.id);
            if (!current.isValid() || current.name != matching.name ||
                !m_rotModel->regularHistoryMatches(singerName, current.name)) {
                QMessageBox::warning(this, tr("Singer changed"), tr("The matching singer changed while the prompt was open. Try again."));
                return;
            }
            m_rotModel->singerMakeRegular(matching.id);
        }
        return;
    }
    if ((ui->comboBoxAddPos->currentIndex() == 2) && (m_rotModel->currentSinger() != -1))
        m_rotModel->singerAdd(singerName, m_rotModel->ADD_NEXT, true);
    else if ((ui->comboBoxAddPos->currentIndex() == 0) && (m_rotModel->currentSinger() != -1))
        m_rotModel->singerAdd(singerName, m_rotModel->ADD_FAIR, true);
    else
        m_rotModel->singerAdd(singerName, m_rotModel->ADD_BOTTOM, true);
}


void DlgRegularSingers::closeEvent([[maybe_unused]]QCloseEvent *event)
{
    m_settings.saveWindowState(this);
    hide();
}

void DlgRegularSingers::toggleVisibility() {
    if (!isVisible())
        ui->comboBoxAddPos->setCurrentIndex(m_settings.lastSingerAddPositionType());
    setVisible(!isVisible());

}
