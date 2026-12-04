#include "librarytab.h"
#include "settings.h"
#include <QAbstractTableModel>
#include <QCheckBox>
#include <QDesktopServices>
#include <QDropEvent>
#include <QFileInfo>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSet>
#include <QShowEvent>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QSqlDatabase>
#include <QStyle>
#include <QTabWidget>
#include <QTableView>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>

template<typename Row>
class LibraryListModel : public QAbstractTableModel
{
public:
    using Cell = std::function<QVariant(const Row &, int)>;
    LibraryListModel(QStringList headers, Cell cell, QObject *parent)
        : QAbstractTableModel(parent), m_headers(std::move(headers)), m_cell(std::move(cell)) {}

    int rowCount(const QModelIndex &parent) const override { return parent.isValid() ? 0 : m_rows.size(); }
    int columnCount(const QModelIndex &parent) const override { return parent.isValid() ? 0 : m_headers.size(); }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::ToolTipRole))
            return {};
        return m_cell(m_rows.at(index.row()), index.column());
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole)
            return m_headers.value(section);
        return QAbstractTableModel::headerData(section, orientation, role);
    }
    void setRows(QList<Row> rows)
    {
        beginResetModel();
        m_rows = std::move(rows);
        endResetModel();
    }
    void updateColumn(int column)
    {
        if (!m_rows.isEmpty())
            emit dataChanged(index(0, column), index(m_rows.size() - 1, column));
    }
    [[nodiscard]] const QList<Row> &rows() const { return m_rows; }
    [[nodiscard]] const Row *row(int index) const
    {
        return index >= 0 && index < m_rows.size() ? &m_rows.at(index) : nullptr;
    }

private:
    QStringList m_headers;
    Cell m_cell;
    QList<Row> m_rows;
};

namespace {
using okj::LibraryTrackIssue;
using okj::LibraryVersionGroup;
enum CompanyRole { CompanyPrefix = Qt::UserRole, CompanyName };

QString companyPrefix(const QTreeWidgetItem *item)
{
    return item->data(0, CompanyPrefix).toString();
}

bool isCompanyFolder(const QTreeWidgetItem *item)
{
    return companyPrefix(item).isEmpty();
}

QTreeWidgetItem *makeCompanyItem(const QString &name, const QString &prefix = {})
{
    auto *item = new QTreeWidgetItem;
    item->setData(0, CompanyName, name);
    item->setData(0, CompanyPrefix, prefix);
    if (!prefix.isEmpty())
        item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled);
    return item;
}

QStringList companyPrefixes(const QTreeWidgetItem *item)
{
    if (!isCompanyFolder(item))
        return {companyPrefix(item)};

    QStringList prefixes;
    for (int i = 0; i < item->childCount(); ++i)
        prefixes.append(companyPrefix(item->child(i)));
    return prefixes;
}

QList<QTreeWidgetItem *> selectedCompanyItems(QTreeWidget *tree, bool prefixesOnly = false)
{
    QList<QTreeWidgetItem *> items;
    for (QTreeWidgetItemIterator it(tree, QTreeWidgetItemIterator::Selected); *it; ++it) {
        auto *item = *it;
        if (prefixesOnly ? !isCompanyFolder(item) : !(item->parent() && item->parent()->isSelected()))
            items.append(item);
    }
    return items;
}

void reparentCompanyPrefixes(QTreeWidget *tree, const QList<QTreeWidgetItem *> &items, QTreeWidgetItem *destination)
{
    for (auto *item : items) {
        auto *parent = item->parent() ? item->parent() : tree->invisibleRootItem();
        if (parent == destination)
            continue;
        parent->removeChild(item);
        destination->addChild(item);
        item->setSelected(true);
    }
    if (destination != tree->invisibleRootItem())
        destination->setExpanded(true);
}

class CompanyPriorityTree : public QTreeWidget
{
public:
    using QTreeWidget::QTreeWidget;
    std::function<void()> orderChanged;

protected:
    void dragMoveEvent(QDragMoveEvent *event) override
    {
        QTreeWidget::dragMoveEvent(event);
        if (event->isAccepted() && !dropTarget(event->position().toPoint(), selectedCompanyItems(this)))
            event->ignore();
    }

    void dropEvent(QDropEvent *event) override
    {
        const auto selected = selectedItems();
        const auto items = selectedCompanyItems(this);
        const auto destination = dropTarget(event->position().toPoint(), items);
        if (event->source() != this || !destination) {
            event->ignore();
            return;
        }

        auto *current = currentItem();
        auto *root = invisibleRootItem();
        auto *parent = destination->parent;
        int row = destination->row;
        {
            const QSignalBlocker blocker(this);
            QList<bool> expanded;
            for (auto *item : items) {
                auto *oldParent = item->parent() ? item->parent() : root;
                if (oldParent == parent && oldParent->indexOfChild(item) < row)
                    --row;
                expanded.append(item->isExpanded());
                oldParent->removeChild(item);
            }
            parent->insertChildren(row, items);
            if (parent != root)
                parent->setExpanded(true);
            for (qsizetype i = 0; i < items.size(); ++i)
                items.at(i)->setExpanded(expanded.at(i));
            setCurrentItem(current, 0, QItemSelectionModel::NoUpdate);
            for (auto *item : selected)
                item->setSelected(true);
        }
        // An accepted internal move tells QTreeWidget to finish the drag without
        // moving the items again or removing the original selection.
        event->setDropAction(Qt::MoveAction);
        event->accept();
        QTreeWidget::dropEvent(event);
        orderChanged();
    }

private:
    struct DropTarget {
        QTreeWidgetItem *parent;
        int row;
    };

    std::optional<DropTarget> dropTarget(const QPoint &point, const QList<QTreeWidgetItem *> &items)
    {
        if (items.isEmpty() || !viewport()->rect().contains(point))
            return std::nullopt;
        auto *root = invisibleRootItem();
        auto *target = itemAt(point);
        if (!target)
            return DropTarget{root, root->childCount()};

        const auto position = dropIndicatorPosition();
        if (position == OnViewport)
            return std::nullopt;
        auto *folder = position == OnItem ? target : target->parent();
        if (folder && (!isCompanyFolder(folder) || std::any_of(items.cbegin(), items.cend(), isCompanyFolder)))
            return std::nullopt;

        auto *parent = folder ? folder : root;
        const int row = position == OnItem ? parent->childCount()
            : parent->indexOfChild(target) + (position == BelowItem ? 1 : 0);
        return DropTarget{parent, row};
    }
};

constexpr int RepeatColumn = 3;

class DuplicateGroupFilter : public QSortFilterProxyModel
{
public:
    explicit DuplicateGroupFilter(LibraryListModel<LibraryVersionGroup> *source, QObject *parent)
        : QSortFilterProxyModel(parent), m_source(source)
    {
        setSourceModel(source);
        setSortCaseSensitivity(Qt::CaseInsensitive);
    }

    void setCriteria(const QString &text, bool repeats)
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        beginFilterChange();
#endif
        m_terms = text.normalized(QString::NormalizationForm_KC).toCaseFolded().simplified().split(u' ', Qt::SkipEmptyParts);
        m_repeats = repeats;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        endFilterChange(Direction::Rows);
#else
        invalidateRowsFilter();
#endif
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if (section == RepeatColumn && orientation == Qt::Horizontal && role == Qt::ToolTipRole)
            return LibraryTab::tr("Two or more versions share the same company prefix.");
        return QSortFilterProxyModel::headerData(section, orientation, role);
    }

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &) const override
    {
        const auto *group = m_source->row(sourceRow);
        if (m_repeats && !group->hasSameCompanyRepeat)
            return false;
        if (m_terms.isEmpty())
            return true;
        const auto name = (group->artist + u' ' + group->title)
            .normalized(QString::NormalizationForm_KC).toCaseFolded().simplified();
        return std::all_of(m_terms.cbegin(), m_terms.cend(), [&name](const QString &term) {
            return name.contains(term);
        });
    }

private:
    LibraryListModel<LibraryVersionGroup> *m_source;
    QStringList m_terms;
    bool m_repeats{};
};

QTableView *makeTable(QWidget *parent, const QString &label)
{
    auto *view = new QTableView(parent);
    view->setAccessibleName(label);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setAlternatingRowColors(true);
    view->setWordWrap(false);
    view->verticalHeader()->hide();
    view->horizontalHeader()->setStretchLastSection(true);
    return view;
}

int selectedRow(const QTableView *view)
{
    const auto rows = view->selectionModel()->selectedRows();
    return rows.isEmpty() ? -1 : rows.constFirst().row();
}

QString displayNumber(qsizetype value)
{
    return QLocale().toString(qlonglong(value));
}

QString suggestedAction(LibraryTrackIssue issue)
{
    switch (issue) {
    case LibraryTrackIssue::SourceUnavailable:
        return LibraryTab::tr("Reconnect the source and recheck");
    case LibraryTrackIssue::FileMissing:
        return LibraryTab::tr("Locate the file or restore it from backup");
    case LibraryTrackIssue::MissingAudio:
    case LibraryTrackIssue::EmptyAudio:
    case LibraryTrackIssue::UnreadableAudio:
        return LibraryTab::tr("Find or replace the matching audio");
    case LibraryTrackIssue::FileUnreadable:
        return LibraryTab::tr("Check file access, then recheck");
    case LibraryTrackIssue::FileEmpty:
    case LibraryTrackIssue::InvalidArchive:
        return LibraryTab::tr("Replace the file from a working copy");
    case LibraryTrackIssue::PlaybackFailed:
        return LibraryTab::tr("Recheck the file and try playback again");
    default:
        return LibraryTab::tr("Recheck or restore the track");
    }
}

} // namespace

LibraryTab::LibraryTab(const QSqlDatabase &database, Settings &settings, QWidget *parent)
    : QWidget(parent), m_connectionName(database.connectionName()), m_databasePath(database.databaseName()),
      m_settings(settings)
{
    setObjectName("libraryTab");
    m_pool.setMaxThreadCount(1);
    m_pool.setThreadPriority(QThread::LowPriority);

    auto *layout = new QVBoxLayout(this);
    auto *top = new QHBoxLayout;
    m_summary = new QLabel(tr("Library counts load when you open this tab."), this);
    m_summary->setWordWrap(true);
    top->addWidget(m_summary, 1);
    m_refreshButton = new QPushButton(tr("Refresh"), this);
    top->addWidget(m_refreshButton);
    auto *manage = new QPushButton(tr("Manage Sources…"), this);
    top->addWidget(manage);
    layout->addLayout(top);

    auto *workspace = new QSplitter(Qt::Horizontal, this);
    workspace->setChildrenCollapsible(false);
    auto *pages = new QTabWidget(workspace);
    pages->setObjectName("libraryWorkTabs");
    pages->addTab(makeDuplicatesPage(), tr("Duplicates"));
    pages->addTab(makeProblemsPage(), tr("Problem Files"));
    workspace->addWidget(pages);
    workspace->addWidget(makeCompaniesPanel());
    workspace->setStretchFactor(0, 1);
    workspace->setSizes({720, 250});
    layout->addWidget(workspace, 1);
    auto *status = new QHBoxLayout;
    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_status->setTextFormat(Qt::PlainText);
    status->addWidget(m_status, 1);
    m_cancelButton = new QPushButton(tr("Cancel"), this);
    status->addWidget(m_cancelButton);
    layout->addLayout(status);

    connect(m_refreshButton, &QPushButton::clicked, this, &LibraryTab::invalidate);
    connect(manage, &QPushButton::clicked, this, &LibraryTab::manageSourcesRequested);
    connect(m_cancelButton, &QPushButton::clicked, this, [this] {
        if (m_cancel)
            m_cancel->store(true);
        m_cancelButton->setEnabled(false);
    });
    connect(&m_watcher, &QFutureWatcher<JobResult>::finished, this, &LibraryTab::finishJob);
    updateActions();
}

LibraryTab::~LibraryTab()
{
    if (m_cancel)
        m_cancel->store(true);
    m_pool.waitForDone();
}

QWidget *LibraryTab::makeDuplicatesPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    m_duplicateCounts = new QLabel(page);
    m_duplicateCounts->setWordWrap(true);
    layout->addWidget(m_duplicateCounts);
    auto *filterBar = new QHBoxLayout;
    auto *search = new QLineEdit(page);
    search->setPlaceholderText(tr("Find artist or title"));
    search->setAccessibleName(tr("Find duplicate songs"));
    search->setClearButtonEnabled(true);
    filterBar->addWidget(search, 1);
    auto *repeats = new QCheckBox(tr("Same company prefix only"), page);
    filterBar->addWidget(repeats);
    layout->addLayout(filterBar);

    auto *splitter = new QSplitter(Qt::Vertical, page);
    splitter->setChildrenCollapsible(false);
    m_groups = makeTable(splitter, tr("Songs with multiple versions"));
    m_versionModel = new LibraryListModel<okj::LibraryVersion>(
        {tr("SongID"), tr("Company prefix"), tr("Exact copies"), tr("Path")},
        [this](const auto &version, int column) -> QVariant {
            switch (column) {
            case 0: return version.songIdText;
            case 1: return version.company;
            case 2: return m_copyStatus.value(version.songId);
            default: return version.path;
            }
        }, this);
    m_groupModel = new LibraryListModel<LibraryVersionGroup>(
        {tr("Artist"), tr("Title"), tr("Versions"), tr("Repeat")},
        [this](const auto &group, int column) -> QVariant {
            switch (column) {
            case 0: return group.artist;
            case 1: return group.title;
            case 2: return int(group.versions.size());
            default: return group.hasSameCompanyRepeat ? tr("Yes") : QString{};
            }
        }, this);
    auto *filter = new DuplicateGroupFilter(m_groupModel, this);
    m_groupFilter = filter;
    m_groups->setModel(filter);
    m_groups->setSortingEnabled(true);
    m_groups->sortByColumn(0, Qt::AscendingOrder);
    m_groups->setColumnWidth(0, 175);
    auto *groupHeader = m_groups->horizontalHeader();
    groupHeader->setStretchLastSection(false);
    groupHeader->setSectionResizeMode(1, QHeaderView::Stretch);
    groupHeader->setResizeContentsPrecision(0);
    groupHeader->setSectionResizeMode(RepeatColumn, QHeaderView::ResizeToContents);
    auto *filterTimer = new QTimer(page);
    filterTimer->setSingleShot(true);
    filterTimer->setInterval(150);
    const auto applyCriteria = [filter, search, repeats] {
        filter->setCriteria(search->text(), repeats->isChecked());
    };
    connect(search, &QLineEdit::textChanged, filterTimer, qOverload<>(&QTimer::start));
    connect(filterTimer, &QTimer::timeout, page, applyCriteria);
    connect(repeats, &QCheckBox::toggled, page, applyCriteria);

    m_versions = makeTable(splitter, tr("Versions of the selected song"));
    m_versions->setModel(m_versionModel);
    m_versions->setColumnWidth(1, 130);
    m_versions->setColumnWidth(2, 140);
    splitter->addWidget(m_groups);
    splitter->addWidget(m_versions);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);
    connect(m_groups->selectionModel(), &QItemSelectionModel::selectionChanged, this, &LibraryTab::updateVersions);
    connect(m_versions->selectionModel(), &QItemSelectionModel::selectionChanged, this, &LibraryTab::updateActions);

    auto *buttons = new QHBoxLayout;
    m_verifyButton = new QPushButton(tr("Verify Exact Copies"), page);
    m_verifyButton->setToolTip(tr("Compare the complete files for the selected song. Audio and lyrics are checked for loose CD+G pairs."));
    m_excludeVersion = new QPushButton(tr("Exclude from Library…"), page);
    m_trashVersion = new QPushButton(tr("Move to Trash…"), page);
    buttons->addWidget(m_verifyButton);
    buttons->addStretch();
    buttons->addWidget(m_excludeVersion);
    buttons->addWidget(m_trashVersion);
    layout->addLayout(buttons);
    connect(m_verifyButton, &QPushButton::clicked, this, &LibraryTab::verifySelectedGroup);
    connect(m_excludeVersion, &QPushButton::clicked, this, [this] {
        if (const auto *track = selectedVersion())
            updateHealth(track->songId, track->path, true);
    });
    connect(m_trashVersion, &QPushButton::clicked, this, [this] {
        if (const auto *track = selectedVersion())
            emit trashRequested(track->songId, track->path);
    });
    return page;
}

QWidget *LibraryTab::makeCompaniesPanel()
{
    auto *panel = new QGroupBox(tr("Company Priority"), this);
    panel->setObjectName("libraryCompanyPriority");
    auto *layout = new QVBoxLayout(panel);
    m_companySort = new QCheckBox(tr("Sort SongID by company priority"), panel);
    m_companySort->setChecked(m_settings.librarySortByCompany());
    layout->addWidget(m_companySort);
    m_companySummary = new QLabel(panel);
    m_companySummary->setWordWrap(true);
    layout->addWidget(m_companySummary);
    auto *tree = new CompanyPriorityTree(panel);
    m_companies = tree;
    tree->setObjectName("libraryCompanyTree");
    m_companies->setAccessibleName(tr("Company priority from highest to lowest"));
    m_companies->setHeaderHidden(true);
    m_companies->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_companies->setDragDropMode(QAbstractItemView::InternalMove);
    m_companies->setDefaultDropAction(Qt::MoveAction);
    m_companies->setAlternatingRowColors(true);
    m_companies->setContextMenuPolicy(Qt::CustomContextMenu);
    QSet<QString> loadedPrefixes;
    for (const auto &saved : m_settings.libraryCompanies()) {
        const auto company = saved.toMap();
        const auto prefixes = company.value("prefixes").toStringList();
        const auto name = company.value("name").toString();
        const auto prefixNames = company.value("prefixNames").toMap();
        const bool folder = company.value("folder").toBool() || prefixes.size() > 1;
        auto *parent = m_companies->invisibleRootItem();
        if (folder) {
            auto *item = makeCompanyItem(name);
            parent->addChild(item);
            parent = item;
        }
        for (const auto &savedPrefix : prefixes) {
            const auto prefix = okj::karaokeCompanyPrefix(savedPrefix);
            if (prefix.isEmpty() || loadedPrefixes.contains(prefix))
                continue;
            loadedPrefixes.insert(prefix);
            const auto title = folder ? prefixNames.value(prefix, prefix).toString() : name;
            parent->addChild(makeCompanyItem(title.isEmpty() ? prefix : title, prefix));
        }
        if (folder)
            parent->setExpanded(true);
    }
    layout->addWidget(m_companies, 1);
    updateCompanyLabels();
    auto *buttons = new QHBoxLayout;
    const auto iconButton = [panel](const QString &objectName, const QString &label) {
        auto *button = new QPushButton(panel);
        button->setObjectName(objectName);
        button->setAccessibleName(label);
        button->setToolTip(label);
        button->setIconSize(QSize(22, 22));
        return button;
    };
    m_companyTop = iconButton("moveCompanyToTop", tr("Move to Top"));
    m_companyUp = iconButton("moveCompanyUp", tr("Move Up"));
    m_companyDown = iconButton("moveCompanyDown", tr("Move Down"));
    m_companyReset = iconButton("resetCompanyPriority", tr("Reset Company Priority to Scan Defaults"));
    buttons->addWidget(m_companyTop);
    buttons->addWidget(m_companyUp);
    buttons->addWidget(m_companyDown);
    buttons->addStretch();
    buttons->addWidget(m_companyReset);
    layout->addLayout(buttons);
    auto *folderButtons = new QHBoxLayout;
    auto *newFolder = new QPushButton(tr("New Folder…"), panel);
    m_companyEdit = new QPushButton(tr("Edit…"), panel);
    folderButtons->addWidget(newFolder);
    folderButtons->addStretch();
    folderButtons->addWidget(m_companyEdit);
    layout->addLayout(folderButtons);
    connect(m_companySort, &QCheckBox::toggled, this, &LibraryTab::saveCompanyPriority);
    tree->orderChanged = [this] { saveCompanyPriority(); };
    connect(m_companies, &QTreeWidget::itemSelectionChanged, this, &LibraryTab::updateCompanyActions);
    connect(m_companies, &QTreeWidget::customContextMenuRequested, this, &LibraryTab::companyContextMenu);
    connect(m_companyTop, &QPushButton::clicked, this, [this] { moveCompanies(CompanyMove::Top); });
    connect(m_companyUp, &QPushButton::clicked, this, [this] { moveCompanies(CompanyMove::Up); });
    connect(m_companyDown, &QPushButton::clicked, this, [this] { moveCompanies(CompanyMove::Down); });
    connect(m_companyReset, &QPushButton::clicked, this, &LibraryTab::resetCompanyPriority);
    connect(newFolder, &QPushButton::clicked, this, &LibraryTab::newCompanyFolder);
    connect(m_companyEdit, &QPushButton::clicked, this, &LibraryTab::editCompany);
    return panel;
}

QWidget *LibraryTab::makeProblemsPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    auto *top = new QHBoxLayout;
    m_problemCounts = new QLabel(page);
    m_problemCounts->setWordWrap(true);
    top->addWidget(m_problemCounts, 1);
    m_checkLibrary = new QPushButton(tr("Check Library"), page);
    m_checkLibrary->setToolTip(tr("Check file access and CD+G pairs and ZIP entries. This does not decode entire tracks."));
    top->addWidget(m_checkLibrary);
    layout->addLayout(top);
    m_problems = makeTable(page, tr("Karaoke tracks needing review"));
    m_problemModel = new LibraryListModel<okj::LibraryProblemTrack>(
        {tr("Artist"), tr("Title"), tr("SongID"), tr("Issue"), tr("Suggested action"), tr("Last checked"), tr("Path")},
        [this](const auto &track, int column) -> QVariant {
            switch (column) {
            case 0: return track.artist;
            case 1: return track.title;
            case 2: return track.songId;
            case 3: {
                QStringList labels;
                if (track.health.issue > LibraryTrackIssue::NoIssueFound)
                    labels.append(okj::libraryTrackIssueLabel(track.health.issue));
                if (track.health.flagged)
                    labels.append(tr("Flagged"));
                if (track.health.excluded)
                    labels.append(tr("Excluded"));
                return labels.join(tr(" · "));
            }
            case 4: return suggestedAction(track.health.issue);
            case 5: return track.health.checkedAt.isValid()
                ? QLocale().toString(track.health.checkedAt.toLocalTime(), QLocale::ShortFormat) : QString{};
            default: return track.path;
            }
        }, this);
    m_problems->setModel(m_problemModel);
    m_problems->setColumnWidth(3, 160);
    m_problems->setColumnWidth(4, 220);
    m_problems->setColumnWidth(5, 135);
    layout->addWidget(m_problems, 1);
    auto *buttons = new QHBoxLayout;
    m_recheck = new QPushButton(tr("Recheck"), page);
    m_openFolder = new QPushButton(tr("Open Folder"), page);
    m_clearFlag = new QPushButton(tr("Clear Flag"), page);
    m_excludeProblem = new QPushButton(page);
    m_trashProblem = new QPushButton(tr("Move to Trash…"), page);
    buttons->addWidget(m_recheck);
    buttons->addWidget(m_openFolder);
    buttons->addWidget(m_clearFlag);
    buttons->addStretch();
    buttons->addWidget(m_excludeProblem);
    buttons->addWidget(m_trashProblem);
    layout->addLayout(buttons);
    connect(m_checkLibrary, &QPushButton::clicked, this, [this] { checkTracks(); });
    connect(m_recheck, &QPushButton::clicked, this, &LibraryTab::recheckSelectedProblem);
    connect(m_openFolder, &QPushButton::clicked, this, &LibraryTab::openProblemFolder);
    connect(m_clearFlag, &QPushButton::clicked, this, &LibraryTab::clearProblemFlag);
    connect(m_problems->selectionModel(), &QItemSelectionModel::selectionChanged, this, &LibraryTab::updateActions);
    connect(m_excludeProblem, &QPushButton::clicked, this, [this] {
        if (const auto *track = selectedProblem())
            updateHealth(track->id, track->path, !track->health.excluded);
    });
    connect(m_trashProblem, &QPushButton::clicked, this, [this] {
        if (const auto *track = selectedProblem())
            emit trashRequested(track->id, track->path);
    });
    return page;
}

void LibraryTab::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
}

void LibraryTab::invalidate()
{
    m_refreshPending = true;
    m_companyScanReady = false;
    m_companyReset->setEnabled(false);
    if (isVisible())
        refresh();
}

void LibraryTab::refresh()
{
    if (m_cancel || !m_refreshPending)
        return;
    m_refreshPending = false;
    startJob(tr("Reading library…"), [databasePath = m_databasePath](const std::atomic_bool &cancelled) {
        JobResult result;
        result.catalog = okj::scanLibraryCatalog(databasePath, cancelled);
        if (!cancelled.load())
            result.problems = okj::readLibraryProblems(databasePath, cancelled);
        return result;
    });
}

void LibraryTab::startJob(const QString &message, Work work)
{
    if (m_cancel)
        return;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_status->setText(message);
    updateActions();
    m_watcher.setFuture(QtConcurrent::run(&m_pool, [work = std::move(work), cancel = m_cancel] {
        return work(*cancel);
    }));
}

void LibraryTab::finishJob()
{
    auto result = m_watcher.result();
    const bool cancelled = m_cancel->load();
    m_cancel.reset();
    if (cancelled) {
        m_status->setText(tr("Cancelled. Completed file checks were kept."));
        m_refreshPending |= result.healthCheck;
    } else {
        QStringList errors;
        if (result.catalog) {
            if (result.catalog->error.isEmpty())
                showCatalog(std::move(*result.catalog));
            else
                errors.append(result.catalog->error);
        }
        if (result.problems) {
            if (result.problems->error.isEmpty()) {
                if (result.healthCheck) {
                    m_status->setText(tr("%1 tracks checked · %2 offline sources skipped")
                        .arg(displayNumber(result.problems->checked), displayNumber(result.problems->checkedOfflineSources)));
                }
                showProblems(std::move(*result.problems));
            } else {
                errors.append(result.problems->error);
            }
        }
        if (result.copies)
            showCopies(*result.copies);
        if (!errors.isEmpty())
            m_status->setText(errors.join(u'\n'));
        else if (!result.copies && !result.healthCheck)
            m_status->clear();
    }
    updateActions();
    if (m_refreshPending && isVisible())
        refresh();
}

void LibraryTab::showCatalog(okj::LibraryCatalogResult catalog)
{
    const auto *selected = selectedGroup();
    const auto groupArtist = selected ? selected->artist : QString{};
    const auto groupTitle = selected ? selected->title : QString{};
    m_totalTracks = catalog.totalTracks;
    m_companyCounts = std::move(catalog.companyCounts);
    m_companyScanReady = !m_refreshPending;
    m_unknownCompanies = catalog.unknownCompanyTracks;
    m_summary->setText(tr("%1 tracks in database · %2 excluded")
        .arg(displayNumber(m_totalTracks), displayNumber(catalog.excludedTracks)));
    const auto sameCompanyGroups = std::count_if(catalog.groups.cbegin(), catalog.groups.cend(),
        [](const auto &group) { return group.hasSameCompanyRepeat; });
    m_duplicateCounts->setText(tr("%1 songs with multiple versions · %2 additional versions · %3 with repeated company prefixes")
        .arg(displayNumber(catalog.groups.size()), displayNumber(catalog.extraEntries), displayNumber(sameCompanyGroups)));
    m_copyStatus.clear();
    m_verifiedVersions.clear();
    m_groupModel->setRows(std::move(catalog.groups));
    if (!groupArtist.isEmpty() || !groupTitle.isEmpty()) {
        const auto &groups = m_groupModel->rows();
        const auto previous = std::find_if(groups.cbegin(), groups.cend(), [&groupArtist, &groupTitle](const auto &group) {
            return group.artist == groupArtist && group.title == groupTitle;
        });
        if (previous != groups.cend()) {
            const auto source = m_groupModel->index(std::distance(groups.cbegin(), previous), 0);
            const auto visible = m_groupFilter->mapFromSource(source);
            if (visible.isValid())
                m_groups->selectRow(visible.row());
        }
    }
    updateVersions();
    populateDiscoveredCompanies();
}

void LibraryTab::showProblems(okj::LibraryProblems problems)
{
    const auto *selected = selectedProblem();
    const int selectedId = selected ? selected->id : 0;
    qsizetype issues = 0;
    qsizetype missing = 0;
    qsizetype offline = 0;
    qsizetype review = 0;
    int restoredSelection = -1;
    for (int row = 0; row < problems.tracks.size(); ++row) {
        const auto &track = problems.tracks.at(row);
        const auto issue = track.health.issue;
        if (issue == LibraryTrackIssue::FileMissing) {
            ++missing;
        } else if (issue == LibraryTrackIssue::SourceUnavailable) {
            ++offline;
        } else if (issue > LibraryTrackIssue::NoIssueFound && issue != LibraryTrackIssue::PlaybackFailed) {
            ++issues;
        } else if (issue == LibraryTrackIssue::PlaybackFailed || track.health.flagged) {
            ++review;
        }
        if (track.id == selectedId)
            restoredSelection = row;
    }
    m_problemCounts->setText(tr("%1 file issues · %2 missing · %3 offline · %4 flagged for review")
        .arg(displayNumber(issues), displayNumber(missing), displayNumber(offline), displayNumber(review)));
    m_problemModel->setRows(std::move(problems.tracks));
    if (restoredSelection >= 0)
        m_problems->selectRow(restoredSelection);
}

void LibraryTab::showCopies(const okj::LibraryCopyResult &copies)
{
    m_copyStatus.clear();
    qsizetype redundant = 0;
    for (qsizetype index = 0; index < copies.copyGroups.size(); ++index) {
        const auto &group = copies.copyGroups.at(index);
        redundant += group.size() - 1;
        for (const int id : group)
            m_copyStatus.insert(id, tr("Copy set %1").arg(index + 1));
    }
    for (const int id : copies.unavailableSongIds)
        m_copyStatus.insert(id, tr("Unavailable"));
    for (const int id : std::as_const(m_verifiedVersions)) {
        if (!m_copyStatus.contains(id))
            m_copyStatus.insert(id, tr("No exact match"));
    }
    m_versionModel->updateColumn(2);
    m_status->setText(tr("%1 · %2 exact-copy sets · %3 redundant copies · %4 unavailable")
        .arg(m_verifiedTitle, displayNumber(copies.copyGroups.size()), displayNumber(redundant),
             displayNumber(copies.unavailableSongIds.size())));
}

const okj::LibraryVersionGroup *LibraryTab::selectedGroup() const
{
    const auto current = m_groupFilter->index(selectedRow(m_groups), 0);
    return m_groupModel->row(m_groupFilter->mapToSource(current).row());
}

const okj::LibraryVersion *LibraryTab::selectedVersion() const
{
    return m_versionModel->row(selectedRow(m_versions));
}

const okj::LibraryProblemTrack *LibraryTab::selectedProblem() const
{
    return m_problemModel->row(selectedRow(m_problems));
}

void LibraryTab::updateVersions()
{
    const auto *group = selectedGroup();
    m_versionModel->setRows(group ? group->versions : QList<okj::LibraryVersion>{});
    updateActions();
}

void LibraryTab::updateActions()
{
    const bool ready = !m_cancel;
    const bool version = selectedVersion();
    const auto *problem = selectedProblem();
    m_cancelButton->setVisible(!ready);
    m_cancelButton->setEnabled(!ready);
    m_refreshButton->setEnabled(ready);
    m_verifyButton->setEnabled(ready && selectedGroup());
    m_excludeVersion->setEnabled(ready && version);
    m_trashVersion->setEnabled(ready && version);
    m_checkLibrary->setEnabled(ready && m_totalTracks > 0);
    m_recheck->setEnabled(ready && problem);
    m_openFolder->setEnabled(problem);
    m_clearFlag->setEnabled(ready && problem && (problem->health.flagged ||
                            problem->health.issue == LibraryTrackIssue::PlaybackFailed));
    m_excludeProblem->setText(problem && problem->health.excluded ? tr("Restore to Library") : tr("Exclude from Library…"));
    m_excludeProblem->setEnabled(ready && problem);
    m_trashProblem->setEnabled(ready && problem);
    updateCompanyActions();
}

void LibraryTab::verifySelectedGroup()
{
    const auto *group = selectedGroup();
    if (!group)
        return;
    m_verifiedTitle = group->title;
    m_verifiedVersions.clear();
    for (const auto &version : group->versions) {
        m_verifiedVersions.append(version.songId);
        m_copyStatus.remove(version.songId);
    }
    m_versionModel->updateColumn(2);
    startJob(tr("Comparing the selected files…"), [versions = group->versions](const std::atomic_bool &cancelled) {
        JobResult result;
        result.copies = okj::verifyLibraryCopies(versions, cancelled);
        return result;
    });
}

void LibraryTab::recheckSelectedProblem()
{
    if (const auto *track = selectedProblem())
        checkTracks(track->id, track->path);
}

void LibraryTab::checkTracks(int id, const QString &path)
{
    startJob(id ? tr("Checking the selected track…") : tr("Checking library files…"),
             [databasePath = m_databasePath, id, path](const std::atomic_bool &cancelled) {
        JobResult result;
        result.problems = okj::checkLibraryTracks(databasePath, id, path, cancelled);
        result.healthCheck = true;
        return result;
    });
}

void LibraryTab::updateHealth(int id, QString path, bool exclude)
{
    if (exclude) {
        QMessageBox confirm(QMessageBox::Question, tr("Exclude this track?"),
            tr("This hides the track from karaoke search and songbooks. You can restore it from Problem Files."),
            QMessageBox::Yes | QMessageBox::Cancel, this);
        confirm.setInformativeText(path);
        confirm.setTextFormat(Qt::PlainText);
        confirm.setDefaultButton(QMessageBox::Cancel);
        if (confirm.exec() != QMessageBox::Yes)
            return;
    }
    auto db = QSqlDatabase::database(m_connectionName);
    const auto error = okj::setLibraryTrackExcluded(db, id, path, exclude);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Could not update track"), error);
        return;
    }
    emit trackChanged(id);
    invalidate();
}

void LibraryTab::clearProblemFlag()
{
    const auto *track = selectedProblem();
    if (!track)
        return;
    auto db = QSqlDatabase::database(m_connectionName);
    const auto error = track->health.flagged
        ? okj::setLibraryTrackFlag(db, track->id, track->path, false)
        : okj::saveLibraryTrackCheck(db, track->id, track->path, LibraryTrackIssue::NotChecked);
    if (!error.isEmpty())
        QMessageBox::warning(this, tr("Could not update track"), error);
    else
        invalidate();
}

void LibraryTab::openProblemFolder()
{
    if (const auto *track = selectedProblem())
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(track->path).absolutePath()));
}

void LibraryTab::recordPlaybackFailure(int id, const QString &path)
{
    if (id <= 0)
        return;
    auto db = QSqlDatabase::database(m_connectionName);
    if (okj::saveLibraryTrackCheck(db, id, path, LibraryTrackIssue::PlaybackFailed).isEmpty())
        invalidate();
}

okj::CompanyPriority LibraryTab::companyPriority() const
{
    okj::CompanyPriority order;
    for (int index = 0; index < m_companies->topLevelItemCount(); ++index) {
        auto prefixes = companyPrefixes(m_companies->topLevelItem(index));
        if (!prefixes.isEmpty())
            order.append(std::move(prefixes));
    }
    return order;
}

bool LibraryTab::companySortEnabled() const
{
    return m_companySort->isChecked();
}

void LibraryTab::setCompanyPriorityIcons(const QIcon &top, const QIcon &up, const QIcon &down, const QIcon &reset)
{
    m_companyTop->setIcon(top);
    m_companyUp->setIcon(up);
    m_companyDown->setIcon(down);
    m_companyReset->setIcon(reset);
}

void LibraryTab::populateDiscoveredCompanies()
{
    QSet<QString> ranked;
    for (const auto &company : companyPriority()) {
        for (const auto &prefix : company)
            ranked.insert(prefix);
    }
    auto prefixes = m_companyCounts.keys();
    prefixes.sort();
    for (const auto &prefix : prefixes) {
        if (ranked.contains(prefix))
            continue;
        m_companies->addTopLevelItem(makeCompanyItem(prefix, prefix));
    }
    saveCompanyPriority();
}

void LibraryTab::updateCompanyLabels()
{
    m_companySummary->setText(tr("Drag prefixes into folders or drag rows to reorder. %1 tracks have no company prefix.")
        .arg(displayNumber(m_unknownCompanies)));
    const auto folderIcon = m_companies->style()->standardIcon(QStyle::SP_DirIcon);
    for (QTreeWidgetItemIterator it(m_companies); *it; ++it) {
        auto *item = *it;
        const auto prefixes = companyPrefixes(item);
        qsizetype tracks = 0;
        for (const auto &prefix : prefixes)
            tracks += m_companyCounts.value(prefix);
        const auto name = item->data(0, CompanyName).toString();
        const auto prefix = companyPrefix(item);
        const auto label = prefix.isEmpty() || name == prefix ? name : tr("%1 (%2)").arg(name, prefix);
        if (prefix.isEmpty())
            item->setIcon(0, folderIcon);
        item->setText(0, tr("%1 · %2 tracks").arg(label, displayNumber(tracks)));
    }
}

void LibraryTab::saveCompanyPriority()
{
    QVariantList companies;
    for (int index = 0; index < m_companies->topLevelItemCount(); ++index) {
        const auto *item = m_companies->topLevelItem(index);
        const bool folder = isCompanyFolder(item);
        QVariantMap company{{"name", item->data(0, CompanyName)}, {"prefixes", companyPrefixes(item)}, {"folder", folder}};
        if (folder) {
            QVariantMap prefixNames;
            for (int i = 0; i < item->childCount(); ++i) {
                const auto *child = item->child(i);
                const auto name = child->data(0, CompanyName).toString();
                const auto prefix = companyPrefix(child);
                if (name != prefix)
                    prefixNames.insert(prefix, name);
            }
            company.insert("prefixNames", prefixNames);
        }
        companies.append(company);
    }
    m_settings.setLibraryCompanyPriority(companySortEnabled(), companies);
    updateCompanyLabels();
    updateCompanyActions();
    emit companyPriorityChanged();
}

void LibraryTab::updateCompanyActions()
{
    const auto items = selectedCompanyItems(m_companies);
    bool canMoveUp = false;
    bool canMoveDown = false;
    for (auto *item : items) {
        const auto *parent = item->parent() ? item->parent() : m_companies->invisibleRootItem();
        const int row = parent->indexOfChild(item);
        if (row > 0 && !parent->child(row - 1)->isSelected())
            canMoveUp = true;
        if (row + 1 < parent->childCount() && !parent->child(row + 1)->isSelected())
            canMoveDown = true;
    }
    m_companyTop->setEnabled(canMoveUp);
    m_companyUp->setEnabled(canMoveUp);
    m_companyDown->setEnabled(canMoveDown);
    m_companyEdit->setEnabled(m_companies->selectedItems().size() == 1);
    bool atDefault = m_companies->topLevelItemCount() == m_companyCounts.size();
    QString previous;
    for (int row = 0; atDefault && row < m_companies->topLevelItemCount(); ++row) {
        const auto *item = m_companies->topLevelItem(row);
        const auto prefix = companyPrefix(item);
        atDefault = prefix > previous && m_companyCounts.contains(prefix) &&
                    item->data(0, CompanyName).toString() == prefix;
        previous = prefix;
    }
    m_companyReset->setEnabled(m_companyScanReady && !atDefault);
}

void LibraryTab::moveCompanies(CompanyMove move)
{
    const auto selected = m_companies->selectedItems();
    const auto items = selectedCompanyItems(m_companies);
    auto *current = m_companies->currentItem();
    auto *root = m_companies->invisibleRootItem();
    QHash<QTreeWidgetItem *, int> nextTop;
    const QSet<QTreeWidgetItem *> moving(items.cbegin(), items.cend());
    auto moveItem = [root, move, &nextTop, &moving](QTreeWidgetItem *item) {
        auto *parent = item->parent() ? item->parent() : root;
        const int from = parent->indexOfChild(item);
        int to = from;
        if (move == CompanyMove::Top) {
            to = nextTop[parent]++;
        } else if (move == CompanyMove::Up && from > 0 && !moving.contains(parent->child(from - 1))) {
            to = from - 1;
        } else if (move == CompanyMove::Down && from + 1 < parent->childCount() &&
                   !moving.contains(parent->child(from + 1))) {
            to = from + 1;
        }
        if (from != to) {
            const bool expanded = item->isExpanded();
            parent->insertChild(to, parent->takeChild(from));
            item->setExpanded(expanded);
        }
    };
    {
        const QSignalBlocker blocker(m_companies);
        if (move == CompanyMove::Down)
            std::for_each(items.crbegin(), items.crend(), moveItem);
        else
            std::for_each(items.cbegin(), items.cend(), moveItem);
        m_companies->setCurrentItem(current, 0, QItemSelectionModel::NoUpdate);
        for (auto *item : selected)
            item->setSelected(true);
    }
    if (current && current->isSelected())
        m_companies->scrollToItem(current);
    saveCompanyPriority();
}

void LibraryTab::resetCompanyPriority()
{
    const auto answer = QMessageBox::question(this, tr("Reset Company Priority"),
        tr("Rebuild the alphabetical list from the library scan? This removes folders, custom names, and prefixes absent from the scan."),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer != QMessageBox::Yes || !m_companyScanReady)
        return;

    {
        const QSignalBlocker blocker(m_companies);
        m_companies->clear();
    }
    populateDiscoveredCompanies();
}

void LibraryTab::newCompanyFolder()
{
    const auto prefixes = selectedCompanyItems(m_companies, true);
    bool accepted = false;
    const auto name = QInputDialog::getText(this, tr("New Folder"), tr("Folder name"),
        QLineEdit::Normal, {}, &accepted).trimmed();
    if (!accepted || name.isEmpty())
        return;

    auto *root = m_companies->invisibleRootItem();
    auto *folder = makeCompanyItem(name);
    int row = root->childCount();
    if (!prefixes.isEmpty()) {
        auto *first = prefixes.constFirst();
        row = root->indexOfChild(first->parent() ? first->parent() : first);
    }
    {
        const QSignalBlocker blocker(m_companies);
        root->insertChild(row, folder);
        reparentCompanyPrefixes(m_companies, prefixes, folder);
        m_companies->setCurrentItem(folder, 0, QItemSelectionModel::ClearAndSelect);
    }
    m_companies->scrollToItem(folder);
    saveCompanyPriority();
}

void LibraryTab::companyContextMenu(const QPoint &position)
{
    const auto prefixes = selectedCompanyItems(m_companies, true);
    const auto items = selectedCompanyItems(m_companies);
    auto *root = m_companies->invisibleRootItem();
    QMenu menu(this);
    menu.addAction(tr("New Folder…"), this, &LibraryTab::newCompanyFolder);
    if (!prefixes.isEmpty()) {
        auto *destinations = menu.addMenu(tr("Move to Folder"));
        for (int i = 0; i < root->childCount(); ++i) {
            auto *folder = root->child(i);
            if (!isCompanyFolder(folder) || std::all_of(prefixes.cbegin(), prefixes.cend(),
                    [folder](const auto *item) { return item->parent() == folder; }))
                continue;
            destinations->addAction(folder->data(0, CompanyName).toString(), this, [this, prefixes, folder] {
                reparentCompanyPrefixes(m_companies, prefixes, folder);
                saveCompanyPriority();
            });
        }
        destinations->setEnabled(!destinations->isEmpty());
        auto *out = menu.addAction(tr("Move Out of Folder"), this, [this, prefixes, root] {
            reparentCompanyPrefixes(m_companies, prefixes, root);
            saveCompanyPriority();
        });
        out->setEnabled(std::any_of(prefixes.cbegin(), prefixes.cend(), [](const auto *item) {
            return item->parent() != nullptr;
        }));
    }
    if (items.size() == 1 && isCompanyFolder(items.constFirst())) {
        auto *folder = items.constFirst();
        menu.addAction(tr("Dissolve Folder"), this, [this, root, folder] {
            const QSignalBlocker blocker(m_companies);
            root->insertChildren(root->indexOfChild(folder), folder->takeChildren());
            delete folder;
            saveCompanyPriority();
        });
    }
    menu.exec(m_companies->viewport()->mapToGlobal(position));
}

void LibraryTab::editCompany()
{
    const auto items = m_companies->selectedItems();
    if (items.size() != 1)
        return;
    auto *item = items.constFirst();
    const auto oldName = item->data(0, CompanyName).toString();
    const bool folder = isCompanyFolder(item);
    bool accepted = false;
    const auto name = QInputDialog::getText(this, folder ? tr("Rename Folder") : tr("Edit Company"),
        folder ? tr("Folder name") : tr("Company name"), QLineEdit::Normal, oldName, &accepted).trimmed();
    if (accepted && !name.isEmpty() && name != oldName) {
        item->setData(0, CompanyName, name);
        saveCompanyPriority();
    }
}
