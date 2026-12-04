#include "librarycatalog.h"

#include "librarycompanypriority.h"
#include "okjutil.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
#include <QUuid>
#include <algorithm>
#include <optional>
#include <utility>

namespace {

enum TrackColumn { Id, SongIdText, Path, Artist, Title, Excluded };

struct Match {
    int firstSongId;
    qsizetype groupIndex{-1};
};

QString groupName(const QString &text)
{
    return text.normalized(QString::NormalizationForm_KC).toCaseFolded().simplified();
}

struct FileStamp {
    QString path;
    qint64 size;
    QDateTime modified;

    bool operator==(const FileStamp &) const = default;
};

std::optional<FileStamp> stampFile(const QString &path)
{
    if (path.isEmpty())
        return {};
    const QFileInfo info(path);
    if (!info.isFile() || !info.isReadable() || info.size() <= 0)
        return {};
    const auto canonicalPath = info.canonicalFilePath();
    if (canonicalPath.isEmpty())
        return {};
    return FileStamp{canonicalPath, info.size(), info.lastModified()};
}

struct CopyCandidate {
    int songId;
    QString sourcePath;
    FileStamp primary;
    std::optional<FileStamp> audio;

    bool isCurrent() const
    {
        return stampFile(sourcePath) == primary &&
            (!audio || stampFile(findMatchingAudioFile(sourcePath)) == audio);
    }
};

QByteArray hashFile(const FileStamp &stamp, QByteArray &buffer, const std::atomic_bool &cancelled)
{
    QFile file(stamp.path);
    if (cancelled.load() || !file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 bytesRead = 0;
    while (!cancelled.load()) {
        const auto count = file.read(buffer.data(), buffer.size());
        if (count < 0 || count > stamp.size - bytesRead)
            return {};
        if (count == 0)
            return bytesRead == stamp.size ? hash.result() : QByteArray{};
        hash.addData(QByteArrayView(buffer.constData(), count));
        bytesRead += count;
    }
    return {};
}

}

okj::LibraryCatalogResult okj::scanLibraryCatalog(const QString &databasePath, const std::atomic_bool &cancelled)
{
    if (cancelled.load())
        return {.cancelled = true};

    const auto connection = QStringLiteral("library-catalog-") + QUuid::createUuid().toString();
    const auto removeConnection = qScopeGuard([&] { QSqlDatabase::removeDatabase(connection); });
    auto database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(databasePath);
    database.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=250"));
    if (!database.open() || !database.transaction())
        return {.error = database.lastError().text()};

    LibraryCatalogResult result;
    {
        // Keep just the first identity for singleton records. Only version groups
        // retain path and SongID fields in the results returned to the host window.
        QHash<QPair<QString, QString>, Match> matches;
        QSqlQuery query(database);
        query.setForwardOnly(true);
        if (!query.exec(QStringLiteral("SELECT songid, discid, path, artist, title, healthExcluded "
                                       "FROM dbSongs WHERE discid IS NULL OR discid <> '!!DROPPED!!' ORDER BY songid")))
            return {.error = query.lastError().text()};
        while (!cancelled.load() && query.next()) {
            ++result.totalTracks;
            if (query.value(Excluded).toBool()) {
                ++result.excludedTracks;
                continue;
            }
            const auto songIdText = query.value(SongIdText).toString();
            const auto company = karaokeCompanyPrefix(songIdText);
            if (company.isEmpty())
                ++result.unknownCompanyTracks;
            else
                ++result.companyCounts[company];

            const auto artist = groupName(query.value(Artist).toString());
            const auto title = groupName(query.value(Title).toString());
            if (artist.isEmpty() || title.isEmpty())
                continue;
            const auto songId = query.value(Id).toInt();
            const QPair<QString, QString> key(artist, title);
            auto match = matches.find(key);
            if (match == matches.end()) {
                matches.insert(key, {songId});
                continue;
            }
            if (match->groupIndex < 0) {
                match->groupIndex = result.groups.size();
                result.groups.append(LibraryVersionGroup{});
                result.groups.last().versions.append(LibraryVersion{.songId = match->firstSongId});
            }
            result.groups[match->groupIndex].versions.append({songId, songIdText, company, query.value(Path).toString()});
            ++result.extraEntries;
        }
        if (query.lastError().isValid())
            return {.error = query.lastError().text()};
    }

    // Fill in each group's first version under the same SQLite read snapshot.
    // Bounded lookups allow the initial pass to release singleton names first.
    constexpr qsizetype batchSize = 128;
    for (qsizetype start = 0; start < result.groups.size() && !cancelled.load(); start += batchSize) {
        QHash<int, qsizetype> groupBySong;
        QStringList bindings;
        const auto end = qMin(start + batchSize, result.groups.size());
        QSqlQuery query(database);
        query.setForwardOnly(true);
        for (auto index = start; index < end; ++index) {
            groupBySong.insert(result.groups[index].versions.constFirst().songId, index);
            bindings.append(QStringLiteral("?"));
        }
        if (!query.prepare(QStringLiteral("SELECT songid, discid, path, artist, title FROM dbSongs "
                                          "WHERE songid IN (%1)").arg(bindings.join(QLatin1Char(',')))))
            return {.error = query.lastError().text()};
        for (auto songId = groupBySong.keyBegin(); songId != groupBySong.keyEnd(); ++songId)
            query.addBindValue(*songId);
        if (!query.exec())
            return {.error = query.lastError().text()};
        while (!cancelled.load() && query.next()) {
            const auto songId = query.value(Id).toInt();
            auto &group = result.groups[groupBySong.value(songId)];
            group.artist = query.value(Artist).toString().trimmed();
            group.title = query.value(Title).toString().trimmed();
            const auto songIdText = query.value(SongIdText).toString();
            group.versions.first() = {songId, songIdText, karaokeCompanyPrefix(songIdText), query.value(Path).toString()};
            QSet<QString> companies;
            for (const auto &version : std::as_const(group.versions)) {
                if (version.company.isEmpty())
                    continue;
                if (companies.contains(version.company)) {
                    group.hasSameCompanyRepeat = true;
                    break;
                }
                companies.insert(version.company);
            }
        }
        if (query.lastError().isValid())
            return {.error = query.lastError().text()};
    }
    if (cancelled.load())
        return {.cancelled = true};
    if (!database.commit())
        return {.error = database.lastError().text()};

    std::sort(result.groups.begin(), result.groups.end(), [](const auto &left, const auto &right) {
        const auto artist = QString::compare(left.artist, right.artist, Qt::CaseInsensitive);
        return artist < 0 || (artist == 0 && QString::compare(left.title, right.title, Qt::CaseInsensitive) < 0);
    });
    if (cancelled.load())
        return {.cancelled = true};
    return result;
}

okj::LibraryCopyResult okj::verifyLibraryCopies(const QList<LibraryVersion> &versions, const std::atomic_bool &cancelled)
{
    using FileSizes = QPair<qint64, qint64>;
    using FilePair = QPair<QString, QString>;
    QHash<FileSizes, QList<CopyCandidate>> bySize;
    QSet<FilePair> seenSources;
    LibraryCopyResult result;
    for (const auto &version : versions) {
        if (cancelled.load())
            return {.cancelled = true};
        const auto primary = stampFile(version.path);
        const bool looseCdg = version.path.endsWith(QLatin1String(".cdg"), Qt::CaseInsensitive);
        const auto audio = primary && looseCdg ? stampFile(findMatchingAudioFile(version.path)) : std::nullopt;
        if (!primary || (looseCdg && !audio)) {
            result.unavailableSongIds.append(version.songId);
            continue;
        }
        const FilePair paths(primary->path, audio ? audio->path : QString{});
        if (seenSources.contains(paths))
            continue;
        seenSources.insert(paths);
        bySize[{primary->size, audio ? audio->size : 0}].append({version.songId, version.path, *primary, audio});
    }

    QByteArray buffer(256 * 1024, Qt::Uninitialized);
    QHash<QPair<QByteArray, QByteArray>, QList<CopyCandidate>> byHash;
    for (const auto &candidates : std::as_const(bySize)) {
        if (cancelled.load())
            return {.cancelled = true};
        if (candidates.size() < 2)
            continue;
        for (const auto &candidate : candidates) {
            if (cancelled.load())
                return {.cancelled = true};
            const auto primaryHash = hashFile(candidate.primary, buffer, cancelled);
            const auto audioHash = !primaryHash.isEmpty() && candidate.audio ? hashFile(*candidate.audio, buffer, cancelled) : QByteArray{};
            if (primaryHash.isEmpty() || (candidate.audio && audioHash.isEmpty())) {
                result.unavailableSongIds.append(candidate.songId);
                continue;
            }
            byHash[{primaryHash, audioHash}].append(candidate);
        }
    }
    for (const auto &candidates : std::as_const(byHash)) {
        QList<int> copies;
        for (const auto &candidate : candidates) {
            if (cancelled.load())
                return {.cancelled = true};
            if (candidate.isCurrent())
                copies.append(candidate.songId);
            else
                result.unavailableSongIds.append(candidate.songId);
        }
        if (copies.size() > 1) {
            std::sort(copies.begin(), copies.end());
            result.copyGroups.append(std::move(copies));
        }
    }
    if (cancelled.load())
        return {.cancelled = true};
    std::sort(result.copyGroups.begin(), result.copyGroups.end(), [](const auto &left, const auto &right) {
        return left.constFirst() < right.constFirst();
    });
    std::sort(result.unavailableSongIds.begin(), result.unavailableSongIds.end());
    return result;
}
