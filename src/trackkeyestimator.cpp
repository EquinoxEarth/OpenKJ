#include "trackkeyestimator.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>

namespace {
struct TrackSource {
    QString path;
    qint64 size;
    qint64 modifiedMs;

    bool operator==(const TrackSource &) const = default;
};

std::optional<TrackSource> trackSource(const QString &trackPath)
{
    const auto path = okj::resolveTrackKeySource(trackPath);
    if (path.isEmpty())
        return {};

    const QFileInfo info(path);
    if (!info.isFile() || !info.isReadable())
        return {};

    return TrackSource{path, info.size(), info.lastModified().toMSecsSinceEpoch()};
}

QString cachePath(const QString &libraryPath)
{
    if (libraryPath.isEmpty() || libraryPath == QStringLiteral(":memory:"))
        return {};
    return QFileInfo(libraryPath).absoluteDir().filePath(QStringLiteral("track-keys.sqlite"));
}

template<typename Operation>
void withKeyCache(const QString &path, bool readOnly, Operation operation)
{
    if (path.isEmpty() || (readOnly && !QFileInfo::exists(path)))
        return;

    const auto name = QStringLiteral("track-key-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto removeConnection = qScopeGuard([&] { QSqlDatabase::removeDatabase(name); });
    auto database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    database.setDatabaseName(path);
    database.setConnectOptions(readOnly ? QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=100")
                                        : QStringLiteral("QSQLITE_BUSY_TIMEOUT=100"));
    if (database.open()) {
        QSqlQuery query(database);
        operation(query);
    }
}

void bindSource(QSqlQuery &query, const TrackSource &source)
{
    query.addBindValue(source.path);
    query.addBindValue(source.size);
    query.addBindValue(source.modifiedMs);
}

std::optional<okj::MusicalKey> cachedKey(const QString &path, const TrackSource &source)
{
    std::optional<okj::MusicalKey> key;
    withKeyCache(path, true, [&](QSqlQuery &query) {
        if (!query.prepare(QStringLiteral("SELECT pitch_class, minor FROM track_keys_v1 "
                                          "WHERE path = ? AND size = ? AND modified_ms = ?")))
            return;

        bindSource(query, source);
        if (query.exec() && query.next()) {
            bool validPitch = false;
            bool validMode = false;
            const int pitch = query.value(0).toInt(&validPitch);
            const int minor = query.value(1).toInt(&validMode);
            if (validPitch && validMode && pitch >= 0 && pitch < 12 && (minor == 0 || minor == 1))
                key = okj::MusicalKey{pitch, minor == 1};
        }
    });
    return key;
}

void saveKey(const QString &path, const TrackSource &source, const okj::MusicalKey &key)
{
    withKeyCache(path, false, [&](QSqlQuery &query) {
        if (!query.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS track_keys_v1 ("
                                       "path TEXT PRIMARY KEY NOT NULL, size INTEGER NOT NULL, "
                                       "modified_ms INTEGER NOT NULL, pitch_class INTEGER NOT NULL, "
                                       "minor INTEGER NOT NULL)")) ||
            !query.prepare(QStringLiteral("INSERT OR REPLACE INTO track_keys_v1 "
                                          "(path, size, modified_ms, pitch_class, minor) VALUES (?, ?, ?, ?, ?)")))
            return;

        bindSource(query, source);
        query.addBindValue(key.pitchClass);
        query.addBindValue(key.minor ? 1 : 0);
        query.exec();
    });
}
}

okj::TrackKeyResult okj::estimateTrackKey(const QString &libraryPath, const QString &trackPath,
                                         const std::atomic_bool &cancelled)
{
    if (cancelled.load())
        return {TrackKeyStatus::Cancelled, {}};

    const auto source = trackSource(trackPath);
    if (!source)
        return {TrackKeyStatus::Unavailable, {}};

    const auto cache = cachePath(libraryPath);
    const auto cached = cachedKey(cache, *source);
    const auto result = cached ? TrackKeyResult{TrackKeyStatus::Estimated, cached}
                               : analyzeTrackKeyAudio(source->path, cancelled);
    if (cancelled.load() || result.status == TrackKeyStatus::Cancelled)
        return {TrackKeyStatus::Cancelled, {}};
    if (trackSource(trackPath) != source)
        return {TrackKeyStatus::SourceChanged, {}};
    if (!cached && result.key && !cancelled.load())
        saveKey(cache, *source, *result.key);
    return result;
}
