#include "analyticstab.h"

#include <QAbstractItemView>
#include <QAbstractTableModel>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
using okj::analytics::Activity;
using okj::analytics::LifetimeSong;
using okj::analytics::Session;
using okj::analytics::SessionStatus;

enum View { ActivityView, LifetimeView };
enum Scope { SessionScope, DayScope };

class ActivityTrackingCheckBox : public QCheckBox
{
public:
    using QCheckBox::QCheckBox;

protected:
    // The Activity session is committed before the checkbox changes state.
    void nextCheckState() override {}
};

QString dateLabel(const QDate &date)
{
    return QLocale().toString(date, QLocale::ShortFormat);
}

QString timeLabel(const QDateTime &time)
{
    return QLocale().toString(time.toLocalTime().time(), QLocale::ShortFormat);
}

QString countLabel(qint64 count)
{
    return QLocale().toString(count);
}

QLabel *plainLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    return label;
}

QString sessionLabel(const Session &session)
{
    const QString opened = QLocale().toString(session.openedAt.toLocalTime(), QLocale::ShortFormat);
    if (session.status == SessionStatus::Running)
        return AnalyticsTab::tr("%1 · Live").arg(opened);

    const QString ended = session.openedAt.toLocalTime().date() == session.endedAt.toLocalTime().date()
        ? timeLabel(session.endedAt)
        : QLocale().toString(session.endedAt.toLocalTime(), QLocale::ShortFormat);
    if (session.status == SessionStatus::Interrupted)
        return AnalyticsTab::tr("%1 · Interrupted · last seen %2").arg(opened, ended);

    return AnalyticsTab::tr("%1 – %2").arg(opened, ended);
}

QString gapLabel(std::optional<qint64> milliseconds)
{
    if (!milliseconds)
        return QStringLiteral("—");

    if (*milliseconds < 60'000)
        return AnalyticsTab::tr("%1 s").arg(QLocale().toString(static_cast<double>(*milliseconds) / 1'000, 'f', 1));

    const qint64 seconds = (*milliseconds + 500) / 1'000;
    return AnalyticsTab::tr("%1 min %2 s").arg(countLabel(seconds / 60), countLabel(seconds % 60));
}

void configurePicker(QComboBox *picker)
{
    picker->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    picker->setMinimumContentsLength(16);
}

void configureTable(QTableView *table)
{
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setWordWrap(false);
    table->verticalHeader()->hide();
}

QTableWidget *detailTable(const QStringList &columns, QWidget *parent)
{
    auto *table = new QTableWidget(0, static_cast<int>(columns.size()), parent);
    configureTable(table);
    table->setHorizontalHeaderLabels(columns);
    auto *header = table->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::ResizeToContents);
    header->setSectionResizeMode(0, QHeaderView::Stretch);
    return table;
}

QTableWidgetItem *setCell(QTableWidget *table, int row, int column, const QString &text,
                          bool numeric = false)
{
    if (auto *item = table->item(row, column)) {
        item->setText(text);
        return item;
    }

    auto *item = new QTableWidgetItem(text);
    if (numeric)
        item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    table->setItem(row, column, item);
    return item;
}
}

class AnalyticsSongModel : public QAbstractTableModel
{
public:
    enum Column { Track, Version, Plays, LastPlayed, ColumnCount };
    enum Role { SortRole = Qt::UserRole, SearchRole };

    using QAbstractTableModel::QAbstractTableModel;

    void replace(QList<LifetimeSong> songs)
    {
        beginResetModel();
        m_songs = std::move(songs);
        endResetModel();
    }

    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : static_cast<int>(m_songs.size());
    }

    int columnCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : ColumnCount;
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
            return {};

        switch (section) {
        case Track: return AnalyticsTab::tr("Artist / Title");
        case Version: return AnalyticsTab::tr("Version");
        case Plays: return AnalyticsTab::tr("Plays");
        case LastPlayed: return AnalyticsTab::tr("Last played");
        default: return {};
        }
    }

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || index.row() >= m_songs.size())
            return {};

        const auto &song = m_songs.at(index.row());
        if (role == SearchRole)
            return QStringLiteral("%1 %2 %3").arg(song.artist, song.title, song.version);
        if (role == Qt::TextAlignmentRole && index.column() == Plays)
            return QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter);
        if (role == Qt::ToolTipRole && index.column() == Track)
            return song.path;
        if (role != SortRole && role != Qt::DisplayRole)
            return {};

        switch (index.column()) {
        case Track: {
            if (role == SortRole)
                return song.title + QLatin1Char('\n') + song.artist;

            QString name = song.title.isEmpty() ? song.path : song.title;
            if (!song.artist.isEmpty())
                name = AnalyticsTab::tr("%1 · %2").arg(song.artist, name);
            if (song.archived)
                name = AnalyticsTab::tr("%1 · Removed from library").arg(name);
            return name;
        }
        case Version:
            return song.version;
        case Plays:
            return role == SortRole ? QVariant(song.plays) : QVariant(countLabel(song.plays));
        case LastPlayed:
            if (role == SortRole)
                return song.lastPlayedAt.toMSecsSinceEpoch();
            return song.lastPlayedAt.isValid() ? dateLabel(song.lastPlayedAt.toLocalTime().date())
                                               : QStringLiteral("—");
        default:
            return {};
        }
    }

private:
    QList<LifetimeSong> m_songs;
};

AnalyticsTab::AnalyticsTab(const QSqlDatabase &database, QWidget *parent)
    : QWidget(parent), m_database(database)
{
    setObjectName(QStringLiteral("analyticsTab"));
    auto *layout = new QVBoxLayout(this);
    m_views = new QTabWidget(this);
    m_views->setObjectName(QStringLiteral("analyticsViews"));
    m_views->addTab(buildActivity(), tr("Activity"));
    m_views->addTab(buildLifetime(), tr("Lifetime Song Plays"));
    layout->addWidget(m_views);
    loadTrackingState();

    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setSingleShot(true);
    m_refreshTimer->setInterval(100);
    connect(m_refreshTimer, &QTimer::timeout, this, [this] {
        if (m_views->currentIndex() == ActivityView)
            reloadPeriods();
        else
            reloadLifetime();
    });

    m_liveTimer = new QTimer(this);
    m_liveTimer->setInterval(5'000);
    connect(m_liveTimer, &QTimer::timeout, this, &AnalyticsTab::updateLiveActivity);

    m_readinessTimer = new QTimer(this);
    m_readinessTimer->setSingleShot(true);
    m_readinessTimer->setInterval(100);
    connect(m_readinessTimer, &QTimer::timeout, this, &AnalyticsTab::updateRotationReadiness);
    connect(m_views, &QTabWidget::currentChanged, this, [this] {
        refresh();
        refreshRotationReadiness();
    });
}

void AnalyticsTab::Metric::set(const QString &number, const QString &description)
{
    value->setText(number);
    detail->setText(description);
}

AnalyticsTab::Metric AnalyticsTab::makeMetric(const QString &title, const QString &tooltip)
{
    auto *frame = new QFrame(this);
    frame->setFrameShape(QFrame::StyledPanel);
    frame->setToolTip(tooltip);
    auto *layout = new QVBoxLayout(frame);
    auto *label = plainLabel(title, frame);
    label->setWordWrap(true);
    auto *value = plainLabel(QStringLiteral("—"), frame);
    auto font = value->font();
    font.setBold(true);
    if (font.pointSizeF() > 0)
        font.setPointSizeF(font.pointSizeF() * 1.45);
    value->setFont(font);
    value->setAccessibleName(title);
    auto *detail = plainLabel({}, frame);
    layout->addWidget(label);
    layout->addWidget(value);
    layout->addWidget(detail);
    return {frame, value, detail};
}

QWidget *AnalyticsTab::buildActivity()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(buildActivityOverview(page));
    auto *period = new QHBoxLayout;
    m_scope = new QTabBar(page);
    m_scope->setObjectName(QStringLiteral("analyticsScope"));
    m_scope->setAccessibleName(tr("Activity period"));
    m_scope->setExpanding(false);
    m_scope->setDrawBase(false);
    m_scope->addTab(tr("Session"));
    m_scope->addTab(tr("Day"));
    m_pickerLabel = plainLabel(tr("Session"), page);
    m_periodPicker = new QComboBox(page);
    m_periodPicker->setObjectName(QStringLiteral("analyticsPeriodPicker"));
    m_pickerLabel->setBuddy(m_periodPicker);
    configurePicker(m_periodPicker);
    period->addWidget(m_scope);
    period->addSpacing(8);
    period->addWidget(m_pickerLabel);
    period->addWidget(m_periodPicker, 1);
    layout->addLayout(period);

    auto *sessionRow = new QHBoxLayout;
    m_daySessionsLabel = plainLabel(tr("Sessions that day"), page);
    m_daySessions = new QComboBox(page);
    m_daySessions->setObjectName(QStringLiteral("analyticsDaySessions"));
    m_daySessionsLabel->setBuddy(m_daySessions);
    configurePicker(m_daySessions);
    sessionRow->addWidget(m_daySessionsLabel);
    sessionRow->addWidget(m_daySessions, 1);
    layout->addLayout(sessionRow);
    m_daySessionsLabel->hide();
    m_daySessions->hide();
    m_periodStatus = plainLabel({}, page);
    m_periodStatus->setWordWrap(true);
    layout->addWidget(m_periodStatus);

    m_attendance = makeMetric(tr("Singers in rotation"), tr("Distinct singers in the rotation at any point during this period."));
    m_turns = makeMetric(tr("Avg. turns per performer"), tr("Total turns divided by the number of singers who took a turn."));
    m_queuedAndPlayed = makeMetric(tr("Songs queued / played"), tr("Songs added to the queue and confirmed karaoke starts in this period."));
    m_turnover = makeMetric(tr("Median between songs"), tr("Typical time from the end of one karaoke song to the confirmed start of the next."));
    auto *metrics = new QHBoxLayout;
    for (const auto *metric : {&m_attendance, &m_turns, &m_queuedAndPlayed, &m_turnover})
        metrics->addWidget(metric->widget, 1);
    layout->addLayout(metrics);

    auto *drilldown = new QSplitter(Qt::Horizontal, page);
    drilldown->setChildrenCollapsible(false);
    auto *singers = new QWidget(drilldown);
    auto *singerLayout = new QVBoxLayout(singers);
    singerLayout->setContentsMargins(0, 0, 0, 0);
    singerLayout->addWidget(plainLabel(tr("Singers"), singers));
    m_singerTable = detailTable({tr("Singer"), tr("Turns")}, singers);
    m_singerTable->setObjectName(QStringLiteral("analyticsSingers"));
    m_singerTable->setAccessibleName(tr("Singers and turns"));
    singerLayout->addWidget(m_singerTable);
    auto *songs = new QWidget(drilldown);
    auto *songsLayout = new QVBoxLayout(songs);
    songsLayout->setContentsMargins(0, 0, 0, 0);
    m_singerSongsLabel = plainLabel(tr("Songs sung"), songs);
    songsLayout->addWidget(m_singerSongsLabel);
    m_singerSongs = detailTable({tr("Title"), tr("Artist"), tr("Version"), tr("Plays")}, songs);
    m_singerSongs->setObjectName(QStringLiteral("analyticsSingerSongs"));
    m_singerSongs->setAccessibleName(tr("Selected singer’s songs"));
    songsLayout->addWidget(m_singerSongs);
    drilldown->addWidget(singers);
    drilldown->addWidget(songs);
    drilldown->setStretchFactor(0, 1);
    drilldown->setStretchFactor(1, 2);
    layout->addWidget(drilldown, 1);

    auto *showGaps = new QToolButton(page);
    showGaps->setText(tr("Time between songs"));
    showGaps->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    showGaps->setArrowType(Qt::RightArrow);
    showGaps->setFocusPolicy(Qt::StrongFocus);
    showGaps->setCheckable(true);
    layout->addWidget(showGaps, 0, Qt::AlignLeft);
    m_gapTable = detailTable({tr("Queue readiness"), tr("Median"), tr("Gaps")}, page);
    m_gapTable->setObjectName(QStringLiteral("analyticsGapBreakdown"));
    m_gapTable->setAccessibleName(tr("Time between songs by queue readiness"));
    m_gapTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_gapTable->setRowCount(2);
    m_gapTable->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_gapTable->setFixedHeight(m_gapTable->horizontalHeader()->sizeHint().height()
                                + 2 * m_gapTable->verticalHeader()->defaultSectionSize()
                                + 2 * m_gapTable->frameWidth());
    m_gapTable->hide();
    setCell(m_gapTable, 0, 0, tr("Next song already queued"));
    setCell(m_gapTable, 1, 0, tr("Next song added during gap"));
    layout->addWidget(m_gapTable);
    connect(showGaps, &QToolButton::toggled, this, [this, showGaps](bool expanded) {
        showGaps->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        m_gapTable->setVisible(expanded);
    });

    auto *footer = new QHBoxLayout;
    m_trackActivity = new ActivityTrackingCheckBox(tr("Track Activity"), page);
    m_trackActivity->setObjectName(QStringLiteral("analyticsTrackActivity"));
    m_trackActivity->setToolTip(tr("Track Session and Day activity. Lifetime song plays are always recorded."));
    m_trackActivity->setAccessibleDescription(m_trackActivity->toolTip());
    m_trackingStatus = plainLabel({}, page);
    m_trackingStatus->setWordWrap(true);
    footer->addWidget(m_trackActivity);
    footer->addWidget(m_trackingStatus, 1);
    m_clearButton = new QPushButton(tr("Clear activity history…"), page);
    m_clearButton->setObjectName(QStringLiteral("analyticsClearActivity"));
    m_clearButton->setEnabled(false);
    footer->addWidget(m_clearButton);
    layout->addLayout(footer);

    connect(m_scope, &QTabBar::currentChanged, this, [this](int) {
        updatePeriodPicker();
        updateActivity();
    });
    connect(m_periodPicker, &QComboBox::currentIndexChanged, this, [this](int) {
        if (m_scope->currentIndex() == DayScope) {
            m_day = m_periodPicker->currentData().toDate();
        } else {
            m_sessionId = m_periodPicker->currentData().toLongLong();
            const auto session = std::ranges::find(m_sessions, m_sessionId, &Session::id);
            if (session != m_sessions.end()) {
                const auto date = session->activitySince.toLocalTime().date();
                if (m_days.contains(date))
                    m_day = date;
            }
        }
        updateActivity();
    });
    connect(m_daySessions, &QComboBox::activated, this, [this](int index) {
        if (index < 1)
            return;
        m_sessionId = m_daySessions->itemData(index).toLongLong();
        m_scope->setCurrentIndex(SessionScope);
        m_periodPicker->setFocus();
    });
    connect(m_singerTable, &QTableWidget::itemSelectionChanged, this, &AnalyticsTab::updateSingerSongs);
    connect(m_trackActivity, &QCheckBox::clicked, this, &AnalyticsTab::toggleTracking);
    connect(m_clearButton, &QPushButton::clicked, this, &AnalyticsTab::clearActivity);
    return page;
}

QWidget *AnalyticsTab::buildActivityOverview(QWidget *parent)
{
    auto *overview = new QFrame(parent);
    overview->setFrameShape(QFrame::StyledPanel);
    auto *layout = new QHBoxLayout(overview);
    layout->setContentsMargins(8, 5, 8, 5);

    auto *readiness = new QVBoxLayout;
    readiness->setSpacing(2);
    auto *readinessTitle = plainLabel(tr("Live Rotation Readiness"), overview);
    auto titleFont = readinessTitle->font();
    titleFont.setBold(true);
    readinessTitle->setFont(titleFont);
    m_rotationReadiness = plainLabel(QStringLiteral("—"), overview);
    m_rotationReadiness->setWordWrap(true);
    m_rotationReadiness->setObjectName(QStringLiteral("analyticsRotationReadiness"));
    m_rotationReadiness->setAccessibleName(readinessTitle->text());
    readiness->addWidget(readinessTitle);
    readiness->addWidget(m_rotationReadiness);
    layout->addLayout(readiness, 1);

    auto *turnout = new QVBoxLayout;
    turnout->setSpacing(2);
    auto *turnoutHeader = new QHBoxLayout;
    auto *turnoutTitle = plainLabel(tr("Typical Turnout"), overview);
    turnoutTitle->setFont(titleFont);
    m_turnoutRange = new QComboBox(overview);
    m_turnoutRange->setObjectName(QStringLiteral("analyticsTurnoutRange"));
    m_turnoutRange->addItem(tr("Last 30 days"), 30);
    m_turnoutRange->addItem(tr("Last 90 days"), 90);
    turnoutTitle->setBuddy(m_turnoutRange);
    turnoutHeader->addWidget(turnoutTitle);
    turnoutHeader->addWidget(m_turnoutRange);
    turnoutHeader->addStretch(1);
    turnout->addLayout(turnoutHeader);
    m_typicalTurnout = plainLabel(QStringLiteral("—"), overview);
    m_typicalTurnout->setWordWrap(true);
    m_typicalTurnout->setObjectName(QStringLiteral("analyticsTypicalTurnout"));
    m_typicalTurnout->setAccessibleName(turnoutTitle->text());
    turnout->addWidget(m_typicalTurnout);
    layout->addLayout(turnout, 1);

    connect(m_turnoutRange, &QComboBox::currentIndexChanged, this, &AnalyticsTab::updateTypicalTurnout);
    return overview;
}

QWidget *AnalyticsTab::buildLifetime()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    auto *controls = new QHBoxLayout;
    auto *searchLabel = plainLabel(tr("Search songs"), page);
    auto *search = new QLineEdit(page);
    search->setObjectName(QStringLiteral("analyticsSongSearch"));
    search->setPlaceholderText(tr("Artist, title, or version"));
    search->setClearButtonEnabled(true);
    searchLabel->setBuddy(search);
    auto *sortLabel = plainLabel(tr("Sort by"), page);
    auto *sort = new QComboBox(page);
    sort->setObjectName(QStringLiteral("analyticsSongSort"));
    sort->addItem(tr("Most played"), AnalyticsSongModel::Plays);
    sort->addItem(tr("Last played"), AnalyticsSongModel::LastPlayed);
    sort->addItem(tr("Title"), AnalyticsSongModel::Track);
    sortLabel->setBuddy(sort);
    controls->addWidget(searchLabel);
    controls->addWidget(search, 1);
    controls->addWidget(sortLabel);
    controls->addWidget(sort);
    layout->addLayout(controls);

    auto *songs = new QTableView(page);
    songs->setObjectName(QStringLiteral("analyticsLifetimeSongs"));
    songs->setAccessibleName(tr("Lifetime song play counts"));
    configureTable(songs);
    m_lifetimeModel = new AnalyticsSongModel(page);
    m_lifetimeFilter = new QSortFilterProxyModel(page);
    m_lifetimeFilter->setSourceModel(m_lifetimeModel);
    m_lifetimeFilter->setFilterRole(AnalyticsSongModel::SearchRole);
    m_lifetimeFilter->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_lifetimeFilter->setSortRole(AnalyticsSongModel::SortRole);
    m_lifetimeFilter->setSortCaseSensitivity(Qt::CaseInsensitive);
    m_lifetimeFilter->setSortLocaleAware(true);
    m_lifetimeFilter->sort(AnalyticsSongModel::Plays, Qt::DescendingOrder);
    songs->setModel(m_lifetimeFilter);
    songs->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    songs->horizontalHeader()->setSectionResizeMode(AnalyticsSongModel::Track, QHeaderView::Stretch);
    layout->addWidget(songs, 1);
    m_lifetimeStatus = plainLabel({}, page);
    m_lifetimeStatus->setWordWrap(true);
    layout->addWidget(m_lifetimeStatus);
    m_lifetimeStatus->hide();

    connect(search, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_lifetimeFilter->setFilterFixedString(text.trimmed());
        updateLifetimeStatus();
    });
    connect(sort, &QComboBox::currentIndexChanged, this, [this, sort](int) {
        const int column = sort->currentData().toInt();
        m_lifetimeFilter->sort(column, column == AnalyticsSongModel::Track ? Qt::AscendingOrder
                                                                          : Qt::DescendingOrder);
    });
    return page;
}

void AnalyticsTab::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
    refreshRotationReadiness();
    m_liveTimer->start();
}

void AnalyticsTab::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    m_refreshTimer->stop();
    m_liveTimer->stop();
    m_readinessTimer->stop();
}

void AnalyticsTab::refresh()
{
    if (isVisible() && !m_refreshTimer->isActive())
        m_refreshTimer->start();
}

void AnalyticsTab::refreshRotationReadiness()
{
    if (isVisible() && m_views->currentIndex() == ActivityView && !m_readinessTimer->isActive())
        m_readinessTimer->start();
}

void AnalyticsTab::setPlayingQueueId(qint64 id)
{
    if (m_playingQueueId == id)
        return;

    m_playingQueueId = id;
    refreshRotationReadiness();
}

void AnalyticsTab::reloadPeriods()
{
    if (!m_trackActivity->isEnabled())
        loadTrackingState();

    updateTypicalTurnout();
    m_periodError.clear();
    m_sessions = okj::analytics::sessions(m_database, {}, &m_periodError);
    QString dayError;
    m_days = okj::analytics::days(m_database, &dayError);
    if (m_periodError.isEmpty())
        m_periodError = dayError;
    const auto selectedSession = std::ranges::find(m_sessions, m_sessionId, &Session::id);
    if (selectedSession == m_sessions.end()) {
        const auto open = std::ranges::find(m_sessions, SessionStatus::Running, &Session::status);
        m_sessionId = open != m_sessions.end() ? open->id : (m_sessions.isEmpty() ? 0 : m_sessions.front().id);
    }
    if (!m_days.contains(m_day))
        m_day = m_days.isEmpty() ? QDate{} : m_days.front();

    updatePeriodPicker();
    updateActivity();
}

void AnalyticsTab::updatePeriodPicker()
{
    const QSignalBlocker blocker(m_periodPicker);
    m_periodPicker->clear();
    if (m_scope->currentIndex() == DayScope) {
        m_pickerLabel->setText(tr("Date"));
        for (const auto &day : m_days)
            m_periodPicker->addItem(dateLabel(day), day);
        m_periodPicker->setCurrentIndex(m_periodPicker->findData(m_day));
    } else {
        m_pickerLabel->setText(tr("Session"));
        for (const auto &session : m_sessions)
            m_periodPicker->addItem(sessionLabel(session), session.id);
        m_periodPicker->setCurrentIndex(m_periodPicker->findData(m_sessionId));
    }
    m_periodPicker->setEnabled(m_periodPicker->count() > 0);
}

void AnalyticsTab::updateDaySessions(const QList<Session> &sessions)
{
    const bool visible = !sessions.isEmpty();
    m_daySessionsLabel->setVisible(visible);
    m_daySessions->setVisible(visible);

    const auto count = static_cast<int>(sessions.size());
    bool unchanged = m_daySessions->count() == (visible ? count + 1 : 0);
    for (int row = 0; unchanged && row < count; ++row)
        unchanged = m_daySessions->itemData(row + 1).toLongLong() == sessions.at(row).id;
    if (unchanged)
        return;

    m_daySessions->clear();
    if (visible) {
        m_daySessions->addItem(tr("Select a session…"));
        for (const auto &session : sessions)
            m_daySessions->addItem(sessionLabel(session), session.id);
    }
}

void AnalyticsTab::updateActivity()
{
    const bool byDay = m_scope->currentIndex() == DayScope;
    QString status;
    QString error = m_periodError;
    Activity activity;
    QList<Session> daySessions;
    m_activityIsLive = false;
    bool hasPeriod = false;
    if (error.isEmpty() && byDay && m_day.isValid()) {
        daySessions = okj::analytics::sessions(m_database, m_day, &error);
        if (error.isEmpty())
            activity = okj::analytics::dayActivity(m_database, m_day, &error);
        hasPeriod = error.isEmpty();
        m_activityIsLive = std::ranges::find(daySessions, SessionStatus::Running, &Session::status) != daySessions.end();
    } else if (error.isEmpty() && !byDay) {
        const auto session = std::ranges::find(m_sessions, m_sessionId, &Session::id);
        if (session != m_sessions.end()) {
            activity = okj::analytics::sessionActivity(m_database, session->id, &error);
            hasPeriod = error.isEmpty();
            m_activityIsLive = session->status == SessionStatus::Running;
            if (session->status == SessionStatus::Interrupted)
                status = tr("Close time estimated from the last saved checkpoint.");
            if (session->activitySince > session->openedAt)
                status = tr("Activity recorded since %1.")
                             .arg(QLocale().toString(session->activitySince.toLocalTime(), QLocale::ShortFormat));
        }
    }
    updateDaySessions(daySessions);
    m_clearButton->setEnabled(!m_sessions.isEmpty() && error.isEmpty());

    if (!error.isEmpty())
        status = tr("Could not load activity: %1").arg(error);
    else if (!hasPeriod)
        status = byDay ? tr("No activity dates recorded.") : tr("No sessions recorded.");
    m_periodStatus->setText(status);
    m_periodStatus->setVisible(!status.isEmpty());

    const QString dash = QStringLiteral("—");
    if (hasPeriod) {
        m_attendance.set(countLabel(activity.signedUp), tr("%1 sang").arg(countLabel(activity.singersWhoSang)));
        const double singers = static_cast<double>(activity.singersWhoSang);
        const auto average = singers > 0 ? QLocale().toString(static_cast<double>(activity.turns) / singers, 'f', 1)
                                         : dash;
        m_turns.set(average, tr("Singers with a turn"));
        m_queuedAndPlayed.set(tr("%1 / %2").arg(countLabel(activity.songsQueued), countLabel(activity.songsPlayed)),
                              activity.unassignedPlays > 0
                                  ? tr("%1 without a singer").arg(countLabel(activity.unassignedPlays))
                                  : tr("Adds / confirmed starts"));
        const QString gaps = activity.gaps == 1 ? tr("1 gap") : tr("%1 gaps").arg(countLabel(activity.gaps));
        m_turnover.set(gapLabel(activity.medianGapMs), gaps);
    } else {
        for (auto *metric : {&m_attendance, &m_turns, &m_queuedAndPlayed, &m_turnover})
            metric->set(dash);
    }
    setCell(m_gapTable, 0, 1, gapLabel(activity.medianReadyGapMs), true);
    setCell(m_gapTable, 1, 1, gapLabel(activity.medianEmptyGapMs), true);
    setCell(m_gapTable, 0, 2, hasPeriod ? countLabel(activity.readyGaps) : dash, true);
    setCell(m_gapTable, 1, 2, hasPeriod ? countLabel(activity.emptyGaps) : dash, true);

    const auto selection = m_singerTable->selectionModel()->selectedRows();
    const int previousRow = selection.isEmpty() ? -1 : selection.front().row();
    const auto *selected = m_singerTable->item(previousRow, 0);
    const auto singerId = selected ? selected->data(Qt::UserRole) : QVariant{};
    const QSignalBlocker blocker(m_singerTable);
    m_singers = std::move(activity.singers);
    m_singerTable->setRowCount(static_cast<int>(m_singers.size()));
    int selectedRow = 0;
    for (int row = 0; row < m_singers.size(); ++row) {
        const auto &singer = m_singers.at(row);
        setCell(m_singerTable, row, 0, singer.name)->setData(Qt::UserRole, singer.id);
        setCell(m_singerTable, row, 1, countLabel(singer.turns), true);
        if (singerId.isValid() && singerId == QVariant(singer.id))
            selectedRow = row;
    }
    if (!m_singers.isEmpty() && previousRow != selectedRow)
        m_singerTable->selectRow(selectedRow);
    updateSingerSongs();
}

void AnalyticsTab::updateSingerSongs()
{
    const auto selection = m_singerTable->selectionModel()->selectedRows();
    const int row = selection.isEmpty() ? -1 : selection.front().row();
    if (row < 0 || row >= m_singers.size()) {
        m_singerSongsLabel->setText(tr("Songs sung"));
        m_singerSongs->setRowCount(0);
        return;
    }

    const auto &singer = m_singers.at(row);
    m_singerSongsLabel->setText(tr("Songs sung by %1").arg(singer.name));
    m_singerSongs->setRowCount(static_cast<int>(singer.songs.size()));
    for (int index = 0; index < singer.songs.size(); ++index) {
        const auto &song = singer.songs.at(index);
        setCell(m_singerSongs, index, 0, song.title);
        setCell(m_singerSongs, index, 1, song.artist);
        setCell(m_singerSongs, index, 2, song.version);
        setCell(m_singerSongs, index, 3, countLabel(song.plays), true);
    }
}

void AnalyticsTab::updateLiveActivity()
{
    if (m_views->currentIndex() != ActivityView)
        return;

    refreshRotationReadiness();
    const QDate today = QDate::currentDate();
    if (m_turnoutDate != today)
        updateTypicalTurnout();

    if (m_periodPicker->view()->isVisible() || m_daySessions->view()->isVisible())
        return;

    const bool dayAppeared = !m_days.contains(today) && !okj::analytics::sessions(m_database, today).isEmpty();
    if (!m_periodError.isEmpty() || dayAppeared) {
        refresh();
        return;
    }

    if (m_activityIsLive)
        updateActivity();
}

void AnalyticsTab::updateTypicalTurnout()
{
    m_turnoutDate = QDate::currentDate();
    QString error;
    const auto recent = okj::analytics::recentTurnout(m_database, m_turnoutDate, &error);
    const auto &turnout = m_turnoutRange->currentData().toInt() == 90 ? recent.last90Days : recent.last30Days;
    m_typicalTurnout->setToolTip(error.isEmpty()
        ? tr("Median number of singers who performed per day. Includes only dates with a recorded singer performance.")
        : error);
    if (!error.isEmpty()) {
        m_turnoutDate = {};
        m_typicalTurnout->setText(tr("Turnout unavailable"));
    } else if (!turnout.medianSingers) {
        m_typicalTurnout->setText(tr("No karaoke days in this range."));
    } else {
        const double median = *turnout.medianSingers;
        const QString singers = median == 1.0 ? tr("1 singer") : tr("%1 singers")
            .arg(QLocale().toString(median, 'f', std::floor(median) == median ? 0 : 1));
        const QString days = turnout.sampleDays == 1 ? tr("1 karaoke day")
            : tr("%1 karaoke days").arg(countLabel(turnout.sampleDays));
        m_typicalTurnout->setText(tr("Median %1 · %2").arg(singers, days));
    }
}

void AnalyticsTab::updateRotationReadiness()
{
    if (!isVisible() || m_views->currentIndex() != ActivityView)
        return;

    QString error;
    const auto readiness = okj::analytics::rotationReadiness(m_database, m_playingQueueId, &error);
    m_rotationReadiness->setToolTip(error.isEmpty()
        ? tr("Current rotation. Paused singers and the song playing now are excluded.")
        : error);
    if (!error.isEmpty())
        m_rotationReadiness->setText(tr("Rotation readiness unavailable"));
    else if (readiness.activeSingers == 0)
        m_rotationReadiness->setText(tr("No active singers"));
    else
        m_rotationReadiness->setText(tr("%1 of %2 singers have a song ready")
                                         .arg(countLabel(readiness.readySingers), countLabel(readiness.activeSingers)));
}

void AnalyticsTab::reloadLifetime()
{
    m_lifetimeError.clear();
    auto songs = okj::analytics::lifetimeSongs(m_database, &m_lifetimeError);
    if (m_lifetimeError.isEmpty())
        m_lifetimeModel->replace(std::move(songs));
    updateLifetimeStatus();
}

void AnalyticsTab::updateLifetimeStatus()
{
    QString message;
    if (!m_lifetimeError.isEmpty())
        message = tr("Could not load lifetime song plays: %1").arg(m_lifetimeError);
    else if (m_lifetimeModel->rowCount() == 0)
        message = tr("No lifetime song plays recorded.");
    else if (m_lifetimeFilter->rowCount() == 0)
        message = tr("No songs match your search.");
    m_lifetimeStatus->setText(message);
    m_lifetimeStatus->setVisible(!message.isEmpty());
}

bool AnalyticsTab::trackingActive() const
{
    return m_trackingActive;
}

void AnalyticsTab::loadTrackingState()
{
    QString error;
    const bool active = okj::analytics::trackingActive(m_database, &error);
    if (error.isEmpty())
        m_trackingActive = active;
    updateTrackingControl(error);
}

void AnalyticsTab::updateTrackingControl(const QString &error)
{
    const bool loaded = error.isEmpty();
    m_trackActivity->setChecked(m_trackingActive);
    m_trackActivity->setEnabled(loaded);
    if (!loaded)
        m_trackingStatus->setText(tr("Tracking status unavailable"));
    else if (m_trackingActive)
        m_trackingStatus->setText(tr("Recording the current session."));
    else
        m_trackingStatus->setText(tr("Lifetime song plays continue."));
    m_trackingStatus->setToolTip(error);
}

void AnalyticsTab::toggleTracking()
{
    QString error;
    if (m_trackingActive) {
        QMessageBox confirm(QMessageBox::Question, tr("Stop tracking activity"),
                            tr("Keep or delete the current activity session?"), QMessageBox::Cancel, this);
        confirm.setInformativeText(tr("Lifetime song plays are kept either way."));
        auto *keep = confirm.addButton(tr("Keep Session"), QMessageBox::AcceptRole);
        auto *discard = confirm.addButton(tr("Delete Session"), QMessageBox::DestructiveRole);
        confirm.setDefaultButton(QMessageBox::Cancel);
        confirm.setEscapeButton(QMessageBox::Cancel);
        confirm.exec();
        const auto *action = confirm.clickedButton();
        if (action != keep && action != discard)
            return;

        error = okj::analytics::finishSession(m_database, QDateTime::currentDateTime(), action == discard);
    } else {
        error = okj::analytics::startSession(m_database, QDateTime::currentDateTime());
    }

    if (!error.isEmpty()) {
        QMessageBox failed(QMessageBox::Warning, tr("Could not change tracking status"), error, QMessageBox::Ok, this);
        failed.setTextFormat(Qt::PlainText);
        failed.exec();
        return;
    }

    m_trackingActive = !m_trackingActive;
    updateTrackingControl();
    if (m_trackingActive) {
        const QSignalBlocker blocker(m_scope);
        m_scope->setCurrentIndex(SessionScope);
        m_sessionId = 0;
    }
    emit trackingActiveChanged(m_trackingActive);
    reloadPeriods();
}

void AnalyticsTab::clearActivity()
{
    QMessageBox confirm(QMessageBox::Warning, tr("Clear activity history"),
                        tr("Clear all recorded Session and Day statistics? Lifetime song play counts are kept."),
                        QMessageBox::Cancel, this);
    auto *clear = confirm.addButton(tr("Clear activity history"), QMessageBox::DestructiveRole);
    confirm.setDefaultButton(QMessageBox::Cancel);
    confirm.setEscapeButton(QMessageBox::Cancel);
    confirm.exec();
    if (confirm.clickedButton() != clear)
        return;

    const auto error = okj::analytics::clearActivity(m_database, QDateTime::currentDateTime());
    if (!error.isEmpty()) {
        QMessageBox failed(QMessageBox::Warning, tr("Could not clear activity history"), error, QMessageBox::Ok, this);
        failed.setTextFormat(Qt::PlainText);
        failed.exec();
        return;
    }
    emit activityCleared();
    reloadPeriods();
}
