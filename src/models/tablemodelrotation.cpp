#include "tablemodelrotation.h"
#include "historysingerlookup.h"
#include <QSqlQuery>
#include <QSqlError>
#include <QDateTime>
#include <QSvgRenderer>
#include <QMimeData>
#include <QJsonArray>
#include <QJsonDocument>
#include <QScopeGuard>
#include <spdlog/spdlog.h>
#include "logging.h"
#include <chrono>
#include <algorithm>

std::ostream& operator<<(std::ostream& os, const QString& s);

TableModelRotation::TableModelRotation(QObject *parent)
        : QAbstractTableModel(parent) {
    m_logger = spdlog::get("logger");
    resizeIconsForFont(m_settings.applicationFont());
    m_rotationTopSingerId = m_settings.lastRunRotationTopSingerId();
    m_treatAllSingersAsRegulars = m_settings.treatAllSingersAsRegs();
    connect(this, &QAbstractItemModel::layoutChanged, this, [this] {
        m_nightEstimatesDirty = true;
    });
    connect(this, &QAbstractItemModel::modelReset, this, [this] {
        m_nightEstimatesDirty = true;
    });
    connect(this, &TableModelRotation::rotationModified, this, &TableModelRotation::invalidateWaitEstimates);
    // The wall clock continues advancing while playback is paused or stopped.
    connect(&m_nightEstimateTimer, &QTimer::timeout, this, &TableModelRotation::notifyNightEstimatesChanged);
}

QVariant TableModelRotation::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role == Qt::FontRole) {
        auto font = m_settings.applicationFont();
        font.setBold(true);
        return font;
    }
    if (role == Qt::SizeHintRole && orientation == Qt::Horizontal) {
        switch (section) {
            case COL_REGULAR:
            case COL_PAUSE:
            case COL_DELETE:
            case COL_ID: {
                return QFontMetrics(m_settings.applicationFont()).size(Qt::TextSingleLine, "_00");
            }
            default:
                return {};
        }
    }
    if (role == Qt::DisplayRole && orientation == Qt::Horizontal) {
        switch (section) {
            case COL_NAME:
                return "Name";
            case COL_NEXT_SONG:
                return "Next Song";
            default:
                return {};
        }
    }
    return {};
}

int TableModelRotation::rowCount([[maybe_unused]]const QModelIndex &parent) const {
    return static_cast<int>(m_singers.size());
}

int TableModelRotation::columnCount([[maybe_unused]]const QModelIndex &parent) const {
    return COL_COUNT;
}

QVariant TableModelRotation::data(const QModelIndex &index, int role) const {
    if (!index.isValid())
        return {};
    switch (role) {
        case Qt::FontRole:
            return m_settings.applicationFont();
        case Qt::ToolTipRole:
            return getTooltipData(index);
        case Qt::UserRole:
            return m_singers.at(index.row()).id;
        case VenueTagRole:
            if (index.column() == COL_NAME)
                return venueTagForSinger(m_singers.at(index.row()));
            return {};
        case LikelyPastEndTimeRole:
            return singerLikelyPastEndTime(m_singers.at(index.row()).id);
        case Qt::AccessibleTextRole:
            if (index.column() == COL_NAME) {
                const auto &singer = m_singers.at(index.row());
                const auto tag = venueTagForSinger(singer);
                auto text = tag.isEmpty() ? singer.name : singer.name + u' ' + tag;
                const auto estimate = nightEstimateDescription(singer.id, QDateTime::currentDateTime());
                if (!estimate.isEmpty())
                    text += u'\n' + estimate;
                return text;
            }
            return {};
        case Qt::SizeHintRole:
            return getColumnSizeHint(index);
        case Qt::DecorationRole:
            return getDecorationRole(index);
        case Qt::TextAlignmentRole:
            if (index.column() == COL_ID)
                return Qt::AlignCenter;
            return {};
        case Qt::BackgroundRole:
            return getBackgroundRole(index);
        case Qt::ForegroundRole:
            if (m_singers.at(index.row()).id == m_currentSingerId && index.column() > 0)
                return QColor("black");
            return {};
        case Qt::DisplayRole:
            return getDisplayData(index);
        default:
            return {};
    }
}

QString TableModelRotation::venueTagForSinger(const okj::RotationSinger &singer) const
{
    if (singer.regular || m_treatAllSingersAsRegulars)
        return okj::venueTagForName(m_venueTags, singer.name);
    return {};
}

void TableModelRotation::notifyVenueTagsChanged()
{
    if (!m_singers.empty()) {
        emit dataChanged(index(0, COL_NAME), index(int(m_singers.size()) - 1, COL_NAME),
                         {VenueTagRole, Qt::ToolTipRole, Qt::AccessibleTextRole});
    }
}

void TableModelRotation::refreshVenueTags()
{
    m_venueTags = okj::regularVenueTagsByName();
    notifyVenueTagsChanged();
}

void TableModelRotation::setTreatAllSingersAsRegulars(bool enabled)
{
    if (m_treatAllSingersAsRegulars == enabled)
        return;
    m_treatAllSingersAsRegulars = enabled;
    notifyVenueTagsChanged();
}

QVariant TableModelRotation::getBackgroundRole(const QModelIndex &index) const {
    if (m_singers.at(index.row()).id == m_currentSingerId) {
        if (index.column() > 0)
            return (m_settings.theme() == 1) ? QColor(180, 180, 0) : QColor("yellow");
    } else if (index.column() == COL_NAME) {
        const auto &singer = m_singers.at(index.row());
        if (singer.id == m_rotationTopSingerId && m_settings.rotationAltSortOrder())
            return QColor("green");
        if (singer.numSongsSung() == 0)
            return QColor(140, 30, 150);
    }
    return {};
}

QVariant TableModelRotation::getDecorationRole(const QModelIndex &index) const {
    if (index.column() == COL_NAME) {
        if (getSinger(index.data(Qt::UserRole).toInt()).numSongsUnsung() > 0)
            return m_iconGreenCircle;
        return m_iconYellowCircle;
    }
    return {};
}

QVariant TableModelRotation::getColumnSizeHint(const QModelIndex &index) const {
    switch (index.column()) {
        case COL_REGULAR:
        case COL_PAUSE:
        case COL_DELETE:
        case COL_ID: {
            return QFontMetrics(m_settings.applicationFont()).size(Qt::TextSingleLine, "_00");
        }
        default:
            return {};
    }
}

QVariant TableModelRotation::getDisplayData(const QModelIndex &index) const {
    switch (index.column()) {
        case COL_ID:
            if (m_settings.rotationDisplayPosition())
                return positionTurnDistance(index.row());
            return {};
        case COL_NAME:
            return m_singers.at(index.row()).name;
        case COL_POSITION:
            return m_singers.at(index.row()).position;
        case COL_REGULAR:
            return m_singers.at(index.row()).regular;
        case COL_ADDTS:
            return m_singers.at(index.row()).addTs;
        case COL_NEXT_SONG:
            if (m_settings.rotationShowNextSong())
                return m_singers.at(index.row()).nextSongArtistTitle();
            return {};
        default:
            return {};
    }
}

QVariant TableModelRotation::getTooltipData(const QModelIndex &index) const {
    if (index.column() == COL_PAUSE)
        return tr("Pause singer");
    QString toolTipText;
    int totalWaitDuration = 0;
    const auto &singer = m_singers.at(index.row());
    QString qSongsSung = QString::number(singer.numSongsSung());
    QString qSongsUnsung = QString::number(singer.numSongsUnsung());
    QString singerDistance = QString::number(positionTurnDistance(index.row()));
    if (m_currentSingerId == singer.id) {
        toolTipText = "Current singer - Sung: " + qSongsSung + " - Unsung: " + qSongsUnsung;
    } else {
        toolTipText = "Wait: " + singerDistance + " - Sung: " + qSongsSung + " - Unsung: " + qSongsUnsung;
        totalWaitDuration = positionWaitTime(singer.position);
    }
    toolTipText += "\nTime Added: " + m_singers.at(index.row()).addTs.toString("h:mm a");
    if (totalWaitDuration > 0) {
        toolTipText += "\n" + getWaitTimeString(totalWaitDuration);
    }
    if (index.column() == COL_NAME) {
        const auto tag = venueTagForSinger(singer);
        if (!tag.isEmpty())
            toolTipText += u'\n' + tr("Venue tags: %1").arg(tag);
    }
    const auto estimate = nightEstimateDescription(singer.id, QDateTime::currentDateTime());
    if (!estimate.isEmpty())
        toolTipText += u'\n' + estimate;
    return QString(toolTipText);
}

QString TableModelRotation::getWaitTimeString(int totalWaitDuration) {
    QString output;
    int minutes = totalWaitDuration / 60;
    int seconds = totalWaitDuration % 60;
    if (seconds > 0)
        minutes++;
    if (minutes > 60) {
        int hours = minutes / 60;
        minutes = minutes % 60;
        if (hours > 1)
            output += "Est wait time: " + QString::number(hours) + " hours " + QString::number(minutes) +
                      " min";
        else
            output +=
                    "Est wait time: " + QString::number(hours) + " hour " + QString::number(minutes) + " min";
    } else
        output += "Est wait time: " + QString::number(minutes) + " min";
    return output;
}

void TableModelRotation::loadData() {
    m_logger->debug("{} requesting rotation data from background DatabaseWorker", m_loggingPrefix);
    emit requestLoadRotation();
}

void TableModelRotation::commitChanges() {
    m_logger->trace("{} [{}] Called", m_loggingPrefix, __func__);
    m_logger->debug("{} requesting commit of rotation changes to DB", m_loggingPrefix);
    QList<okj::RotationSinger> list;
    for (const auto &singer : m_singers) {
        list.append(singer);
    }
    const auto expected = m_expectedState;
    m_expectedState = list;
    emit requestCommitRotation(list, expected);
}

void TableModelRotation::onRotationLoaded(const QList<okj::RotationSinger> &singers) {
    QList<int> previousPaused, loadedPaused;
    for (const auto &singer : m_pausedSingers)
        previousPaused.append(singer.id);
    for (const auto &singer : singers)
        if (singer.paused)
            loadedPaused.append(singer.id);
    const bool changedPausedList = previousPaused != loadedPaused;
    if (changedPausedList)
        beginResetModel();
    else
        emit layoutAboutToBeChanged();
    const int oldCurrentPosition = getSinger(m_currentSingerId).position;
    m_expectedState.clear();
    m_pausedSingers.clear();
    m_singers.clear();
    for (const auto &singer : singers) {
        if (singer.paused) {
            m_pausedSingers.append(singer);
        } else {
            m_singers.push_back(singer);
            m_expectedState.append(singer);
        }
    }
    // Keep the next turn when the previous singer is paused between songs.
    if (std::any_of(m_pausedSingers.cbegin(), m_pausedSingers.cend(), [this](const auto &singer) {
        return singer.id == m_currentSingerId;
    })) {
        m_currentSingerId = -1;
        if (!m_settings.rotationAltSortOrder() && oldCurrentPosition > 0 && !m_singers.empty())
            m_currentSingerId = m_singers.at(qMin(oldCurrentPosition, int(m_singers.size())) - 1).id;
        m_settings.setCurrentRotationPosition(m_currentSingerId);
    }
    if (changedPausedList)
        endResetModel();
    else
        emit layoutChanged();
    emit rotationModified();
}

void TableModelRotation::onSingerAdded(int singerId, const QString &name, int positionHint) {
    int pos = -1;
    for (size_t i = 0; i < m_singers.size(); ++i) {
        if (m_singers[i].id == singerId) {
            pos = static_cast<int>(i);
            break;
        }
    }
    emit newSingerAdded(pos);
}

int TableModelRotation::singerAdd(const QString &name, const int positionHint, bool makeRegular) {
    m_logger->debug("{} requesting singer add: {} with positionHint {}", m_loggingPrefix, name, positionHint);
    emit requestAddSinger(name, positionHint, makeRegular);
    return -1;
}

void TableModelRotation::singerAddWithSong(const QString &name, int positionHint, int songId, int keyChange, bool makeRegular) {
    m_logger->debug("{} requesting singer add with song: {} with positionHint {}, songId {}, keyChange {}, makeRegular {}", m_loggingPrefix, name, positionHint, songId, keyChange, makeRegular);
    emit requestAddSingerWithSong(name, positionHint, songId, keyChange, makeRegular);
}

void TableModelRotation::singerMove(const int oldPosition, const int newPosition, const bool skipCommit) {
    m_logger->trace("{} [singerMove] Called with ({}, {}, {})", m_loggingPrefix, oldPosition, newPosition, skipCommit);
    auto st = std::chrono::high_resolution_clock::now();
    if (oldPosition == newPosition)
        return;
    if (auto singer = getSingerAtPosition(oldPosition); singer.isValid())
        m_logger->debug("{} Moving singer - Name: {} - Old position: {} - New position: {} - Skip DB commit: {}",
                        m_loggingPrefix, singer.name, oldPosition, newPosition, skipCommit);
    else
        m_logger->error("{} Error loading singer by position!!", m_loggingPrefix);
    emit layoutAboutToBeChanged();
    if (oldPosition > newPosition) {
        // moving up
        for (auto &singer: m_singers) {
            if (singer.position == oldPosition)
                singer.position = newPosition;
            else if (singer.position >= newPosition && singer.position < oldPosition)
                singer.position++;
        }
    } else {
        // moving down
        for (auto &singer: m_singers) {
            if (singer.position == oldPosition)
                singer.position = newPosition;
            else if (singer.position > oldPosition && singer.position <= newPosition)
                singer.position--;
        }
    }
    std::sort(m_singers.begin(), m_singers.end(), [](okj::RotationSinger &a, okj::RotationSinger &b) {
        return (a.position < b.position);
    });
    if (!skipCommit)
        commitChanges();

    emit layoutChanged();

    auto emitsSt = std::chrono::high_resolution_clock::now();

    // skipping this here because functions that use it emit rotationModified() themselves.
    if (!skipCommit)
        emit rotationModified();
    m_logger->trace("{} [singerMove] emits finished in {}ms",
                    m_loggingPrefix,
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::high_resolution_clock::now() - emitsSt).count()
    );


    m_logger->debug("{} Singer move completed.", m_loggingPrefix);
    outputRotationDebug();
    m_logger->trace("{} [singerMove] finished in {}ms",
                    m_loggingPrefix,
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::high_resolution_clock::now() - st).count()
                    );
}

void TableModelRotation::singerSetName(const int singerId, const QString &newName) {
    m_logger->debug("{} Renaming singer '{}' to '{}'", m_loggingPrefix, getSinger(singerId).name, newName);
    auto it = std::find_if(m_singers.begin(), m_singers.end(), [&singerId](okj::RotationSinger &singer) {
        return (singer.id == singerId);
    });
    if (it == m_singers.end()) {
        m_logger->critical("{} Unable to find singer!!!", m_loggingPrefix);
        return;
    }
    for (auto &singer : m_expectedState)
        if (singer.id == singerId) singer.name = newName;
    it->name = newName;
    emit dataChanged(this->index(it->position, COL_NAME), this->index(it->position, COL_NAME),
                     {Qt::DisplayRole, VenueTagRole, Qt::ToolTipRole, Qt::AccessibleTextRole});
    emit requestRenameSinger(singerId, newName);
}

void TableModelRotation::singerDelete(const int singerId) {
    m_logger->debug("{} Deleting singer id: {} name: {}", m_loggingPrefix, singerId, getSinger(singerId).name);
    if (singerId == m_rotationTopSingerId) {
        if (m_singers.size() == 1)
            m_rotationTopSingerId = -1;
        else if (getSinger(singerId).position == m_singers.size() - 1)
            m_rotationTopSingerId = getSingerAtPosition(0).id;
        else
            m_rotationTopSingerId = getSingerAtPosition(getSinger(singerId).position + 1).id;
        m_settings.setLastRunRotationTopSingerId(m_rotationTopSingerId);
    }

    emit layoutAboutToBeChanged();
    auto it = std::remove_if(m_singers.begin(), m_singers.end(), [&singerId](okj::RotationSinger &singer) {
        return (singer.id == singerId);
    });
    m_singers.erase(it, m_singers.end());
    int pos{0};
    for (auto &singer: m_singers) {
        singer.position = pos++;
    }
    emit layoutChanged();
    emit rotationModified();
    commitChanges();
    outputRotationDebug();
}

bool TableModelRotation::pausedSingerExists(const QString &name) const {
    return std::any_of(m_pausedSingers.cbegin(), m_pausedSingers.cend(), [&name](const auto &singer) {
        return singer.name.compare(name, Qt::CaseInsensitive) == 0;
    });
}

bool TableModelRotation::singerExists(const QString &name) const {
    auto it = std::find_if(m_singers.begin(), m_singers.end(), [&name](const okj::RotationSinger &singer) {
        return singer.name.compare(name, Qt::CaseInsensitive) == 0;
    });
    return (it != m_singers.end());
}

void TableModelRotation::singerSetRegular(const int singerId, const bool isRegular) {
    auto it = std::find_if(m_singers.begin(), m_singers.end(), [&singerId](okj::RotationSinger &singer) {
        return (singerId == singer.id);
    });
    if (it != m_singers.end()) {
        for (auto &singer : m_expectedState)
            if (singer.id == singerId) singer.regular = isRegular;
        it->regular = isRegular;
        emit dataChanged(this->index(it->position, COL_REGULAR), this->index(it->position, COL_REGULAR),
                         QVector<int>{Qt::DisplayRole});
        emit dataChanged(this->index(it->position, COL_NAME), this->index(it->position, COL_NAME),
                         {VenueTagRole, Qt::ToolTipRole, Qt::AccessibleTextRole});
    }
    emit requestSetSingerRegular(singerId, isRegular);
}

void TableModelRotation::singerMakeRegular(const int singerId) {
    singerSetRegular(singerId, true);
}

void TableModelRotation::singerDisableRegularTracking(const int singerId) {
    singerSetRegular(singerId, false);
}

bool TableModelRotation::regularHistoryMatches(const QString &savedName, const QString &rotationName) const
{
    if (savedName == rotationName)
        return true;
    QSqlQuery query;
    try {
        const int savedId = okj::findHistorySingerId(query, savedName);
        return savedId > 0 && savedId == okj::findHistorySingerId(query, rotationName);
    } catch (const std::runtime_error &error) {
        m_logger->warn("{} Could not match regular singer: {}", m_loggingPrefix, error.what());
        return false;
    }
}

bool TableModelRotation::historySingerExists(const QString &name) const {
    auto hSingers = historySingers();
    auto it = std::find_if(hSingers.begin(), hSingers.end(), [&name](QString &hSinger) {
        return (name.toLower() == hSinger.toLower());
    });
    return (it != hSingers.end());
}

QStringList TableModelRotation::singers() const {
    QStringList names;
    names.reserve(static_cast<int>(m_singers.size()));
    for (const auto &singer: m_singers) {
        names.push_back(singer.name);
    }
    return names;
}

QStringList TableModelRotation::historySingers() const {
    QStringList names;
    QSqlQuery query;
    query.exec("SELECT name FROM historySingers");
    if (auto lastError = query.lastError(); lastError.type() != QSqlError::NoError)
        m_logger->error("{} DB error! Unable to read history singers data from the db on disk! Error: {}",
                        m_loggingPrefix, lastError.text());
    while (query.next())
        names << query.value(0).toString();

    return names;
}

int TableModelRotation::estimatedTurnSeconds(const okj::RotationSinger &singer) const
{
    if (singer.nextSongPath().isEmpty() && m_settings.estimationSkipEmptySingers())
        return 0;
    const int durationMs = singer.nextSongDurationMs();
    const int seconds = durationMs > 0 ? durationMs / 1000 : m_settings.estimationEmptySongLength();
    return seconds + m_settings.estimationSingerPad();
}

void TableModelRotation::invalidateWaitEstimates()
{
    m_nightEstimatesDirty = true;
    notifyNightEstimatesChanged();
}

void TableModelRotation::setNightEndTime(const QDateTime &endTime)
{
    if (m_nightEndTime == endTime)
        return;
    m_nightEndTime = endTime;
    if (endTime.isValid())
        m_nightEstimateTimer.start(1000);
    else
        m_nightEstimateTimer.stop();
    invalidateWaitEstimates();
}

void TableModelRotation::setPlaybackActive(bool active)
{
    if (m_playbackActive == active)
        return;
    m_playbackActive = active;
    m_nightEstimatesDirty = true;
    if (m_nightEndTime.isValid())
        notifyNightEstimatesChanged();
}

void TableModelRotation::setCurRemainSecs(int secs)
{
    secs = qMax(0, secs);
    if (m_remainSecs == secs)
        return;
    m_remainSecs = secs;
    m_nightEstimatesDirty = true;
    if (m_nightEndTime.isValid())
        notifyNightEstimatesChanged();
}

void TableModelRotation::rebuildNightEstimates() const
{
    if (!m_nightEstimatesDirty)
        return;
    m_nextTurnWaitSeconds.clear();
    qint64 wait = m_playbackActive ? qint64(m_remainSecs) + m_settings.estimationSingerPad() : 0;
    const bool includeEmpty = !m_settings.estimationSkipEmptySingers();
    for (const int row : upcomingSingerPositions(int(m_singers.size()), includeEmpty)) {
        const auto &singer = m_singers[row];
        // The current singer's queued turn comes last in upcomingSingerPositions().
        m_nextTurnWaitSeconds.insert(singer.id, wait);
        wait += estimatedTurnSeconds(singer);
    }
    m_nightEstimatesDirty = false;
}

bool TableModelRotation::singerLikelyPastEndTime(int singerId, const QDateTime &now) const
{
    return !(m_playbackActive && singerId == m_currentSingerId) && nextTurnStartsAtOrAfterEndTime(singerId, now);
}

bool TableModelRotation::nextTurnStartsAtOrAfterEndTime(int singerId, const QDateTime &now) const
{
    if (!m_nightEndTime.isValid() || !now.isValid())
        return false;
    rebuildNightEstimates();
    const auto turn = m_nextTurnWaitSeconds.constFind(singerId);
    return turn != m_nextTurnWaitSeconds.cend() && now.addSecs(*turn) >= m_nightEndTime;
}

void TableModelRotation::notifyNightEstimatesChanged()
{
    if (!m_singers.empty())
        emit dataChanged(index(0, COL_ID), index(rowCount({}) - 1, COL_COUNT - 1),
                         {LikelyPastEndTimeRole, Qt::ToolTipRole, Qt::AccessibleTextRole});
    emit nightEstimatesChanged();
}

QString TableModelRotation::nightEstimateDescription(int singerId, const QDateTime &now) const
{
    if (!m_nightEndTime.isValid() || (m_playbackActive && singerId == m_currentSingerId))
        return {};
    rebuildNightEstimates();
    const auto turn = m_nextTurnWaitSeconds.constFind(singerId);
    if (turn == m_nextTurnWaitSeconds.cend())
        return {};
    const auto start = now.addSecs(*turn);
    auto text = tr("Estimated next turn: %1. Night ends: %2.")
        .arg(start.toString("ddd h:mm AP"), m_nightEndTime.toString("ddd h:mm AP"));
    if (start >= m_nightEndTime)
        text += u' ' + tr("Unlikely to sing before the end time.");
    return text;
}

int TableModelRotation::rotationDuration() const {
    int secs = 0;
    for (const auto &singer: m_singers) {
        secs += estimatedTurnSeconds(singer);
    }
    return secs;
}

void TableModelRotation::clearRotation() {
    m_logger->debug("{} Clearing rotation", m_loggingPrefix);
    emit layoutAboutToBeChanged();
    m_singers.clear();
    m_expectedState.clear();
    m_pausedSingers.clear();
    m_settings.setCurrentRotationPosition(-1);
    m_currentSingerId = -1;
    emit layoutChanged();
    emit rotationModified();
    emit requestClearRotation();
}

int TableModelRotation::currentSinger() const {
    return m_currentSingerId;
}

void TableModelRotation::setCurrentSinger(const int currentSingerId) {
    m_logger->debug("{} Setting singer id: {} name: '{}' as the current rotation singer", m_loggingPrefix,
                    currentSingerId,
                    getSinger(currentSingerId).name);
    emit layoutAboutToBeChanged();
    m_currentSingerId = currentSingerId;
    emit rotationModified();
    emit layoutChanged();
    m_settings.setCurrentRotationPosition(currentSingerId);
}

void TableModelRotation::outputRotationDebug() {
    m_logger->debug("{} -- Rotation debug output --", m_loggingPrefix);
    m_logger->debug("{} singerid    position    regular    added                name", m_loggingPrefix);
    int expectedPosition = 0;
    bool needsRepair = false;
    for (const auto &singer: m_singers) {
        m_logger->debug("{}      {:03}         {:03}     {:5}     {}    {}", m_loggingPrefix, singer.id,
                        singer.position, singer.regular, singer.addTs.toString("dd.MM.yy hh:mm:ss"),
                        singer.name);
        if (singer.position != expectedPosition) {
            needsRepair = true;
            m_logger->critical("{} ERROR DETECTED!!! - Singer position does not match expected position!",
                               m_loggingPrefix);
        }
        expectedPosition++;
    }
    m_logger->debug("{} -- Rotation debug output end --", m_loggingPrefix);
    if (needsRepair)
        fixSingerPositions();
}

void TableModelRotation::fixSingerPositions() {
    m_logger->error("{} Attempting to recover from corrupted rotation data", m_loggingPrefix);
    emit layoutAboutToBeChanged();
    int pos{0};
    for (auto &singer: m_singers) {
        singer.position = pos++;
    }
    emit layoutChanged();
    commitChanges();
    m_logger->error("{} Repair complete", m_loggingPrefix);
}

void TableModelRotation::resizeIconsForFont(const QFont &font) {
    m_curFontHeight = QFontMetrics(font).height();
    m_iconGreenCircle = QImage(m_curFontHeight / 3, m_curFontHeight / 3, QImage::Format_ARGB32);
    m_iconYellowCircle = QImage(m_curFontHeight / 3, m_curFontHeight / 3, QImage::Format_ARGB32);
    m_iconGreenCircle.fill(Qt::transparent);
    m_iconYellowCircle.fill(Qt::transparent);
    QPainter painterGreenCircle(&m_iconGreenCircle);
    QPainter painterYellowCircle(&m_iconYellowCircle);
    painterGreenCircle.setBrush(Qt::green);
    painterGreenCircle.drawEllipse(m_iconGreenCircle.rect().center(), m_curFontHeight / 6, m_curFontHeight / 6);
    painterYellowCircle.setBrush(Qt::darkGray);
    painterYellowCircle.drawEllipse(m_iconYellowCircle.rect().center(), m_curFontHeight / 6, m_curFontHeight / 6);
}

void ItemDelegateRotation::resizeIconsForFont(const QFont &font) {
    QString thm = (m_settings.theme() == 1) ? ":/theme/Icons/okjbreeze-dark/" : ":/theme/Icons/okjbreeze/";
    m_curFontHeight = QFontMetrics(font).height();
    m_iconDelete = QImage(m_curFontHeight, m_curFontHeight, QImage::Format_ARGB32);
    m_iconCurSinger = QImage(m_curFontHeight, m_curFontHeight, QImage::Format_ARGB32);
    m_iconRegularOn = QImage(m_curFontHeight, m_curFontHeight, QImage::Format_ARGB32);
    m_iconRegularOff = QImage(m_curFontHeight, m_curFontHeight, QImage::Format_ARGB32);
    m_iconPause = QImage(m_curFontHeight, m_curFontHeight, QImage::Format_ARGB32);
    m_iconPause.fill(Qt::transparent);
    QPainter painterPause(&m_iconPause);
    QSvgRenderer pauseRenderer(thm + "actions/16/media-playback-pause.svg");
    pauseRenderer.render(&painterPause);
    m_iconDelete.fill(Qt::transparent);
    m_iconCurSinger.fill(Qt::transparent);
    m_iconRegularOn.fill(Qt::transparent);
    m_iconRegularOff.fill(Qt::transparent);
    QPainter painterDelete(&m_iconDelete);
    QPainter painterPlaying(&m_iconCurSinger);
    QPainter painterRegularOn(&m_iconRegularOn);
    QPainter painterRegularOff(&m_iconRegularOff);
    QSvgRenderer svgRendererDelete(thm + "actions/16/edit-delete.svg");
    QSvgRenderer svgRendererCurSinger(thm + "status/16/mic-on.svg");
    QSvgRenderer svgRendererRegularOn(thm + "actions/16/im-user-online.svg");
    QSvgRenderer svgRendererRegularOff(thm + "actions/16/im-user.svg");
    svgRendererDelete.render(&painterDelete);
    svgRendererCurSinger.render(&painterPlaying);
    svgRendererRegularOn.render(&painterRegularOn);
    svgRendererRegularOff.render(&painterRegularOff);
}

[[maybe_unused]] ItemDelegateRotation::ItemDelegateRotation(QObject *parent) :
        QItemDelegate(parent) {
    resizeIconsForFont(m_settings.applicationFont());
}

void
ItemDelegateRotation::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const {
    painter->save();
    const auto restorePainter = qScopeGuard([painter] { painter->restore(); });
    if (index.data(TableModelRotation::LikelyPastEndTimeRole).toBool())
        painter->setOpacity(painter->opacity() * 0.4);
    if (index.column() == TableModelRotation::COL_NAME) {
        const auto tag = index.data(TableModelRotation::VenueTagRole).toString();
        if (!tag.isEmpty()) {
            auto opt = setOptions(index, option);
            const auto background = index.data(Qt::BackgroundRole).value<QColor>();
            if (background.isValid())
                opt.backgroundBrush = background;
            const auto icon = decoration(opt, index.data(Qt::DecorationRole));
            auto iconRect = rect(opt, index, Qt::DecorationRole);
            auto textRect = rect(opt, index, Qt::DisplayRole);
            QRect checkRect;
            doLayout(opt, &checkRect, &iconRect, &textRect, false);
            painter->save();
            painter->setClipRect(opt.rect, Qt::IntersectClip);
            drawBackground(painter, opt, index);
            drawDecoration(painter, opt, iconRect, icon);
            okj::drawVenueTaggedName(painter, opt, textRect, index.data().toString(), tag);
            drawFocus(painter, opt, textRect);
            painter->restore();
            return;
        }
    }
    if (index.column() == TableModelRotation::COL_ID) {
        if (index.data(Qt::UserRole).toInt() == m_currentSinger) {
            int topPad = (option.rect.height() - m_curFontHeight) / 2;
            int leftPad = (option.rect.width() - m_curFontHeight) / 2;
            painter->drawImage(
                    QRect(option.rect.x() + leftPad, option.rect.y() + topPad, m_curFontHeight, m_curFontHeight),
                    m_iconCurSinger);
            return;
        }
    } else if (index.column() == TableModelRotation::COL_REGULAR) {
        int topPad = (option.rect.height() - m_curFontHeight) / 2;
        int leftPad = (option.rect.width() - m_curFontHeight) / 2;
        if (index.data().toBool())
            painter->drawImage(
                    QRect(option.rect.x() + leftPad, option.rect.y() + topPad, m_curFontHeight, m_curFontHeight),
                    m_iconRegularOn);
        else
            painter->drawImage(
                    QRect(option.rect.x() + leftPad, option.rect.y() + topPad, m_curFontHeight, m_curFontHeight),
                    m_iconRegularOff);
        return;
    } else if (index.column() == TableModelRotation::COL_PAUSE ||
               index.column() == TableModelRotation::COL_DELETE) {
        int topPad = (option.rect.height() - m_curFontHeight) / 2;
        int leftPad = (option.rect.width() - m_curFontHeight) / 2;
        painter->drawImage(QRect(option.rect.x() + leftPad, option.rect.y() + topPad, m_curFontHeight, m_curFontHeight),
                           index.column() == TableModelRotation::COL_PAUSE ? m_iconPause : m_iconDelete);
        return;
    }
    QItemDelegate::paint(painter, option, index);
}

QSize ItemDelegateRotation::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    auto hint = QItemDelegate::sizeHint(option, index);
    if (index.column() == TableModelRotation::COL_NAME) {
        const auto tag = index.data(TableModelRotation::VenueTagRole).toString();
        if (!tag.isEmpty())
            hint.rwidth() += setOptions(index, option).fontMetrics.horizontalAdvance(u' ' + tag);
    }
    return hint;
}

void ItemDelegateRotation::setCurrentSinger(const int singerId) {
    m_currentSinger = singerId;
}


QStringList TableModelRotation::mimeTypes() const {
    return {
            "integer/songid",
            "integer/rotationpos",
            "application/rotsingers"
    };
}

QMimeData *TableModelRotation::mimeData(const QModelIndexList &indexes) const {

    auto mimeData = new QMimeData();
    if (indexes.isEmpty())
        return mimeData;
    mimeData->setData("integer/rotationpos",
                      indexes.at(0).sibling(indexes.at(0).row(), COL_POSITION).data().toByteArray().data());
    QJsonArray jArr;
    for (const auto &index: indexes) {
        // only act on one column to avoid duplicate singerIds in the list for each col
        if (index.column() != COL_NAME)
            continue;
        jArr.append(index.data(Qt::UserRole).toInt());
    }
    mimeData->setData("application/rotsingers", QJsonDocument(jArr).toJson());
    return mimeData;
}

bool TableModelRotation::canDropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                                         const QModelIndex &parent) const {
    if (parent.row() == -1 && !data->hasFormat("integer/rotationpos"))
        return false;
    if ((data->hasFormat("integer/songid")) || (data->hasFormat("integer/rotationpos")))
        return true;
    return false;
}

bool TableModelRotation::dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                                      const QModelIndex &parent) {
    if (action == Qt::MoveAction && data->hasFormat("application/rotsingers")) {
        QJsonDocument jDoc = QJsonDocument::fromJson(data->data("application/rotsingers"));
        QJsonArray jArr = jDoc.array();
        auto ids = jArr.toVariantList();
        size_t dropRow;
        if (parent.row() >= 0)
            dropRow = parent.row();
        else if (row >= 0)
            dropRow = row;
        else
            dropRow = m_singers.size() - 1;
        if (getSinger(ids.at(0).toInt()).position > dropRow)
            std::reverse(ids.begin(), ids.end());
        for (const auto &val: ids) {
            singerMove(getSinger(val.toInt()).position, static_cast<int>(dropRow), true);
        }
        commitChanges();
        emit rotationModified();
        if (dropRow == m_singers.size() - 1) {
            // moving to bottom
            emit singersMoved(static_cast<int>(m_singers.size() - ids.size()), 0,
                              static_cast<int>(m_singers.size() - 1), columnCount(QModelIndex()) - 1);
        } else if (getSinger(ids.at(0).toInt()).position < dropRow) {
            // moving down
            emit singersMoved(static_cast<int>(dropRow - ids.size() + 1), 0, static_cast<int>(dropRow),
                              columnCount(QModelIndex()) - 1);
        } else {
            // moving up
            emit singersMoved(static_cast<int>(dropRow), 0, static_cast<int>(dropRow + ids.size() - 1),
                              columnCount(QModelIndex()) - 1);
        }
        return true;
    }

    if (data->hasFormat("integer/songid")) {
        unsigned int dropRow;
        if (parent.row() >= 0) {
            dropRow = parent.row();
        } else if (row >= 0) {
            dropRow = row;
        } else {
            dropRow = m_singers.size();
        }
        emit songDroppedOnSinger(
                index(static_cast<int>(dropRow), 0).data(Qt::UserRole).toInt(),
                data->data("integer/songid").toInt(),
                static_cast<int>(dropRow)
        );
    }
    return false;
}

Qt::DropActions TableModelRotation::supportedDropActions() const {
    return Qt::CopyAction | Qt::MoveAction;
}

Qt::ItemFlags TableModelRotation::flags([[maybe_unused]]const QModelIndex &index) const {
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled;
}

int TableModelRotation::singerTurnDistance(const int singerId) const {
    return positionTurnDistance(getSinger(singerId).position);
}

void TableModelRotation::setRotationTopSingerId(const int id) {
    m_rotationTopSingerId = id;
    m_settings.setLastRunRotationTopSingerId(id);
}

const okj::RotationSinger &TableModelRotation::getSingerAtPosition(int position) const {
    if (position < 0 || position > m_singers.size() - 1)
        return InvalidSinger;
    return m_singers.at(position);
}

const okj::RotationSinger &TableModelRotation::getSinger(int singerId) const {
    auto it = std::find_if(m_singers.begin(), m_singers.end(), [&singerId](const okj::RotationSinger &singer) {
        return singer.id == singerId;
    });
    if (it == m_singers.end())
        return InvalidSinger;
    return *it;
}

const okj::RotationSinger &TableModelRotation::getSingerByName(const QString &name, Qt::CaseSensitivity match) const
{
    const okj::RotationSinger *candidate = nullptr;
    bool ambiguous = false;
    for (const auto &singer : m_singers) {
        if (singer.name == name)
            return singer;
        if (match == Qt::CaseInsensitive && singer.name.compare(name, Qt::CaseInsensitive) == 0) {
            if (candidate)
                ambiguous = true;
            candidate = &singer;
        }
    }
    return candidate && !ambiguous ? *candidate : InvalidSinger;
}

QList<int> TableModelRotation::upcomingSingerPositions(int limit, bool includeEmpty, int excludedSingerId) const
{
    QList<int> positions;
    const int count = static_cast<int>(m_singers.size());
    if (count == 0 || limit <= 0)
        return positions;

    const auto current = std::find_if(m_singers.begin(), m_singers.end(), [this](const auto &singer) {
        return singer.id == m_currentSingerId;
    });
    const int currentRow = current == m_singers.end() ? -1
        : static_cast<int>(std::distance(m_singers.begin(), current));
    const bool keepCurrentOnTop = m_settings.rotationAltSortOrder() && currentRow >= 0;
    const int start = currentRow < 0 || keepCurrentOnTop ? 0 : (currentRow + 1) % count;
    positions.reserve(qMin(limit, count));
    // In keep-current-on-top mode, leave the remaining singers in row order
    // and put another turn for the current singer last. This is also the order
    // after that singer is moved to the bottom at the end of playback.
    for (int step = 0; step < count && positions.size() < limit; ++step) {
        int row = (start + step) % count;
        if (keepCurrentOnTop)
            row = step == count - 1 ? currentRow : (step < currentRow ? step : step + 1);
        const auto &singer = m_singers[row];
        if (singer.isValid() && singer.id != excludedSingerId && (includeEmpty || !singer.nextSongPath().isEmpty()))
            positions.append(row);
    }
    return positions;
}

okj::RotationSinger TableModelRotation::nextSinger() const
{
    const auto positions = upcomingSingerPositions(1, false);
    return positions.isEmpty() ? InvalidSinger : m_singers[positions.first()];
}

int TableModelRotation::resumeAfterSingerId(bool upNext) const
{
    if (upNext) {
        const auto &current = getSinger(m_currentSingerId);
        return current.isValid() ? current.id : -1;
    }

    // Anchor to the next turn in the rotation, even if autoplay would skip it.
    const auto positions = upcomingSingerPositions(1, true);
    if (positions.isEmpty())
        return -1;

    const int nextId = m_singers[positions.first()].id;
    if (nextId == m_currentSingerId && m_settings.rotationAltSortOrder())
        return -1;
    return nextId;
}

QStringList TableModelRotation::upcomingSingerNames(int limit, bool includeEmpty, bool hidePastEndTime,
                                                    int excludedSingerId) const
{
    QStringList names;
    if (limit <= 0)
        return names;
    const auto now = hidePastEndTime && m_nightEndTime.isValid() ? QDateTime::currentDateTime() : QDateTime{};
    const int candidateLimit = now.isValid() ? int(m_singers.size()) : limit;
    for (const int row : upcomingSingerPositions(candidateLimit, includeEmpty, excludedSingerId)) {
        const auto &singer = m_singers[row];
        if (now.isValid() && nextTurnStartsAtOrAfterEndTime(singer.id, now))
            continue;
        names.append(singer.name);
        if (names.size() == limit)
            break;
    }
    return names;
}

size_t TableModelRotation::singerCount() {
    return m_singers.size();
}

int TableModelRotation::positionTurnDistance(int position) const {
    const auto &curSinger = getSinger(m_currentSingerId);
    if (position > curSinger.position)
        return position - curSinger.position;
    else if (position < curSinger.position)
        return static_cast<int>(m_singers.size() - curSinger.position) + position;
    return 0;
}

int TableModelRotation::positionWaitTime(int position) const {
    if (position < 0 || position > m_singers.size() - 1)
        return 0;

    const auto &curSinger = getSinger(m_currentSingerId);
    const auto &singer = getSingerAtPosition(position);
    int totalWaitDuration{0};

    if (curSinger.position == singer.position)
        return 0;

    if (curSinger.position < singer.position) {
        for (int i = curSinger.position; i < singer.position; i++) {
            const auto &loopSinger = getSingerAtPosition(i);
            if (i == curSinger.position) {
                totalWaitDuration += m_remainSecs;
            } else if (loopSinger.id != singer.id) {
                int nextDuration = estimatedTurnSeconds(loopSinger);
                totalWaitDuration += nextDuration;
            }
        }
        return totalWaitDuration;
    }

    if (curSinger.position > singer.position) {
        for (int i = 0; i < singer.position; i++) {
            const auto &loopSinger = getSingerAtPosition(i);
            if (loopSinger.id != singer.id) {
                int nextDuration = estimatedTurnSeconds(loopSinger);
                totalWaitDuration += nextDuration;
            }
        }
        for (int i = curSinger.position; i < m_singers.size(); i++) {
            const auto &loopSinger = getSingerAtPosition(i);
            if (i == curSinger.position)
                totalWaitDuration += m_remainSecs;
            else if (loopSinger.id != singer.id) {
                int nextDuration = estimatedTurnSeconds(loopSinger);
                totalWaitDuration += nextDuration;
            }
        }
        return totalWaitDuration;
    }

    return 0;
}
