#include "dlgregularsingers.h"
#include "ui_dlgregularsingers.h"
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QHeaderView>


DlgRegularSingers::DlgRegularSingers(TableModelRotation *rotationModel, QWidget *parent) :
    QDialog(parent),
    ui(new Ui::DlgRegularSingers)
{
    ui->setupUi(this);
    m_settings.restoreWindowState(this);
    ui->tableViewRegulars->setModel(&m_historySingersModel);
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
    m_historySingersModel.loadSingers();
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
    contextMenu.addAction(tr("Rename"), this, [this, singer] { renameHistorySinger(singer); });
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

void DlgRegularSingers::showHistoryEditError(const QString &error)
{
    if (error.isEmpty())
        return;
    auto *notice = new QMessageBox(QMessageBox::Warning, tr("History edit failed"), error, QMessageBox::Ok, this);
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
    QString singerName = index.sibling(index.row(), 1).data().toString();
    if (m_rotModel->pausedSingerExists(singerName)) {
        QMessageBox::warning(this, tr("Singer paused"), tr("Resume this singer from the Paused list."));
        return;
    }
    if (m_rotModel->singerExists(singerName))
    {
        if (m_rotModel->getSingerByName(singerName).regular)
        {
            QMessageBox::warning(this, "This regular singer is already in the rotation",
                                 "This regular singer already exists in the current rotation.\n\nAction cancelled.");
            return;
        }
        auto answer = QMessageBox::question(this,
                                            "A singer by this name already exists in the rotation",
                                            "A singer with this name is currently in the rotation, but they aren't marked as a regular.\n"
                                            "Would you like load this regular's song history for the matching rotation singer?",
                                            QMessageBox::StandardButtons(QMessageBox::Yes|QMessageBox::Cancel),
                                            QMessageBox::Yes
                                            );
        if (answer == QMessageBox::Yes)
        {
            m_rotModel->singerMakeRegular(m_rotModel->getSingerByName(singerName).id);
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
