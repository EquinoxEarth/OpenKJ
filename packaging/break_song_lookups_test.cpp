// Uses an isolated temporary database; no host library or media is opened.
#include "models/tablemodelbreaksongs.h"
#include "models/tablemodelplaylistsongs.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QDataStream>
#include <QMimeData>
#include <QPersistentModelIndex>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTest>
#include <spdlog/sinks/null_sink.h>
#include <algorithm>
#include <stdexcept>

namespace {
void exec(const QString &sql)
{
    QSqlQuery query;
    if (!query.exec(sql))
        throw std::runtime_error(query.lastError().text().toStdString());
}
QList<int> visibleEntries(const TableModelPlaylistSongs &playlist)
{
    QList<int> ids;
    for (int row = 0; row < playlist.rowCount(); ++row)
        ids.append(playlist.getPlSongIdAtPos(row));
    return ids;
}

QList<QPair<int, qint64>> storedEntries()
{
    QSqlQuery query;
    if (!query.exec("SELECT plsongid, position FROM bmplsongs WHERE playlist=42 ORDER BY position, plsongid"))
        throw std::runtime_error(query.lastError().text().toStdString());
    QList<QPair<int, qint64>> rows;
    while (query.next())
        rows.append({query.value(0).toInt(), query.value(1).toLongLong()});
    return rows;
}

void encodeLibraryDrop(QMimeData &data, const QList<int> &songs)
{
    QByteArray encoded;
    QDataStream stream(&encoded, QIODevice::WriteOnly);
    stream << songs;
    data.setData("application/vnd.bmsongid.list", encoded);
}

const QString externalPath = QStringLiteral("/Disconnected/Music/Björk – 夜.mp3");
}

class BreakSongLookupsTest : public QObject {
    Q_OBJECT
    QTemporaryDir temp;
    QSqlDatabase database;
private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        spdlog::null_logger_mt("logger");
        database = QSqlDatabase::addDatabase("QSQLITE");
        QVERIFY(temp.isValid());
        database.setDatabaseName(temp.filePath("break-music.sqlite"));
        QVERIFY(database.open());
        exec("CREATE TABLE bmsongs (songid INTEGER PRIMARY KEY, artist TEXT, title TEXT, "
             "path TEXT NOT NULL UNIQUE, filename TEXT, duration INT, searchstring TEXT)");
        exec("CREATE TABLE bmplaylists (playlistid INTEGER PRIMARY KEY, title TEXT)");
        exec("INSERT INTO bmplaylists VALUES (42, 'Playlist'), (43, 'Another playlist')");
        exec("CREATE TABLE bmplsongs (plsongid INTEGER PRIMARY KEY AUTOINCREMENT, playlist INT, position INT, "
             "artist INT, title INT, filename INT, duration INT, path INT)");
        exec("CREATE INDEX idx_bmplsongs_playlist_position ON bmplsongs(playlist, position)");
    }

    void init()
    {
        exec("DELETE FROM bmplsongs");
        exec("DELETE FROM bmsongs");
        exec("INSERT INTO bmsongs VALUES "
             "(101,'Zulu','Last','/Disconnected/Music/Björk – 夜.mp3','夜.mp3',180,'zulu last'),"
             "(202,'Alpha','First','/Music/Case.mp3','Case.mp3',120,'alpha first'),"
             "(303,'Middle','Second','/Music/case.mp3','case.mp3',240,'middle second')");
    }

    void lookupsSurviveFilteringAndSorting()
    {
        TableModelBreakSongs library;
        library.loadDatabase();
        auto *original = &library.getSong(101);
        library.search("alpha");
        QCOMPARE(library.rowCount(), 1);
        QCOMPARE(library.getSongId(externalPath), 101);
        QCOMPARE(library.getSong(101).title, QString("Last"));
        QCOMPARE(library.getSongId("/Music/Case.mp3"), 202);
        QCOMPARE(library.getSongId("/Music/case.mp3"), 303);
        QCOMPARE(library.getSongId("/Music/CASE.mp3"), -1);
        QCOMPARE(library.getSongId("/missing.mp3"), -1);
        QVERIFY_EXCEPTION_THROWN(library.getSong(-1), std::out_of_range);
        library.search("");
        for (int column = 0; column < library.columnCount(); ++column) {
            for (const auto order : {Qt::AscendingOrder, Qt::DescendingOrder}) {
                library.sort(column, order);
                QCOMPARE(&library.getSong(101), original);
                QCOMPARE(library.getSong(202).path, QString("/Music/Case.mp3"));
                QCOMPARE(library.getSongId(externalPath), 101);
            }
        }
    }

    void reloadRebuildsIndexes()
    {
        TableModelBreakSongs library;
        library.loadDatabase();
        library.search("alpha");
        exec("DELETE FROM bmsongs WHERE songid=202");
        exec("UPDATE bmsongs SET path='/Moved/song.mp3' WHERE songid=101");
        exec("INSERT INTO bmsongs VALUES (404,'Alpha','New','/New/song.mp3','song.mp3',99,'alpha new')");
        library.loadDatabase();
        QCOMPARE(library.rowCount(), 1);
        QCOMPARE(library.index(0, TableModelBreakSongs::COL_ID).data().toInt(), 404);
        QCOMPARE(library.getSongId(externalPath), -1);
        QCOMPARE(library.getSongId("/Moved/song.mp3"), 101);
        QCOMPARE(library.getSongId("/Music/Case.mp3"), -1);
        QCOMPARE(library.getSongId("/New/song.mp3"), 404);
        QCOMPARE(library.getSong(101).path, QString("/Moved/song.mp3"));
        QVERIFY_EXCEPTION_THROWN(library.getSong(202), std::out_of_range);
        exec("DELETE FROM bmsongs");
        library.loadDatabase();
        QCOMPARE(library.rowCount(), 0);
        QCOMPARE(library.getSongId("/Moved/song.mp3"), -1);
        QVERIFY_EXCEPTION_THROWN(library.getSong(101), std::out_of_range);
        exec("INSERT INTO bmsongs VALUES (202,'Reused','ID','/Reused/song.mp3','song.mp3',88,'reused id')");
        library.loadDatabase();
        QCOMPARE(library.getSongId("/Music/Case.mp3"), -1);
        QCOMPARE(library.getSongId("/Reused/song.mp3"), 202);
        QCOMPARE(library.getSong(202).duration, 88);
    }

    void playlistOrderAndMetadata()
    {
        TableModelBreakSongs library;
        library.loadDatabase();
        library.search("no matches");
        QCOMPARE(library.rowCount(), 0);
        TableModelPlaylistSongs playlist(library);
        playlist.setCurrentPlaylist(42);
        const QList<QString> paths{"/Music/case.mp3", externalPath, "/Music/Case.mp3", externalPath};
        const QList<int> expected{303,101,202,101};
        for (const auto &path : paths) {
            const int id = library.getSongId(path);
            QVERIFY(id >= 0);
            QVERIFY(playlist.addSong(id));
        }
        playlist.setCurrentPlaylist(42);
        QCOMPARE(playlist.rowCount(), paths.size());
        for (int position = 0; position < paths.size(); ++position) {
            const auto entry = playlist.getPlSongByPosition(position);
            QVERIFY(entry.has_value());
            const auto &song = entry->get();
            QCOMPARE(song.breakSongId, expected[position]);
            QCOMPARE(song.path, paths[position]);
            QCOMPARE(song.position, position);
            QCOMPARE(song.artist, library.getSong(expected[position]).artist);
            QCOMPARE(song.title, library.getSong(expected[position]).title);
            QCOMPARE(song.duration, library.getSong(expected[position]).duration);
        }
    }

    void batchEditsKeepOrderAndPlaybackByEntryId()
    {
        // An older playlist can contain gaps, duplicate positions and unavailable entries.
        exec("INSERT INTO bmplsongs (plsongid, playlist, position, artist) VALUES "
             "(1,42,0,101),(2,42,8,202),(3,42,8,101),(4,42,20,303),(5,43,0,303),(7,42,30,999)");
        TableModelBreakSongs library;
        library.loadDatabase();
        TableModelPlaylistSongs playlist(library);
        playlist.setCurrentPlaylist(42);
        playlist.setCurrentPosition(2);
        QCOMPARE(playlist.getCurrentSong()->get().id, 3);
        QPersistentModelIndex current = playlist.index(2, TableModelPlaylistSongs::COL_TITLE);

        QMimeData copy;
        encodeLibraryDrop(copy, {202, 101, 202});
        QVERIFY(playlist.dropMimeData(&copy, Qt::CopyAction, 2, 0, {}));
        QCOMPARE(visibleEntries(playlist).size(), 7);
        const auto inserted = visibleEntries(playlist).mid(2, 3);
        QCOMPARE(playlist.getPlSongByPosition(2)->get().breakSongId, 202);
        QCOMPARE(playlist.getPlSongByPosition(3)->get().breakSongId, 101);
        QCOMPARE(playlist.getPlSongByPosition(4)->get().breakSongId, 202);
        QCOMPARE(current.row(), 5);
        QCOMPARE(playlist.getNextPlSong()->get().id, 4);

        const std::unique_ptr<QMimeData> move(playlist.mimeData({playlist.index(5, TableModelPlaylistSongs::COL_ARTIST),
                                                               playlist.index(1, TableModelPlaylistSongs::COL_TITLE),
                                                               playlist.index(5, TableModelPlaylistSongs::COL_TITLE)}));
        QVERIFY(playlist.dropMimeData(move.get(), Qt::MoveAction, 0, 0, {}));
        QCOMPARE(visibleEntries(playlist), QList<int>({2, 3, 1, inserted[0], inserted[1], inserted[2], 4}));
        QCOMPARE(current.row(), 1);
        QCOMPARE(current.data(Qt::UserRole).toInt(), 3);
        QCOMPARE(playlist.getNextPlSong()->get().id, 1);

        QVERIFY(playlist.removeSongs({0, 2, 4}));
        QCOMPARE(visibleEntries(playlist), QList<int>({3, inserted[0], inserted[2], 4}));
        QCOMPARE(playlist.getNextPlSong()->get().id, inserted[0]);
        playlist.randomizePlaylist();
        QCOMPARE(playlist.getCurrentSong()->get().id, 3);
        const auto shuffled = visibleEntries(playlist);
        auto shuffledIds = shuffled;
        std::sort(shuffledIds.begin(), shuffledIds.end());
        QCOMPARE(shuffledIds, QList<int>({3, 4, inserted[0], inserted[2]}));
        playlist.setCurrentPlaylist(43);
        QVERIFY(!playlist.getCurrentSong());
        QCOMPARE(playlist.getNextPlSong()->get().id, 5);
        playlist.setCurrentPlaylist(42);
        QCOMPARE(visibleEntries(playlist), shuffled);
        QCOMPARE(playlist.getCurrentSong()->get().id, 3);
        QVERIFY(storedEntries().contains({7, 33}));
    }

    void failuresRollBackPartialEdits()
    {
        exec("INSERT INTO bmplsongs (plsongid, playlist, position, artist) VALUES (1,42,0,101),(2,42,1,202),(3,42,2,303)");
        TableModelBreakSongs library;
        library.loadDatabase();
        TableModelPlaylistSongs playlist(library);
        playlist.setCurrentPlaylist(42);
        playlist.setCurrentPosition(1);
        QSignalSpy edited(&playlist, &TableModelPlaylistSongs::playlistEdited);
        QSignalSpy failed(&playlist, &TableModelPlaylistSongs::playlistSaveFailed);
        const auto original = storedEntries();

        exec("CREATE TRIGGER fail_insert BEFORE INSERT ON bmplsongs WHEN NEW.artist=202 "
             "BEGIN SELECT RAISE(ABORT, 'injected insert failure'); END");
        QMimeData drop;
        encodeLibraryDrop(drop, {101, 202, 303});
        QVERIFY(!playlist.dropMimeData(&drop, Qt::CopyAction, 1, 0, {}));
        QCOMPARE(storedEntries(), original);
        QCOMPARE(visibleEntries(playlist), QList<int>({1, 2, 3}));
        exec("DROP TRIGGER fail_insert");

        exec("CREATE TRIGGER fail_reorder BEFORE UPDATE ON bmplsongs WHEN OLD.plsongid=1 "
             "BEGIN SELECT RAISE(ABORT, 'injected reorder failure'); END");
        QVERIFY(!playlist.moveSongs({0}, 3));
        QCOMPARE(storedEntries(), original);
        QCOMPARE(visibleEntries(playlist), QList<int>({1, 2, 3}));
        exec("DROP TRIGGER fail_reorder");

        exec("CREATE TRIGGER fail_delete BEFORE DELETE ON bmplsongs "
             "WHEN (SELECT count(*) FROM bmplsongs WHERE playlist=42) < 3 "
             "BEGIN SELECT RAISE(ABORT, 'injected delete failure'); END");
        QVERIFY(!playlist.removeSongs({0, 2}));
        QCOMPARE(storedEntries(), original);
        QCOMPARE(visibleEntries(playlist), QList<int>({1, 2, 3}));
        exec("DROP TRIGGER fail_delete");

        QCOMPARE(playlist.getCurrentSong()->get().id, 2);
        QCOMPARE(edited.size(), 0);
        QCOMPARE(failed.size(), 3);
        QVERIFY(failed.at(0).at(0).toString().contains("injected insert failure"));
        QVERIFY(failed.at(1).at(0).toString().contains("injected reorder failure"));
        QVERIFY(failed.at(2).at(0).toString().contains("injected delete failure"));
        QVERIFY(playlist.dropMimeData(&drop, Qt::CopyAction, 1, 0, {}));
        QCOMPARE(playlist.rowCount(), 6);
        QCOMPARE(edited.size(), 1);
    }

    void largePlaylistDrop()
    {
        constexpr int originalSize = 50000;
        constexpr int dropSize = 1000;
        exec(QString("WITH RECURSIVE n(pos) AS (VALUES(0) UNION ALL SELECT pos+1 FROM n WHERE pos<%1) "
                     "INSERT INTO bmplsongs (playlist, position, artist) SELECT 42, pos, 101 FROM n").arg(originalSize - 1));
        TableModelBreakSongs library;
        library.loadDatabase();
        TableModelPlaylistSongs playlist(library);
        playlist.setCurrentPlaylist(42);
        const int before = originalSize / 2;
        const int anchor = playlist.getPlSongIdAtPos(before);

        // A foreground append must never rewrite existing entries.
        exec("CREATE TRIGGER forbid_update BEFORE UPDATE ON bmplsongs BEGIN SELECT RAISE(ABORT, 'unexpected update'); END");
        exec("CREATE TRIGGER forbid_delete BEFORE DELETE ON bmplsongs BEGIN SELECT RAISE(ABORT, 'unexpected delete'); END");
        QVERIFY(playlist.addSong(303));
        exec("DROP TRIGGER forbid_update");

        // A dropped batch can shift positions but must not delete any rows or update the prefix.
        exec(QString("CREATE TRIGGER protect_prefix BEFORE UPDATE ON bmplsongs WHEN OLD.position<%1 "
                     "BEGIN SELECT RAISE(ABORT, 'unexpected prefix update'); END").arg(before));
        QMimeData drop;
        encodeLibraryDrop(drop, QList<int>(dropSize, 202));
        QElapsedTimer timer;
        timer.start();
        QVERIFY(playlist.dropMimeData(&drop, Qt::CopyAction, before, 0, {}));
        qInfo() << "Dropped" << dropSize << "tracks midway into a" << originalSize
                << "track playlist in" << timer.nsecsElapsed() / 1e6 << "ms";
        QCOMPARE(playlist.rowCount(), originalSize + 1 + dropSize);
        QCOMPARE(playlist.getPlSongByPosition(before)->get().breakSongId, 202);
        QCOMPARE(playlist.getPlSongIdAtPos(before + dropSize), anchor);
        exec("DROP TRIGGER protect_prefix");
        exec("DROP TRIGGER forbid_delete");
    }

    void largeLibraryLookupComparison()
    {
        exec("DELETE FROM bmsongs");
        exec("WITH RECURSIVE n(id) AS (VALUES(1) UNION ALL SELECT id+1 FROM n WHERE id<100000) "
             "INSERT INTO bmsongs SELECT id, printf('Artist %06d',id), printf('Title %06d',id), "
             "printf('/Music/%d.mp3',id), printf('%d.mp3',id), id*2, 'artist title' FROM n");
        TableModelBreakSongs library;
        library.loadDatabase();
        std::vector<BreakSong> reference;
        reference.reserve(100000);
        for (int id = 1; id <= 100000; ++id)
            reference.push_back(library.getSong(id));
        QList<QPair<QString, int>> requests;
        qint64 expected = 0;
        for (int request = 0; request < 2000; ++request) {
            const int id = (request * 7919) % 100000 + 1;
            const bool missing = request % 3 == 0;
            requests.append({missing ? QString("/Missing/%1.mp3").arg(id)
                                     : QString("/Music/%1.mp3").arg(id), missing ? -1 : id});
            expected += missing ? -1 : id * 3;
        }
        QElapsedTimer timer;
        timer.start();
        qint64 indexed = 0;
        for (const auto &request : requests) {
            const int id = library.getSongId(request.first);
            indexed += id;
            if (id >= 0)
                indexed += library.getSong(id).duration;
        }
        const auto indexedNs = timer.nsecsElapsed();
        timer.restart();
        qint64 scanned = 0;
        // Same two linear searches as the previous path/ID lookup implementation.
        for (const auto &request : requests) {
            const auto path = std::find_if(reference.begin(), reference.end(), [&](const auto &song) {
                return song.path == request.first;
            });
            const int id = path == reference.end() ? -1 : path->id;
            scanned += id;
            if (id >= 0) {
                const auto song = std::find_if(reference.begin(), reference.end(), [&](const auto &item) {
                    return item.id == id;
                });
                scanned += song->duration;
            }
        }
        QCOMPARE(indexed, expected);
        QCOMPARE(scanned, expected);
        qInfo("100,000 songs, 2,000 requests: indexed %.3f ms; linear scans %.3f ms",
              indexedNs / 1000000.0, timer.nsecsElapsed() / 1000000.0);
    }

    void cleanupTestCase()
    {
        database.close();
        database = {};
        QSqlDatabase::removeDatabase(QSqlDatabase::defaultConnection);
    }
};

QTEST_MAIN(BreakSongLookupsTest)
#include "break_song_lookups_test.moc"
