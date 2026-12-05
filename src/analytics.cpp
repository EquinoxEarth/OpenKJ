#include "analytics.h"
#include "okjtypes.h"

#include <QScopeGuard>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QStringList>
#include <QTimeZone>
#include <QVariant>

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace okj::analytics {
namespace {
QString sqlError(const QSqlQuery &query)
{
    return query.lastError().text();
}

bool run(QSqlQuery &query, const QString &sql, std::initializer_list<QVariant> values)
{
    if (!query.prepare(sql))
        return false;
    for (const auto &value : values)
        query.addBindValue(value);
    return query.exec();
}

QString execute(QSqlQuery &query, const QString &sql, std::initializer_list<QVariant> values = {})
{
    return run(query, sql, values) ? QString() : sqlError(query);
}

QString transaction(QSqlDatabase &database, const auto &operation)
{
    if (!database.transaction())
        return database.lastError().text();
    auto rollback = qScopeGuard([&database] { database.rollback(); });
    const QString error = operation();
    if (!error.isEmpty())
        return error;
    if (!database.commit())
        return database.lastError().text();
    rollback.dismiss();
    return {};
}

QString activityDate(const QDateTime &time)
{
    return time.date().toString(Qt::ISODate);
}

QDateTime storedTime(const QVariant &value)
{
    return value.isNull() ? QDateTime()
                          : QDateTime::fromMSecsSinceEpoch(value.toLongLong(), QTimeZone::LocalTime);
}

QString saveDay(QSqlQuery &query, qint64 sessionId, const QDateTime &when)
{
    return execute(query, QStringLiteral(
        "INSERT OR IGNORE INTO analyticsSessionDays(sessionId, activityDate) VALUES (?, ?)"),
        {sessionId, activityDate(when)});
}

QString seedQueue(QSqlQuery &query, qint64 sessionId, const QDateTime &now)
{
    return execute(query, QStringLiteral(
        "INSERT INTO analyticsQueueAdds(sessionId, activityDate, queueId, addedAt, counted) "
        "SELECT ?, ?, qsongid, ?, 0 FROM queueSongs WHERE COALESCE(played, 0) = 0"),
        {sessionId, activityDate(now), now.toMSecsSinceEpoch()});
}

QString seedRegularLinks(QSqlQuery &query)
{
    return execute(query, QStringLiteral(
        "INSERT OR IGNORE INTO analyticsSingerLinks(rotationId, historySingerId) "
        "SELECT rotation.singerid, profile.id FROM rotationSingers rotation "
        "JOIN historySingers profile ON profile.name = rotation.name COLLATE BINARY WHERE rotation.regular"));
}

QString deleteSessions(QSqlQuery &query, const QString &filter)
{
    const auto sessionIds = QStringLiteral("SELECT id FROM analyticsSessions WHERE ") + filter;
    const QStringList activityTables = {QStringLiteral("analyticsPlays"), QStringLiteral("analyticsQueueAdds"),
                                       QStringLiteral("analyticsAttendance"), QStringLiteral("analyticsSessionDays")};
    for (const auto &table : activityTables) {
        if (!query.exec(QStringLiteral("DELETE FROM %1 WHERE sessionId IN (%2)").arg(table, sessionIds)))
            return sqlError(query);
    }
    return execute(query, QStringLiteral("DELETE FROM analyticsSessions WHERE ") + filter);
}

QString invalidTime()
{
    return QStringLiteral("Could not record Analytics with an invalid timestamp.");
}

void setError(QString *error, const QString &value = {})
{
    if (error)
        *error = value;
}

std::optional<qint64> median(const QList<qint64> &sortedSamples)
{
    const qsizetype count = sortedSamples.size();
    if (count == 0)
        return std::nullopt;
    const qint64 upper = sortedSamples.at(count / 2);
    if (count % 2 != 0)
        return upper;
    const qint64 lower = sortedSamples.at(count / 2 - 1);
    return lower + (upper - lower) / 2;
}

TypicalTurnout typicalTurnout(QList<qint64> dailyCounts)
{
    if (dailyCounts.isEmpty())
        return {};
    std::sort(dailyCounts.begin(), dailyCounts.end());
    const auto count = dailyCounts.size();
    const auto lower = static_cast<double>(dailyCounts.at((count - 1) / 2));
    const auto upper = static_cast<double>(dailyCounts.at(count / 2));
    return {(lower + upper) / 2.0, count};
}
}

QString ensureSchema(QSqlDatabase &database)
{
    QSqlQuery query(database);
    const bool hasVisibilityColumn = database.record(QStringLiteral("analyticsSessions")).contains(QStringLiteral("wasTracking"));
    const bool hasPauseState = !database.record(QStringLiteral("analyticsTrackingState")).isEmpty();
    if (hasVisibilityColumn || hasPauseState) {
        const QStringList oldTriggers = {
            QStringLiteral("analyticsAddSinger"),
            QStringLiteral("analyticsLinkRegular"),
            QStringLiteral("analyticsLinkSavedProfile"),
            QStringLiteral("analyticsRenameSinger"),
            QStringLiteral("analyticsAddQueueEntry")
        };
        for (const auto &name : oldTriggers) {
            if (!query.exec(QStringLiteral("DROP TRIGGER IF EXISTS ") + name))
                return sqlError(query);
        }
        if (hasVisibilityColumn) {
            const auto error = deleteSessions(query, QStringLiteral("wasTracking = 0"));
            if (!error.isEmpty())
                return error;
            if (!query.exec(QStringLiteral("ALTER TABLE analyticsSessions DROP COLUMN wasTracking")))
                return sqlError(query);
        }
        if (hasPauseState && !query.exec(QStringLiteral("DROP TABLE analyticsTrackingState")))
            return sqlError(query);
    }
    const auto statements = {
        R"sql(
            CREATE TABLE IF NOT EXISTS analyticsSessions (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                openedAt INTEGER NOT NULL,
                activitySince INTEGER NOT NULL,
                lastSeenAt INTEGER NOT NULL,
                endedAt INTEGER,
                status INTEGER NOT NULL DEFAULT 0 CHECK (status IN (0, 1, 2))
            )
        )sql",
        "CREATE UNIQUE INDEX IF NOT EXISTS analyticsOneOpenSession "
        "ON analyticsSessions(status) WHERE status = 0",
        R"sql(
            CREATE TABLE IF NOT EXISTS analyticsSessionDays (
                sessionId INTEGER NOT NULL,
                activityDate TEXT NOT NULL,
                PRIMARY KEY(sessionId, activityDate)
            )
        )sql",
        "CREATE INDEX IF NOT EXISTS analyticsSessionDaysByDate ON analyticsSessionDays(activityDate)",
        R"sql(
            CREATE TABLE IF NOT EXISTS analyticsAttendance (
                sessionId INTEGER NOT NULL,
                activityDate TEXT NOT NULL,
                singerId INTEGER NOT NULL,
                singerName TEXT NOT NULL,
                PRIMARY KEY(sessionId, activityDate, singerId)
            )
        )sql",
        "CREATE INDEX IF NOT EXISTS analyticsAttendanceByDate ON analyticsAttendance(activityDate, singerId)",
        R"sql(
            CREATE TABLE IF NOT EXISTS analyticsSingerLinks (
                rotationId INTEGER PRIMARY KEY,
                historySingerId INTEGER NOT NULL
            )
        )sql",
        R"sql(
            CREATE TABLE IF NOT EXISTS analyticsQueueAdds (
                sessionId INTEGER NOT NULL,
                activityDate TEXT NOT NULL,
                queueId INTEGER NOT NULL,
                addedAt INTEGER NOT NULL,
                counted INTEGER NOT NULL DEFAULT 1,
                PRIMARY KEY(sessionId, queueId)
            )
        )sql",
        "CREATE INDEX IF NOT EXISTS analyticsQueueAddsByDate ON analyticsQueueAdds(activityDate) WHERE counted = 1",
        R"sql(
            CREATE TABLE IF NOT EXISTS analyticsPlays (
                id INTEGER PRIMARY KEY,
                sessionId INTEGER NOT NULL,
                activityDate TEXT NOT NULL,
                playedAt INTEGER NOT NULL,
                queueId INTEGER,
                singerId INTEGER,
                artist TEXT NOT NULL,
                title TEXT NOT NULL,
                version TEXT NOT NULL,
                gapMs INTEGER,
                ready INTEGER
            )
        )sql",
        "CREATE INDEX IF NOT EXISTS analyticsPlaysByDate ON analyticsPlays(activityDate, singerId)",
        "CREATE INDEX IF NOT EXISTS analyticsPlaysBySession ON analyticsPlays(sessionId, singerId)",
        "CREATE INDEX IF NOT EXISTS analyticsPlayedQueueIds ON analyticsPlays(queueId, playedAt) WHERE queueId IS NOT NULL",
        R"sql(
            CREATE TABLE IF NOT EXISTS analyticsArchivedSongs (
                songId INTEGER PRIMARY KEY,
                artist TEXT,
                title TEXT,
                version TEXT,
                path TEXT NOT NULL,
                plays INTEGER NOT NULL,
                lastPlayedAt TIMESTAMP,
                fingerprint BLOB
            )
        )sql",
        "CREATE INDEX IF NOT EXISTS analyticsArchivedSongsByPath ON analyticsArchivedSongs(path)",
        "CREATE INDEX IF NOT EXISTS analyticsLibraryPlayed ON dbSongs(plays) WHERE plays > 0",
        R"sql(
            CREATE TRIGGER IF NOT EXISTS analyticsAddSinger AFTER INSERT ON rotationSingers
            WHEN EXISTS (SELECT 1 FROM analyticsSessions WHERE status = 0)
            BEGIN
                INSERT OR IGNORE INTO analyticsSessionDays(sessionId, activityDate)
                    SELECT id, date('now', 'localtime') FROM analyticsSessions WHERE status = 0;
                INSERT OR IGNORE INTO analyticsAttendance(sessionId, activityDate, singerId, singerName)
                    SELECT id, date('now', 'localtime'), NEW.singerid, NEW.name FROM analyticsSessions WHERE status = 0;
                INSERT OR IGNORE INTO analyticsSingerLinks(rotationId, historySingerId)
                    SELECT NEW.singerid, id FROM historySingers WHERE NEW.regular AND name = NEW.name COLLATE BINARY;
                UPDATE analyticsSessions
                    SET lastSeenAt = MAX(lastSeenAt, CAST(ROUND((julianday('now') - 2440587.5) * 86400000) AS INTEGER))
                    WHERE status = 0;
            END
        )sql",
        R"sql(
            CREATE TRIGGER IF NOT EXISTS analyticsLinkRegular AFTER UPDATE OF regular ON rotationSingers
            WHEN NEW.regular AND EXISTS (SELECT 1 FROM analyticsSessions WHERE status = 0)
            BEGIN
                INSERT OR IGNORE INTO analyticsSingerLinks(rotationId, historySingerId)
                    SELECT NEW.singerid, id FROM historySingers WHERE name = NEW.name COLLATE BINARY;
            END
        )sql",
        R"sql(
            CREATE TRIGGER IF NOT EXISTS analyticsLinkSavedProfile AFTER INSERT ON historySingers
            WHEN EXISTS (SELECT 1 FROM analyticsSessions WHERE status = 0)
            BEGIN
                INSERT OR IGNORE INTO analyticsSingerLinks(rotationId, historySingerId)
                    SELECT singerid, NEW.id FROM rotationSingers WHERE regular AND name = NEW.name COLLATE BINARY;
            END
        )sql",
        R"sql(
            CREATE TRIGGER IF NOT EXISTS analyticsRenameSinger AFTER UPDATE OF name ON rotationSingers
            WHEN OLD.name IS NOT NEW.name
                AND EXISTS (SELECT 1 FROM analyticsSessions WHERE status = 0)
            BEGIN
                UPDATE analyticsAttendance SET singerName = NEW.name
                    WHERE singerId = NEW.singerid
                    AND sessionId = (SELECT id FROM analyticsSessions WHERE status = 0);
            END
        )sql",
        R"sql(
            CREATE TRIGGER IF NOT EXISTS analyticsAddQueueEntry AFTER INSERT ON queueSongs
            WHEN EXISTS (SELECT 1 FROM analyticsSessions WHERE status = 0) AND COALESCE(NEW.played, 0) = 0
            BEGIN
                INSERT INTO analyticsQueueAdds(sessionId, activityDate, queueId, addedAt)
                    SELECT id, date('now', 'localtime'), NEW.qsongid,
                           CAST(ROUND((julianday('now') - 2440587.5) * 86400000) AS INTEGER)
                    FROM analyticsSessions WHERE status = 0;
                INSERT OR IGNORE INTO analyticsSessionDays(sessionId, activityDate)
                    SELECT id, date('now', 'localtime') FROM analyticsSessions WHERE status = 0;
                INSERT OR IGNORE INTO analyticsAttendance(sessionId, activityDate, singerId, singerName)
                    SELECT sessions.id, date('now', 'localtime'), singer.singerid, singer.name
                    FROM analyticsSessions sessions JOIN rotationSingers singer ON singer.singerid = NEW.singer
                    WHERE sessions.status = 0;
                UPDATE analyticsSessions
                    SET lastSeenAt = MAX(lastSeenAt, CAST(ROUND((julianday('now') - 2440587.5) * 86400000) AS INTEGER))
                    WHERE status = 0;
            END
        )sql",
        R"sql(
            CREATE TRIGGER IF NOT EXISTS analyticsArchiveSong BEFORE DELETE ON dbSongs
            WHEN OLD.plays > 0
            BEGIN
                INSERT INTO analyticsArchivedSongs(songId, artist, title, version, path, plays, lastPlayedAt, fingerprint)
                    VALUES (OLD.songid, OLD.artist, OLD.title, OLD.discid, OLD.path, OLD.plays, OLD.lastplay, OLD.moveFingerprint);
            END
        )sql",
        R"sql(
            CREATE TRIGGER IF NOT EXISTS analyticsRestoreSong AFTER INSERT ON dbSongs
            WHEN COALESCE(NEW.plays, 0) = 0 AND 1 = (
                SELECT COUNT(*) FROM analyticsArchivedSongs archive
                WHERE archive.path = NEW.path
                  AND COALESCE(archive.artist, '') = COALESCE(NEW.artist, '') COLLATE NOCASE
                  AND COALESCE(archive.title, '') = COALESCE(NEW.title, '') COLLATE NOCASE
                  AND COALESCE(archive.version, '') = COALESCE(NEW.discid, '') COLLATE NOCASE
                  AND (archive.fingerprint = NEW.moveFingerprint
                       OR (archive.fingerprint IS NULL AND NEW.moveFingerprint IS NULL))
            )
            BEGIN
                UPDATE dbSongs SET (plays, lastplay) = (
                    SELECT archive.plays, archive.lastPlayedAt FROM analyticsArchivedSongs archive
                    WHERE archive.path = NEW.path
                      AND COALESCE(archive.artist, '') = COALESCE(NEW.artist, '') COLLATE NOCASE
                      AND COALESCE(archive.title, '') = COALESCE(NEW.title, '') COLLATE NOCASE
                      AND COALESCE(archive.version, '') = COALESCE(NEW.discid, '') COLLATE NOCASE
                      AND (archive.fingerprint = NEW.moveFingerprint
                           OR (archive.fingerprint IS NULL AND NEW.moveFingerprint IS NULL))
                ) WHERE songid = NEW.songid;
                DELETE FROM analyticsArchivedSongs
                    WHERE path = NEW.path
                      AND COALESCE(artist, '') = COALESCE(NEW.artist, '') COLLATE NOCASE
                      AND COALESCE(title, '') = COALESCE(NEW.title, '') COLLATE NOCASE
                      AND COALESCE(version, '') = COALESCE(NEW.discid, '') COLLATE NOCASE
                      AND (fingerprint = NEW.moveFingerprint
                           OR (fingerprint IS NULL AND NEW.moveFingerprint IS NULL));
            END
        )sql"
    };
    for (const auto *statement : statements) {
        if (!query.exec(QString::fromLatin1(statement)))
            return sqlError(query);
    }
    return {};
}

bool trackingActive(QSqlDatabase &database, QString *error)
{
    setError(error);
    QSqlQuery query(database);
    if (!query.exec(QStringLiteral("SELECT EXISTS (SELECT 1 FROM analyticsSessions WHERE status = 0)"))
        || !query.next()) {
        setError(error, sqlError(query));
        return false;
    }
    return query.value(0).toBool();
}

QString recoverInterruptedSessions(QSqlDatabase &database)
{
    QSqlQuery query(database);
    return execute(query, QStringLiteral(
        "UPDATE analyticsSessions SET endedAt = lastSeenAt, status = 2 WHERE status = 0"));
}

QString startSession(QSqlDatabase &database, const QDateTime &now)
{
    if (!now.isValid())
        return invalidTime();
    return transaction(database, [&] {
        QSqlQuery query(database);
        const auto timestamp = now.toMSecsSinceEpoch();
        QString error = execute(query, QStringLiteral(
            "INSERT INTO analyticsSessions(openedAt, activitySince, lastSeenAt) "
            "SELECT ?, ?, ? WHERE NOT EXISTS (SELECT 1 FROM analyticsSessions WHERE status = 0)"),
            {timestamp, timestamp, timestamp});
        if (!error.isEmpty() || query.numRowsAffected() == 0)
            return error;

        const auto sessionId = query.lastInsertId().toLongLong();
        if (error = saveDay(query, sessionId, now); !error.isEmpty())
            return error;
        if (error = execute(query, QStringLiteral(
                "INSERT INTO analyticsAttendance(sessionId, activityDate, singerId, singerName) "
                "SELECT ?, ?, singerid, name FROM rotationSingers"), {sessionId, activityDate(now)}); !error.isEmpty())
            return error;
        if (error = seedRegularLinks(query); !error.isEmpty())
            return error;
        return seedQueue(query, sessionId, now);
    });
}

QString checkpoint(QSqlDatabase &database, const QDateTime &now)
{
    if (!now.isValid())
        return invalidTime();
    QSqlQuery query(database);
    return execute(query, QStringLiteral("UPDATE analyticsSessions SET lastSeenAt = MAX(lastSeenAt, ?) WHERE status = 0"),
                   {now.toMSecsSinceEpoch()});
}

QString finishSession(QSqlDatabase &database, const QDateTime &now, bool deleteSession)
{
    if (!now.isValid())
        return invalidTime();
    if (deleteSession) {
        return transaction(database, [&] {
            QSqlQuery query(database);
            return deleteSessions(query, QStringLiteral("status = 0"));
        });
    }

    QSqlQuery query(database);
    const auto timestamp = now.toMSecsSinceEpoch();
    return execute(query, QStringLiteral(
        "UPDATE analyticsSessions SET lastSeenAt = MAX(lastSeenAt, ?), endedAt = ?, status = 1 "
        "WHERE status = 0"), {timestamp, timestamp});
}

QString clearActivity(QSqlDatabase &database, const QDateTime &now)
{
    if (!now.isValid())
        return invalidTime();
    return transaction(database, [&] {
        QSqlQuery query(database);
        const QStringList deletes = {
            QStringLiteral("DELETE FROM analyticsPlays"),
            QStringLiteral("DELETE FROM analyticsQueueAdds"),
            QStringLiteral("DELETE FROM analyticsAttendance"),
            QStringLiteral("DELETE FROM analyticsSingerLinks"),
            QStringLiteral("DELETE FROM analyticsSessionDays"),
            QStringLiteral("DELETE FROM analyticsSessions WHERE status <> 0")
        };
        for (const auto &sql : deletes) {
            if (!query.exec(sql))
                return sqlError(query);
        }
        if (!query.exec(QStringLiteral("SELECT id FROM analyticsSessions WHERE status = 0")))
            return sqlError(query);
        if (!query.next())
            return sqlError(query);
        const auto sessionId = query.value(0).toLongLong();
        query.finish();

        const auto timestamp = now.toMSecsSinceEpoch();
        QString error = execute(query, QStringLiteral(
            "UPDATE analyticsSessions SET activitySince = ?, lastSeenAt = MAX(lastSeenAt, ?) WHERE id = ?"),
            {timestamp, timestamp, sessionId});
        if (!error.isEmpty())
            return error;
        if (error = seedRegularLinks(query); !error.isEmpty())
            return error;
        return seedQueue(query, sessionId, now);
    });
}

QString recordPlay(QSqlDatabase &database, const QueueSong &song, const QDateTime &playedAt,
                   std::optional<qint64> gapMs, const QDateTime &previousEndedAt)
{
    if (!playedAt.isValid())
        return invalidTime();
    QSqlQuery query(database);
    const auto timestamp = playedAt.toMSecsSinceEpoch();
    if (!run(query, QStringLiteral("SELECT id, activitySince FROM analyticsSessions WHERE status = 0 AND activitySince <= ?"),
             {timestamp}))
        return sqlError(query);
    if (!query.next())
        return sqlError(query);
    const auto sessionId = query.value(0).toLongLong();
    const auto trackingSince = query.value(1).toLongLong();
    query.finish();

    QString singerName;
    if (song.singerId > 0) {
        if (!run(query, QStringLiteral(
                "SELECT COALESCE((SELECT name FROM rotationSingers WHERE singerid = ?), "
                "                (SELECT singerName FROM analyticsAttendance WHERE sessionId = ? AND singerId = ? "
                "                 ORDER BY activityDate DESC LIMIT 1))"),
                {song.singerId, sessionId, song.singerId}) || !query.next())
            return sqlError(query);
        singerName = query.value(0).toString();
        query.finish();
    }

    QVariant ready;
    const auto previousTimestamp = previousEndedAt.toMSecsSinceEpoch();
    if (gapMs && (*gapMs < 0 || !previousEndedAt.isValid() || previousTimestamp < trackingSince))
        gapMs.reset();
    if (gapMs && song.id > 0 && previousTimestamp <= timestamp) {
        if (!run(query, QStringLiteral(
                "SELECT addedAt FROM analyticsQueueAdds "
                "WHERE sessionId = ? AND queueId = ? AND addedAt <= ? "
                "AND NOT EXISTS (SELECT 1 FROM analyticsPlays WHERE queueId = ? AND playedAt <= ?)"),
                {sessionId, song.id, timestamp, song.id, timestamp}))
            return sqlError(query);
        if (query.next())
            ready = query.value(0).toLongLong() <= previousTimestamp;
        else if (query.lastError().isValid())
            return sqlError(query);
        query.finish();
    }

    QString error = saveDay(query, sessionId, playedAt);
    if (!error.isEmpty())
        return error;
    if (!singerName.isNull()) {
        error = execute(query, QStringLiteral(
            "INSERT OR IGNORE INTO analyticsAttendance(sessionId, activityDate, singerId, singerName) VALUES (?, ?, ?, ?)"),
            {sessionId, activityDate(playedAt), song.singerId, singerName});
        if (!error.isEmpty())
            return error;
    }

    error = execute(query, QStringLiteral(
        "INSERT INTO analyticsPlays(sessionId, activityDate, playedAt, queueId, singerId, artist, title, version, gapMs, ready) "
        "VALUES (?, ?, ?, ?, ?, COALESCE(?, ''), COALESCE(?, ''), COALESCE(?, ''), ?, ?)"),
        {sessionId, activityDate(playedAt), timestamp,
         song.id > 0 ? QVariant(song.id) : QVariant(), singerName.isNull() ? QVariant() : QVariant(song.singerId),
         song.artist, song.title, song.songId, gapMs ? QVariant(*gapMs) : QVariant(), ready});
    if (!error.isEmpty())
        return error;
    return execute(query, QStringLiteral("UPDATE analyticsSessions SET lastSeenAt = MAX(lastSeenAt, ?) WHERE id = ?"),
                   {timestamp, sessionId});
}

QList<QDate> days(QSqlDatabase &database, QString *error)
{
    setError(error);
    QList<QDate> result;
    QSqlQuery query(database);
    if (!query.exec(QStringLiteral(
            "SELECT DISTINCT activityDate FROM analyticsSessionDays ORDER BY activityDate DESC"))) {
        setError(error, sqlError(query));
        return {};
    }
    while (query.next())
        result.append(QDate::fromString(query.value(0).toString(), Qt::ISODate));
    if (query.lastError().isValid()) {
        setError(error, sqlError(query));
        return {};
    }
    return result;
}

QList<Session> sessions(QSqlDatabase &database, const QDate &date, QString *error)
{
    setError(error);
    QList<Session> result;
    QSqlQuery query(database);
    const auto select = QStringLiteral("SELECT id, openedAt, endedAt, status, activitySince FROM analyticsSessions");
    const auto order = QStringLiteral(" ORDER BY openedAt DESC, id DESC");
    const bool ok = date.isValid()
        ? run(query, select + QStringLiteral(" WHERE id IN (SELECT sessionId FROM analyticsSessionDays WHERE activityDate = ?)") + order,
              {date.toString(Qt::ISODate)})
        : query.exec(select + order);
    if (!ok) {
        setError(error, sqlError(query));
        return {};
    }
    while (query.next()) {
        result.append({query.value(0).toLongLong(), storedTime(query.value(1)), storedTime(query.value(2)),
                       static_cast<SessionStatus>(query.value(3).toInt()), storedTime(query.value(4))});
    }
    if (query.lastError().isValid()) {
        setError(error, sqlError(query));
        return {};
    }
    return result;
}

namespace {
Activity readActivity(QSqlDatabase &database, const QString &filter, const QVariant &value, QString *error)
{
    setError(error);
    Activity result;
    const QString failure = transaction(database, [&] {
        QSqlQuery query(database);
        if (!run(query, QStringLiteral("SELECT COUNT(*) FROM analyticsQueueAdds WHERE counted = 1 AND ") + filter, {value})
            || !query.next())
            return sqlError(query);
        result.songsQueued = query.value(0).toLongLong();
        query.finish();

        if (!run(query, QStringLiteral(
                "SELECT COUNT(*), COUNT(singerId) FROM analyticsPlays WHERE ") + filter, {value})
            || !query.next())
            return sqlError(query);
        result.songsPlayed = query.value(0).toLongLong();
        result.turns = query.value(1).toLongLong();
        result.unassignedPlays = result.songsPlayed - result.turns;
        query.finish();

        if (!run(query, QStringLiteral("SELECT gapMs, ready FROM analyticsPlays WHERE gapMs IS NOT NULL AND ") + filter
                        + QStringLiteral(" ORDER BY gapMs"), {value}))
            return sqlError(query);
        QList<qint64> gaps;
        QList<qint64> ready;
        QList<qint64> empty;
        while (query.next()) {
            const auto gap = query.value(0).toLongLong();
            gaps.append(gap);
            if (!query.value(1).isNull()) {
                auto &classified = query.value(1).toBool() ? ready : empty;
                classified.append(gap);
            }
        }
        if (query.lastError().isValid())
            return sqlError(query);
        result.gaps = gaps.size();
        result.readyGaps = ready.size();
        result.emptyGaps = empty.size();
        result.medianGapMs = median(gaps);
        result.medianReadyGapMs = median(ready);
        result.medianEmptyGapMs = median(empty);
        query.finish();

        // Negative profile IDs group returning regulars without overlapping positive rotation IDs.
        const auto singerDetails = QStringLiteral(R"sql(
            WITH participants AS (
                SELECT COALESCE(-links.historySingerId, registered.singerId) AS personId,
                       singerName, activityDate, sessionId, singerId
                FROM analyticsAttendance registered
                LEFT JOIN analyticsSingerLinks links ON links.rotationId = registered.singerId
                WHERE %1
            ), attendance AS (
                SELECT personId, singerName, ROW_NUMBER() OVER (
                    PARTITION BY personId ORDER BY activityDate DESC, sessionId DESC, singerId DESC
                ) AS nameRank
                FROM participants
            ), songs AS (
                SELECT COALESCE(-links.historySingerId, played.singerId) AS personId,
                       artist, title, version, COUNT(*) AS plays
                FROM analyticsPlays played
                LEFT JOIN analyticsSingerLinks links ON links.rotationId = played.singerId
                WHERE singerId IS NOT NULL AND %1
                GROUP BY personId, artist, title, version
            )
            SELECT attendance.personId, singerName, artist, title, version, plays
            FROM attendance LEFT JOIN songs ON songs.personId = attendance.personId
            WHERE nameRank = 1
            ORDER BY singerName COLLATE NOCASE, attendance.personId, plays DESC, artist COLLATE NOCASE, title COLLATE NOCASE, version
        )sql").arg(filter);
        if (!run(query, singerDetails, {value, value}))
            return sqlError(query);
        while (query.next()) {
            const auto id = query.value(0).toLongLong();
            if (result.singers.isEmpty() || result.singers.last().id != id)
                result.singers.append({id, query.value(1).toString(), 0, {}});
            if (!query.value(5).isNull()) {
                const auto plays = query.value(5).toLongLong();
                result.singers.last().turns += plays;
                result.singers.last().songs.append({query.value(2).toString(), query.value(3).toString(),
                                                    query.value(4).toString(), plays});
            }
        }
        if (query.lastError().isValid())
            return sqlError(query);
        result.signedUp = result.singers.size();
        for (const auto &singer : result.singers) {
            if (singer.turns > 0)
                ++result.singersWhoSang;
        }
        return QString();
    });
    if (!failure.isEmpty()) {
        setError(error, failure);
        return {};
    }
    return result;
}
}

Activity dayActivity(QSqlDatabase &database, const QDate &date, QString *error)
{
    return readActivity(database, QStringLiteral("activityDate = ?"), date.toString(Qt::ISODate), error);
}

Activity sessionActivity(QSqlDatabase &database, qint64 sessionId, QString *error)
{
    return readActivity(database, QStringLiteral("sessionId = ?"), sessionId, error);
}

RecentTurnout recentTurnout(QSqlDatabase &database, const QDate &today, QString *error)
{
    setError(error);
    if (!today.isValid())
        return {};

    QSqlQuery query(database);
    if (!run(query, QStringLiteral(R"sql(
        SELECT played.activityDate, COUNT(DISTINCT COALESCE(-links.historySingerId, played.singerId))
        FROM analyticsPlays played
        LEFT JOIN analyticsSingerLinks links ON links.rotationId = played.singerId
        WHERE played.activityDate BETWEEN ? AND ? AND played.singerId IS NOT NULL
        GROUP BY played.activityDate
    )sql"), {today.addDays(-89).toString(Qt::ISODate), today.toString(Qt::ISODate)})) {
        setError(error, sqlError(query));
        return {};
    }

    const auto firstRecentDate = today.addDays(-29).toString(Qt::ISODate);
    QList<qint64> counts30;
    QList<qint64> counts90;
    while (query.next()) {
        const auto count = query.value(1).toLongLong();
        counts90.append(count);
        if (query.value(0).toString() >= firstRecentDate)
            counts30.append(count);
    }
    if (query.lastError().isValid()) {
        setError(error, sqlError(query));
        return {};
    }
    return {typicalTurnout(std::move(counts30)), typicalTurnout(std::move(counts90))};
}

RotationReadiness rotationReadiness(QSqlDatabase &database, qint64 playingQueueId, QString *error)
{
    setError(error);
    QSqlQuery query(database);
    if (!run(query, QStringLiteral(R"sql(
        SELECT COALESCE(SUM(EXISTS (
            SELECT 1
            FROM queueSongs queued JOIN dbSongs song ON song.songid = queued.song
            WHERE queued.singer = singer.singerid AND queued.played = 0
                AND queued.position IS NOT NULL AND queued.qsongid <> ?
                AND song.path <> '' AND song.healthExcluded = 0
        )), 0), COUNT(*)
        FROM rotationSingers singer
        WHERE singer.paused = 0
    )sql"), {playingQueueId}) || !query.next()) {
        setError(error, sqlError(query));
        return {};
    }
    return {query.value(0).toLongLong(), query.value(1).toLongLong()};
}

QList<LifetimeSong> lifetimeSongs(QSqlDatabase &database, QString *error)
{
    setError(error);
    QList<LifetimeSong> result;
    QSqlQuery query(database);
    if (!query.exec(QStringLiteral(R"sql(
        SELECT artist, title, discid AS version, path, plays, lastplay, 0 AS archived FROM dbSongs WHERE plays > 0
        UNION ALL
        SELECT artist, title, version, path, plays, lastPlayedAt, 1 AS archived FROM analyticsArchivedSongs
        ORDER BY plays DESC, artist, title, version, path
    )sql"))) {
        setError(error, sqlError(query));
        return {};
    }
    while (query.next()) {
        result.append({query.value(0).toString(), query.value(1).toString(), query.value(2).toString(),
                       query.value(3).toString(), query.value(4).toLongLong(),
                       query.value(5).toDateTime(), query.value(6).toBool()});
    }
    if (query.lastError().isValid()) {
        setError(error, sqlError(query));
        return {};
    }
    return result;
}
}  // namespace okj::analytics
