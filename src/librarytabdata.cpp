#include "librarytabdata.h"
#include <QDir>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <algorithm>
#include <utility>

namespace okj {
namespace {

template<typename Work>
LibraryProblems withLibraryDatabase(const QString &databasePath, bool readOnly, Work work)
{
    LibraryProblems result;
    const auto connection = QUuid::createUuid().toString();
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
        db.setDatabaseName(databasePath);
        db.setConnectOptions(readOnly ? "QSQLITE_BUSY_TIMEOUT=2000;QSQLITE_OPEN_READONLY" : "QSQLITE_BUSY_TIMEOUT=2000");
        if (db.open())
            result = work(db);
        else
            result.error = db.lastError().text();
    }
    QSqlDatabase::removeDatabase(connection);
    return result;
}

LibraryProblems readProblems(QSqlDatabase &db, const std::atomic_bool &cancelled)
{
    LibraryProblems result;
    QSqlQuery query(db);
    query.setForwardOnly(true);
    if (!query.exec("SELECT songid, artist, title, discid, path, healthFlagged, healthExcluded, "
                    "healthIssue, healthCheckedAt FROM dbSongs "
                    "WHERE COALESCE(discid, '') <> '!!DROPPED!!' "
                    "AND (healthFlagged <> 0 OR healthExcluded <> 0 OR healthIssue > 1) "
                    "ORDER BY artist COLLATE NOCASE, title COLLATE NOCASE, songid")) {
        result.error = query.lastError().text();
        return result;
    }
    while (!cancelled.load() && query.next()) {
        result.tracks.append({
            .id = query.value(0).toInt(),
            .artist = query.value(1).toString(),
            .title = query.value(2).toString(),
            .songId = query.value(3).toString(),
            .path = query.value(4).toString(),
            .health = {.flagged = query.value(5).toBool(), .excluded = query.value(6).toBool(),
                       .issue = static_cast<LibraryTrackIssue>(query.value(7).toInt()),
                       .checkedAt = QDateTime::fromString(query.value(8).toString(), Qt::ISODateWithMs)}
        });
    }
    result.cancelled = cancelled.load();
    if (!result.cancelled)
        result.error = query.lastError().text();
    return result;
}

QString sourceForTrack(const QStringList &sources, const QString &path)
{
    const auto normalizedPath = QDir::cleanPath(QDir::fromNativeSeparators(path));
    const auto it = std::find_if(sources.cbegin(), sources.cend(), [&normalizedPath](const QString &source) {
        return normalizedPath.startsWith(source);
    });
    return it == sources.cend() ? QString{} : *it;
}

} // namespace

LibraryProblems readLibraryProblems(const QString &databasePath, const std::atomic_bool &cancelled)
{
    return withLibraryDatabase(databasePath, true, [&cancelled](QSqlDatabase &db) {
        return readProblems(db, cancelled);
    });
}

LibraryProblems checkLibraryTracks(const QString &databasePath, int id, const QString &path,
                                  const std::atomic_bool &cancelled)
{
    return withLibraryDatabase(databasePath, false, [id, &path, &cancelled](QSqlDatabase &db) {
        LibraryProblems result;
        QStringList sources;
        QSqlQuery sourceQuery(db);
        if (!sourceQuery.exec("SELECT path FROM sourceDirs")) {
            result.error = sourceQuery.lastError().text();
            return result;
        }
        while (sourceQuery.next()) {
            const auto sourcePath = sourceQuery.value(0).toString();
            if (sourcePath.isEmpty())
                continue;
            auto source = QDir::cleanPath(QDir::fromNativeSeparators(sourcePath));
            if (!source.endsWith(u'/'))
                source += u'/';
            sources.append(source);
        }
        sourceQuery.finish();
        std::sort(sources.begin(), sources.end(), [](const QString &a, const QString &b) {
            return a.size() > b.size();
        });

        struct Entry {
            int id{};
            QString path;
            bool monitored{};
            LibraryTrackIssue previousIssue{};
        };
        QSet<QString> unavailableSources;
        int afterId = 0;
        while (!cancelled.load()) {
            QSqlQuery query(db);
            query.setForwardOnly(true);
            if (id > 0) {
                query.prepare("SELECT songid, path, healthFlagged OR healthExcluded, healthIssue FROM dbSongs "
                              "WHERE songid = :id AND path = :path AND COALESCE(discid, '') <> '!!DROPPED!!'");
                query.bindValue(":id", id);
                query.bindValue(":path", path);
            } else {
                query.prepare("SELECT songid, path, healthFlagged OR healthExcluded, healthIssue FROM dbSongs "
                              "WHERE songid > :after AND COALESCE(discid, '') <> '!!DROPPED!!' "
                              "ORDER BY songid LIMIT 128");
                query.bindValue(":after", afterId);
            }
            if (!query.exec()) {
                result.error = query.lastError().text();
                return result;
            }
            QList<Entry> batch;
            while (query.next()) {
                batch.append({query.value(0).toInt(), query.value(1).toString(), query.value(2).toBool(),
                              static_cast<LibraryTrackIssue>(query.value(3).toInt())});
            }
            if (query.lastError().isValid()) {
                result.error = query.lastError().text();
                return result;
            }
            query.finish();
            if (batch.isEmpty()) {
                if (id > 0) {
                    result.error = QStringLiteral("This library track changed. Refresh and try again.");
                    return result;
                }
                break;
            }
            afterId = batch.constLast().id;

            QList<std::pair<Entry, LibraryTrackIssue>> updates;
            for (const auto &entry : batch) {
                if (cancelled.load())
                    break;
                const auto source = sourceForTrack(sources, entry.path);
                const auto issue = unavailableSources.contains(source) ? LibraryTrackIssue::SourceUnavailable
                    : checkLibraryTrack(entry.path, source, cancelled);
                if (issue == LibraryTrackIssue::Cancelled || cancelled.load())
                    break;
                const bool known = entry.monitored || entry.previousIssue > LibraryTrackIssue::NoIssueFound;
                if (issue == LibraryTrackIssue::SourceUnavailable && !source.isEmpty())
                    unavailableSources.insert(source);
                else
                    ++result.checked;
                // Keep a disconnected source visible once in the summary instead of
                // producing one problem row for every track on the drive.
                if (!known && id <= 0 && (issue == LibraryTrackIssue::SourceUnavailable ||
                                           issue == LibraryTrackIssue::NoIssueFound)) {
                    continue;
                }
                updates.append({entry, issue});
            }
            if (!updates.isEmpty() && !cancelled.load()) {
                if (!db.transaction()) {
                    result.error = db.lastError().text();
                    return result;
                }
                for (const auto &[entry, issue] : std::as_const(updates)) {
                    result.error = saveLibraryTrackCheck(db, entry.id, entry.path, issue);
                    if (!result.error.isEmpty()) {
                        db.rollback();
                        return result;
                    }
                }
                if (!db.commit()) {
                    result.error = db.lastError().text();
                    db.rollback();
                    return result;
                }
            }
            if (id > 0)
                break;
        }
        auto problems = readProblems(db, cancelled);
        problems.checked = result.checked;
        problems.checkedOfflineSources = unavailableSources.size();
        return problems;
    });
}

} // namespace okj
