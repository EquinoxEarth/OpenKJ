#include "librarycatalog.h"

#include <QCoreApplication>
#include <QFile>
#include <QScopeGuard>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <cstdio>
#include <stdexcept>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void checkCatalog(const QString &databasePath)
{
    const QString connection = QStringLiteral("catalog-fixture");
    const auto removeConnection = qScopeGuard([&] { QSqlDatabase::removeDatabase(connection); });
    auto database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(databasePath);
    require(database.open(), qPrintable(database.lastError().text()));
    QSqlQuery query(database);
    require(query.exec(QStringLiteral("CREATE TABLE dbSongs (songid INTEGER PRIMARY KEY, discid TEXT COLLATE NOCASE, "
                                      "path TEXT NOT NULL UNIQUE, artist TEXT, title TEXT, healthExcluded INTEGER NOT NULL)")),
            qPrintable(query.lastError().text()));
    const auto add = [&](int id, const QString &artist, const QString &title, const QString &songId, bool excluded = false) {
        require(query.prepare(QStringLiteral("INSERT INTO dbSongs VALUES (?, ?, ?, ?, ?, ?)")), qPrintable(query.lastError().text()));
        query.addBindValue(id);
        query.addBindValue(songId);
        query.addBindValue(QStringLiteral("/library/%1.zip").arg(id));
        query.addBindValue(artist);
        query.addBindValue(title);
        query.addBindValue(excluded);
        require(query.exec(), qPrintable(query.lastError().text()));
    };
    add(1, QStringLiteral("Beyoncé  Band"), QStringLiteral("Ｄance"), QStringLiteral(" SC001"));
    add(2, QStringLiteral("BEYONCE\u0301\tBAND"), QStringLiteral("dance"), QStringLiteral("sc002"));
    add(3, QStringLiteral("Beyoncé Band"), QStringLiteral("Dance"), QStringLiteral("CB001"));
    add(4, QStringLiteral("Beyoncé Band"), QStringLiteral("Dance (Duet)"), QStringLiteral("CB002"));
    add(5, QStringLiteral("Beyoncé Band"), QStringLiteral("Dance"), QStringLiteral("XX003"), true);
    add(6, QStringLiteral("Beyoncé Band"), QStringLiteral("Dance"), QStringLiteral("!!DROPPED!!"));
    add(7, QStringLiteral(" "), QStringLiteral("Dance"), QStringLiteral("YY001"));
    add(8, QString(), QStringLiteral("Dance"), QString());
    add(9, QStringLiteral("Zee"), QStringLiteral("Song"), QString());
    add(10, QStringLiteral("ZEE"), QStringLiteral("song"), QStringLiteral("123ABC"));
    query.finish();

    std::atomic_bool cancelled{false};
    const auto result = okj::scanLibraryCatalog(databasePath, cancelled);
    require(result.error.isEmpty(), qPrintable(result.error));
    require(result.totalTracks == 9 && result.excludedTracks == 1, "Catalog scope must include permanent rows and count exclusions separately");
    require(result.groups.size() == 2 && result.extraEntries == 3, "Normalization must preserve title qualifiers and ignore entries with no artist or title");
    const auto &group = result.groups.constFirst();
    require(group.artist == QStringLiteral("Beyoncé  Band") && group.title == QStringLiteral("Ｄance"), "The group must keep the first matching track's display names");
    require(group.versions.size() == 3 && group.hasSameCompanyRepeat, "Case and spacing variants should group and repeat the SC prefix");
    require(group.versions.constFirst().path == QStringLiteral("/library/1.zip") && group.versions.constFirst().company == QStringLiteral("SC"),
            "The initial version should be complete");
    require(!result.groups.constLast().hasSameCompanyRepeat, "Unknown prefixes must never be company repeats");
    require(result.companyCounts.size() == 3 && result.companyCounts.value(QStringLiteral("SC")) == 2 &&
                result.companyCounts.value(QStringLiteral("CB")) == 2 && result.companyCounts.value(QStringLiteral("YY")) == 1 &&
                result.unknownCompanyTracks == 3,
            "Company counts must cover all active indexed versions, including singleton and unnamed tracks");
    cancelled.store(true);
    require(okj::scanLibraryCatalog(databasePath, cancelled).cancelled, "A cancelled catalog scan must report cancellation");
}

void checkExactCopies(const QTemporaryDir &directory)
{
    QList<okj::LibraryVersion> versions;
    const auto record = [&](int songId, const QString &name) {
        versions.append(okj::LibraryVersion{.songId = songId, .path = directory.filePath(name)});
    };
    const auto write = [&](const QString &name, const QByteArray &data) {
        QFile file(directory.filePath(name));
        require(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "Cannot create fixture file");
    };
    QByteArray archive(300 * 1024, 'a');
    write(QStringLiteral("first.zip"), archive);
    write(QStringLiteral("copy.zip"), archive);
    archive.back() = 'b';
    write(QStringLiteral("diverges-at-end.zip"), archive);
    record(1, QStringLiteral("first.zip"));
    record(2, QStringLiteral("copy.zip"));
    record(3, QStringLiteral("diverges-at-end.zip"));
    record(4, QStringLiteral("./first.zip"));

    for (const auto *stem : {"first-pair", "full-pair-copy", "cdg-only-copy", "missing-audio"})
        write(QString::fromLatin1(stem) + QStringLiteral(".cdg"), QByteArrayLiteral("graphics"));
    write(QStringLiteral("first-pair.mp3"), QByteArrayLiteral("audio1"));
    write(QStringLiteral("full-pair-copy.MP3"), QByteArrayLiteral("audio1"));
    write(QStringLiteral("cdg-only-copy.mp3"), QByteArrayLiteral("audio2"));
    record(5, QStringLiteral("first-pair.cdg"));
    record(6, QStringLiteral("full-pair-copy.cdg"));
    record(7, QStringLiteral("cdg-only-copy.cdg"));
    record(8, QStringLiteral("missing-audio.cdg"));
    record(9, QStringLiteral("offline.zip"));
#ifdef Q_OS_UNIX
    require(QFile::link(directory.filePath(QStringLiteral("first.zip")), directory.filePath(QStringLiteral("linked.zip"))),
            "Cannot create symbolic link fixture");
    record(10, QStringLiteral("linked.zip"));
#endif

    std::atomic_bool cancelled{false};
    const auto result = okj::verifyLibraryCopies(versions, cancelled);
    require(result.copyGroups == QList<QList<int>>{{1, 2}, {5, 6}}, "Copies must match complete files and both components of loose CDG pairs");
    require(result.unavailableSongIds == QList<int>{8, 9}, "Missing media should be reported separately from copies");
    cancelled.store(true);
    require(okj::verifyLibraryCopies(versions, cancelled).cancelled, "Copy verification must report cancellation");
}

}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir directory;
        require(directory.isValid(), "Cannot create isolated fixture directory");
        checkCatalog(directory.filePath(QStringLiteral("library.sqlite")));
        checkExactCopies(directory);
        std::puts("Library catalog and exact-copy checks passed");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
