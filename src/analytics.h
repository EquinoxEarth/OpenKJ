#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

#include <optional>

class QSqlDatabase;

namespace okj {
struct QueueSong;

namespace analytics {

enum class SessionStatus { Running, Finished, Interrupted };

struct Session {
    qint64 id = 0;
    QDateTime openedAt;
    QDateTime endedAt;
    SessionStatus status = SessionStatus::Running;
    QDateTime activitySince;
};

struct Song {
    QString artist;
    QString title;
    QString version;
    qint64 plays = 0;
};

struct Singer {
    qint64 id = 0;
    QString name;
    qint64 turns = 0;
    QList<Song> songs;
};

struct Activity {
    qint64 signedUp = 0;
    qint64 singersWhoSang = 0;
    qint64 songsQueued = 0;
    qint64 songsPlayed = 0;
    qint64 unassignedPlays = 0;
    qint64 turns = 0;
    std::optional<qint64> medianGapMs;
    std::optional<qint64> medianReadyGapMs;
    std::optional<qint64> medianEmptyGapMs;
    qint64 gaps = 0;
    qint64 readyGaps = 0;
    qint64 emptyGaps = 0;
    QList<Singer> singers;
};

struct TypicalTurnout {
    std::optional<double> medianSingers;
    qint64 sampleDays = 0;
};

struct RecentTurnout {
    TypicalTurnout last30Days;
    TypicalTurnout last90Days;
};

struct RotationReadiness {
    qint64 readySingers = 0;
    qint64 activeSingers = 0;
};

struct LifetimeSong {
    QString artist;
    QString title;
    QString version;
    QString path;
    qint64 plays = 0;
    QDateTime lastPlayedAt;
    bool archived = false;
};

QString ensureSchema(QSqlDatabase &database);
bool trackingActive(QSqlDatabase &database, QString *error = nullptr);
QString recoverInterruptedSessions(QSqlDatabase &database);
QString startSession(QSqlDatabase &database, const QDateTime &now);
QString checkpoint(QSqlDatabase &database, const QDateTime &now);
QString finishSession(QSqlDatabase &database, const QDateTime &now, bool deleteSession = false);
QString clearActivity(QSqlDatabase &database, const QDateTime &now);
// Use the caller's transaction so confirmed plays and library counts commit together.
QString recordPlay(QSqlDatabase &database, const QueueSong &song, const QDateTime &playedAt,
                   std::optional<qint64> gapMs, const QDateTime &previousEndedAt = {});

QList<QDate> days(QSqlDatabase &database, QString *error = nullptr);
QList<Session> sessions(QSqlDatabase &database, const QDate &date = {}, QString *error = nullptr);
Activity dayActivity(QSqlDatabase &database, const QDate &date, QString *error = nullptr);
Activity sessionActivity(QSqlDatabase &database, qint64 sessionId, QString *error = nullptr);
RecentTurnout recentTurnout(QSqlDatabase &database, const QDate &today, QString *error = nullptr);
RotationReadiness rotationReadiness(QSqlDatabase &database, qint64 playingQueueId = 0, QString *error = nullptr);
QList<LifetimeSong> lifetimeSongs(QSqlDatabase &database, QString *error = nullptr);

}  // namespace analytics
}  // namespace okj
