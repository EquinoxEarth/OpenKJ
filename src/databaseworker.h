#ifndef DATABASEWORKER_H
#define DATABASEWORKER_H

#include <QObject>
#include <QDateTime>
#include <functional>
#include <optional>
#include <QSqlDatabase>
#include <QList>
#include <QString>
#include "okjtypes.h"

class DatabaseWorker : public QObject
{
    Q_OBJECT

public:
    explicit DatabaseWorker(const QString &dbPath, QObject *parent = nullptr);
    ~DatabaseWorker() override;
    void recordKaraokePlay(const okj::QueueSong &song, const QString &historySinger,
                           const QDateTime &playedAt, std::optional<qint64> gapMs = {},
                           const QDateTime &previousEndedAt = {});
    void checkpointAnalytics();

public slots:
    void init(); // Initialize connection on worker thread
    void loadRotation();
    void loadQueue(int singerId, quint64 requestId);
    
    // Write Slots
    void addSinger(const QString &name, int positionHint, bool makeRegular);
    bool addSingerWithSong(const QString &name, int positionHint, int songId, int keyChange, bool makeRegular = false);
    void moveSinger(int oldPosition, int newPosition);
    void renameSinger(int singerId, const QString &newName);
    void deletePausedSinger(int singerId);
    void setSingerRegular(int singerId, bool isRegular);
    void clearRotation();
    void setSingerPaused(int singerId, bool paused, int anchorId);
    
    bool addSongToQueue(int singerId, int songId, int keyChange);
    void transferQueueSong(int sourceSingerId, int destinationSingerId, int queueSongId);
    void queueSongbookRequest(quint64 submission, int singerId, const QString &newSinger,
                              int positionHint, int songId, int keyChange);
    void moveQueueSong(int singerId, int oldPosition, int newPosition);
    void deleteQueueSong(int singerId, int queueSongId);
    void setQueueSongKey(int singerId, int songId, int key);
    void setQueueSongPlayed(int singerId, int songId, bool played);
    void removeAllQueueSongs(int singerId);
    void commitRotation(const QList<okj::RotationSinger> &singers, const QList<okj::RotationSinger> &expected);
    void commitQueue(int singerId, const QList<okj::QueueSong> &songs, const QList<okj::QueueSong> &expected);

signals:
    void rotationLoaded(const QList<okj::RotationSinger> &singers);
    void queueLoaded(int singerId, quint64 requestId, const QList<okj::QueueSong> &songs);
    void singerAdded(int singerId, const QString &name, int positionHint);
    void regularSingerSaved();
    void rotationUpdated();
    void singerPauseFinished(int singerId);
    void queueUpdated(int singerId);
    void queueSongTransferFinished(int sourceSingerId, int destinationSingerId, int queueSongId, bool transferred);
    void songbookRequestSaved(quint64 submission, bool committed, int existingSingerId);
    void karaokePlayRecorded(const okj::QueueSong &song, const QString &historySinger,
                             int plays, const QDateTime &playedAt);
    void writeFailed(int singerId); // -1 means rotation; reload optimistic GUI state.
    void errorOccurred(const QString &errorMsg);

private:
    bool write(int singerId, const std::function<void()> &operation);
    QString m_dbPath;
    QSqlDatabase m_db;
    bool m_hasAnalytics{false};
};

#endif // DATABASEWORKER_H
