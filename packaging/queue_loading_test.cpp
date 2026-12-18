// Delayed real SQLite replies, isolated from the host's library and settings.
#include "databaseworker.h"
#include "models/tablemodelqueuesongs.h"
#include "models/tablemodelrotation.h"

#include <QApplication>
#include <QItemSelectionModel>
#include <QMimeData>
#include <QPersistentModelIndex>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <spdlog/sinks/null_sink.h>
#include <memory>
#include <stdexcept>

class QueueLoadingTest : public QObject
{
    Q_OBJECT
    struct Reply {
        int singerId;
        quint64 requestId;
        QList<okj::QueueSong> songs;
    };
    QTemporaryDir temporary;
    QSqlDatabase database;
    std::unique_ptr<TableModelKaraokeSongs> library;
    std::unique_ptr<TableModelQueueSongs> queue;
    std::unique_ptr<DatabaseWorker> worker;
    QList<Reply> replies;

    void exec(const QString &sql)
    {
        QSqlQuery query(database);
        if (!query.exec(sql))
            throw std::runtime_error(query.lastError().text().toStdString());
    }

    QVariant value(const QString &sql)
    {
        QSqlQuery query(database);
        if (!query.exec(sql) || !query.next())
            throw std::runtime_error(query.lastError().text().toStdString());
        return query.value(0);
    }

    void deliver(int index)
    {
        const auto reply = replies.at(index);
        QMetaObject::invokeMethod(queue.get(), [this, reply] {
            queue->onQueueLoaded(reply.singerId, reply.requestId, reply.songs);
        }, Qt::QueuedConnection);
        QCoreApplication::sendPostedEvents(queue.get(), QEvent::MetaCall);
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        spdlog::null_logger_mt("logger");
        QVERIFY(temporary.isValid());
    }

    void init()
    {
        replies.clear();
        database = QSqlDatabase::addDatabase("QSQLITE");
        const auto path = temporary.filePath("queues.sqlite");
        QFile::remove(path);
        database.setDatabaseName(path);
        QVERIFY(database.open());
        exec("CREATE TABLE rotationsingers (singerid INTEGER PRIMARY KEY, name TEXT, "
             "position INT, regular INT, regularid INT, addts TEXT)");
        exec("ALTER TABLE rotationsingers ADD COLUMN paused INTEGER NOT NULL DEFAULT 0");
        exec("CREATE TABLE dbsongs (songid INTEGER PRIMARY KEY, artist TEXT, title TEXT, discid TEXT, "
             "duration INT, path TEXT, filename TEXT, searchstring TEXT, plays INT, lastplay TEXT, "
             "healthExcluded INTEGER NOT NULL DEFAULT 0)");
        exec("CREATE TABLE queuesongs (qsongid INTEGER PRIMARY KEY, singer INT, song INT, "
             "artist INT, title INT, discid INT, path INT, keychg INT, played INT, position INT)");
        exec("CREATE TABLE historySingers (id INTEGER PRIMARY KEY, name TEXT UNIQUE)");
        exec("CREATE TABLE historySongs (historySinger INT, filepath TEXT, artist TEXT, title TEXT, "
             "songid TEXT, keychange INT, plays INT, lastplay TEXT)");
        exec("CREATE TABLE regularVenueSingers (venueId INT, singerId INT)");
        exec("INSERT INTO rotationsingers (singerid, name, position, regular, regularid, addts) VALUES (1, 'A', 0, 0, -1, ''), "
             "(2, 'B', 1, 0, -1, ''), (3, 'Empty', 2, 0, -1, '')");
        exec("INSERT INTO dbsongs (songid, artist, title, discid, duration, path, filename, searchstring, plays, lastplay) "
             "VALUES (1, 'Artist A', 'Song A', 'A', 1000, '/a', 'a', 'a', 0, ''), "
             "(2, 'Artist B', 'Song B', 'B', 2000, '/b', 'b', 'b', 0, ''), "
             "(3, 'Artist C', 'Song C', 'C', 3000, '/c', 'c', 'c', 0, '')");
        exec("INSERT INTO queuesongs VALUES (11, 1, 1, 1, 1, 1, 1, 0, 0, 0), "
             "(21, 2, 2, 2, 2, 2, 2, 0, 0, 0), (22, 2, 3, 3, 3, 3, 3, 0, 0, 1)");
        library = std::make_unique<TableModelKaraokeSongs>();
        queue = std::make_unique<TableModelQueueSongs>(*library);
        worker = std::make_unique<DatabaseWorker>(path);
        worker->init();
        connect(queue.get(), &TableModelQueueSongs::requestLoadQueue, worker.get(), &DatabaseWorker::loadQueue);
        connect(worker.get(), &DatabaseWorker::queueLoaded, this,
                [this](int singerId, quint64 requestId, const QList<okj::QueueSong> &songs) {
            replies.append({singerId, requestId, songs});
        });
        connect(queue.get(), &TableModelQueueSongs::requestCommitQueue, worker.get(), &DatabaseWorker::commitQueue);
        connect(queue.get(), &TableModelQueueSongs::requestSetQueueSongKey, worker.get(), &DatabaseWorker::setQueueSongKey);
        connect(queue.get(), &TableModelQueueSongs::requestSetQueueSongPlayed, worker.get(), &DatabaseWorker::setQueueSongPlayed);
        connect(queue.get(), &TableModelQueueSongs::requestRemoveAllQueueSongs, worker.get(), &DatabaseWorker::removeAllQueueSongs);
        connect(queue.get(), &TableModelQueueSongs::requestAddSongToQueue, worker.get(), &DatabaseWorker::addSongToQueue);
    }

    void cleanup()
    {
        queue.reset();
        library.reset();
        worker.reset();
        QSqlDatabase::removeDatabase("openkj_background");
        database.close();
        database = QSqlDatabase();
        QSqlDatabase::removeDatabase(QSqlDatabase::defaultConnection);
    }

    void switchingClearsSelectionAndRejectsDelayedReplies()
    {
        queue->loadSinger(1);
        QCOMPARE(replies.size(), 1);
        QCOMPARE(replies[0].singerId, 1);
        deliver(0);
        QVERIFY(queue->isQueueReady());
        QPersistentModelIndex oldIndex(queue->index(0, 0));
        QItemSelectionModel selection(queue.get());
        selection.select(oldIndex, QItemSelectionModel::Select);

        queue->loadSinger(1); // Hold an older A request while switching to B.
        queue->loadSinger(2);
        QVERIFY(!oldIndex.isValid());
        QVERIFY(!selection.hasSelection());
        QCOMPARE(queue->rowCount(), 0);
        QVERIFY(!queue->isQueueReady());
        QVERIFY(replies[1].requestId != replies[2].requestId);
        QSignalSpy changed(queue.get(), &TableModelQueueSongs::queueModified);
        deliver(1);
        QCOMPARE(queue->rowCount(), 0);
        QCOMPARE(changed.size(), 0);
        deliver(2);
        QCOMPARE(queue->rowCount(), 2);
        QCOMPARE(queue->index(0, TableModelQueueSongs::COL_ID).data().toInt(), 21);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(changed[0][0].toInt(), 2);
        deliver(1); // A arriving after B must also be harmless.
        QCOMPARE(queue->rowCount(), 2);
        QCOMPARE(changed.size(), 1);

        queue->setKey(11, 5); // Stale context-menu/dialog IDs are not members of B.
        queue->setPlayed(11);
        queue->remove(11);
        queue->moveSongId(11, 0);
        QCOMPARE(queue->rowCount(), 2);
        queue->setKey(21, -2);
        queue->setPlayed(21);
        queue->move(0, 1);
        QCOMPARE(value("SELECT keychg FROM queuesongs WHERE qsongid = 21").toInt(), -2);
        QCOMPARE(value("SELECT played FROM queuesongs WHERE qsongid = 21").toInt(), 1);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 21").toInt(), 1);
        queue->remove(22);
        queue->commitChanges();
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 2").toInt(), 1);
        queue->removeAll();
        deliver(2); // Duplicate delivery must not undo edits made after loading.
        QCOMPARE(queue->rowCount(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 2").toInt(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 1").toInt(), 1);
        QCOMPARE(value("SELECT keychg + played + position FROM queuesongs WHERE qsongid = 11").toInt(), 0);
    }

    void requestIdentityHandlesABAEmptyAndDeselection()
    {
        queue->loadSinger(1);
        queue->loadSinger(2);
        queue->loadSinger(1);
        deliver(0); // Same singer, obsolete request.
        QVERIFY(!queue->isQueueReady());
        deliver(1);
        QVERIFY(!queue->isQueueReady());
        deliver(2);
        QVERIFY(queue->isQueueReady());
        QCOMPARE(queue->rowCount(), 1);
        queue->loadSinger(3);
        QCOMPARE(replies[3].singerId, 3);
        QVERIFY(replies[3].songs.empty());
        deliver(3);
        QVERIFY(queue->isQueueReady()); // An empty queue is a successfully loaded queue.
        QCOMPARE(queue->rowCount(), 0);
        deliver(2);
        QCOMPARE(queue->rowCount(), 0);
        QVERIFY(library->refreshSong(1));
        queue->songAddSlot(1, 3, -3);
        QCOMPARE(queue->rowCount(), 1);
        QCOMPARE(value("SELECT keychg FROM queuesongs WHERE singer = 3").toInt(), -3);
        queue->loadSinger(2);
        queue->loadSinger(-1);
        deliver(4);
        QCOMPARE(queue->getSingerId(), -1);
        QVERIFY(!queue->isQueueReady());
        QCOMPARE(queue->rowCount(), 0);
    }

    void pendingQueueCannotBeEditedOrDragged()
    {
        queue->loadSinger(1);
        deliver(0);
        queue->loadSinger(2);
        QSignalSpy commits(queue.get(), &TableModelQueueSongs::requestCommitQueue);
        QSignalSpy keys(queue.get(), &TableModelQueueSongs::requestSetQueueSongKey);
        QSignalSpy played(queue.get(), &TableModelQueueSongs::requestSetQueueSongPlayed);
        QSignalSpy clears(queue.get(), &TableModelQueueSongs::requestRemoveAllQueueSongs);
        QCOMPARE(queue->add(1), -1);
        queue->insert(1, 0);
        queue->move(0, 1);
        queue->moveSongId(11, 0);
        queue->remove(11);
        queue->setKey(11, 4);
        queue->setPlayed(11);
        queue->removeAll();
        queue->commitChanges();
        queue->sort(TableModelQueueSongs::COL_TITLE, Qt::AscendingOrder);
        QMimeData drop;
        drop.setData("integer/songid", "1");
        QVERIFY(!queue->canDropMimeData(&drop, Qt::CopyAction, 0, 0, {}));
        QVERIFY(!queue->dropMimeData(&drop, Qt::CopyAction, 0, 0, {}));
        QCOMPARE(queue->flags({}), Qt::NoItemFlags);
        QCOMPARE(commits.size() + keys.size() + played.size() + clears.size(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs").toInt(), 3);
        deliver(1);
        QVERIFY(queue->isQueueReady());
        QVERIFY(queue->flags(queue->index(0, 0)).testFlag(Qt::ItemIsDragEnabled));
        // A drag started in A must not reorder B, even after B has loaded.
        QMimeData staleDrag;
        staleDrag.setData("text/queueitems", "[11]");
        QVERIFY(!queue->dropMimeData(&staleDrag, Qt::MoveAction, 0, 0, {}));
        QCOMPARE(commits.size(), 0);
    }

    void explicitAddAndPlaybackRemainSafeWhileLoading()
    {
        queue->loadSinger(2);
        queue->songAddSlot(1, 2, 3);
        QCOMPARE(replies.size(), 2); // Reload is issued after the targeted append.
        deliver(0);
        QVERIFY(!queue->isQueueReady());
        deliver(1);
        QCOMPARE(queue->rowCount(), 3);
        QCOMPARE(queue->index(2, TableModelQueueSongs::COL_KEY).data().toString(), "+3");
        queue->setPlayedForSinger(1, 11); // Playback does not depend on selection.
        QCOMPARE(value("SELECT played FROM queuesongs WHERE qsongid = 11").toInt(), 1);
        QVERIFY(!queue->getPlayed(21));
        worker->setQueueSongKey(2, 11, 5); // Worker also enforces singer membership.
        worker->setQueueSongPlayed(2, 11, false);
        QCOMPARE(value("SELECT keychg FROM queuesongs WHERE qsongid = 11").toInt(), 0);
        QCOMPARE(value("SELECT played FROM queuesongs WHERE qsongid = 11").toInt(), 1);

        queue->loadSinger(2);
        queue->setPlayedForSinger(2, 21);
        deliver(2); // Snapshot taken before marking played is obsolete.
        QVERIFY(!queue->isQueueReady());
        deliver(3);
        QVERIFY(queue->getPlayed(21));
        QVERIFY(library->refreshSong(1));
        const auto added = queue->add(1);
        QVERIFY(added > 0);
        queue->setKey(added, -1);
        QCOMPARE(value(QString("SELECT singer FROM queuesongs WHERE qsongid = %1").arg(added)).toInt(), 2);
        QCOMPARE(value(QString("SELECT keychg FROM queuesongs WHERE qsongid = %1").arg(added)).toInt(), -1);
    }
    void directAddRejectsStaleSelection_data()
    {
        QTest::addColumn<bool>("cacheSong");
        QTest::addColumn<QString>("change");
        const QString deleteSong = "DELETE FROM dbSongs WHERE songid = 1";
        QTest::newRow("deleted-song-cached") << true << deleteSong;
        QTest::newRow("deleted-song-uncached") << false << deleteSong;
        QTest::newRow("deleted-singer") << true << QString("DELETE FROM rotationSingers WHERE singerid = 2");
        QTest::newRow("moved-song") << true << QString("UPDATE dbSongs SET path = '/new' WHERE songid = 1");
    }

    void directAddRejectsStaleSelection()
    {
        QFETCH(bool, cacheSong);
        QFETCH(QString, change);
        queue->loadSinger(2);
        deliver(0);
        if (cacheSong)
            QVERIFY(library->refreshSong(1));
        exec(change);

        QSignalSpy errors(queue.get(), &TableModelQueueSongs::databaseWriteError);
        QSignalSpy changes(queue.get(), &TableModelQueueSongs::queueModified);
        QSignalSpy commits(queue.get(), &TableModelQueueSongs::requestCommitQueue);
        QSignalSpy keys(queue.get(), &TableModelQueueSongs::requestSetQueueSongKey);
        queue->songAddSlot(1, 2, -3);
        QCOMPARE(errors.size(), 1);
        QMimeData drop;
        drop.setData("integer/songid", "1");
        QVERIFY(!queue->dropMimeData(&drop, Qt::CopyAction, 0, 0, {}));
        QCOMPARE(errors.size(), 2);
        QCOMPARE(changes.size(), 0);
        QCOMPARE(commits.size(), 0);
        QCOMPARE(keys.size(), 0);
        QCOMPARE(queue->rowCount(), 2);
        QCOMPARE(value("SELECT COUNT(*) FROM queueSongs WHERE singer = 2 AND song = 1").toInt(), 0);
    }

    void appendUsesSavedPositionBeforeCleanupReload()
    {
        queue->loadSinger(2);
        deliver(0);
        QCOMPARE(queue->rowCount(), 2);
        QVERIFY(library->refreshSong(1));

        // Simulate cleanup committing on its connection before the GUI receives its refresh signal.
        QVERIFY(database.transaction());
        exec("DELETE FROM dbsongs WHERE songid = 2");
        exec("DELETE FROM queuesongs WHERE qsongid = 21");
        exec("UPDATE queuesongs SET position = 0 WHERE qsongid = 22");
        QVERIFY(database.commit());

        queue->songAddSlot(1, 2, -4);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE singer = 2 AND song = 1").toInt(), 1);
        QCOMPARE(value("SELECT keychg FROM queuesongs WHERE singer = 2 AND song = 1").toInt(), -4);

        queue->loadSinger(2);
        deliver(1);
        const int appendedId = value("SELECT qsongid FROM queuesongs WHERE singer = 2 AND song = 1").toInt();
        QCOMPARE(queue->getPosition(22), 0);
        QCOMPARE(queue->getPosition(appendedId), 1);
        QCOMPARE(queue->getKey(appendedId), -4);
    }

    void rotationPicksOneEarliestUnplayedSongAndKeepsCounts()
    {
        exec("CREATE INDEX idx_queue_singer_played_position ON queueSongs(singer, played, position)");
        exec("INSERT INTO queueSongs (qsongid, singer, song, played, position) VALUES "
             "(20, 2, 1, 0, 0), (23, 2, 3, 1, -1), (24, 2, 3, 0, NULL)");
        TableModelRotation rotation;
        connect(worker.get(), &DatabaseWorker::rotationLoaded, &rotation, &TableModelRotation::onRotationLoaded);
        worker->loadRotation();
        QCOMPARE(rotation.getSingerAtPosition(0).id, 1);
        const auto &singer = rotation.getSingerAtPosition(1);
        QCOMPARE(singer.id, 2);
        QCOMPARE(singer.cachedNextSongQueueId, 20);
        QCOMPARE(singer.nextSongPath(), QString("/a"));
        QCOMPARE(singer.numSongsSung(), 1);
        QCOMPARE(singer.numSongsUnsung(), 4);
        QCOMPARE(rotation.getSingerAtPosition(2).id, 3);
        QVERIFY(rotation.getSingerAtPosition(2).nextSongPath().isEmpty());
        queue->loadSinger(2);
        QList<int> tiedIds;
        for (const auto &song : replies.last().songs) {
            if (song.id == 20 || song.id == 21)
                tiedIds.append(song.id);
        }
        QCOMPARE(tiedIds, QList<int>({20, 21}));
    }

    void deleteOnlyPausedSingerAndTheirQueue()
    {
        TableModelRotation rotation;
        connect(worker.get(), &DatabaseWorker::rotationLoaded, &rotation, &TableModelRotation::onRotationLoaded);
        QSignalSpy errors(worker.get(), &DatabaseWorker::errorOccurred);
        worker->setSingerPaused(3, true, -1);
        worker->setSingerPaused(2, true, -1);
        worker->deletePausedSinger(2);
        QCOMPARE(errors.size(), 0);
        QCOMPARE(rotation.pausedSingers().size(), 1);
        QCOMPARE(rotation.pausedSingers().first().id, 3);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 2").toInt(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM rotationsingers WHERE singerid = 2").toInt(), 0);

        // A stale trash action must leave an active singer and their queue intact.
        worker->deletePausedSinger(1);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 1").toInt(), 1);
        QCOMPARE(value("SELECT position FROM rotationsingers WHERE singerid = 1").toInt(), 0);
    }

    void pausedSingerKeepsQueueAndResumesBehindOnDeck()
    {
        Settings settings;
        const bool altOrder = settings.rotationAltSortOrder();
        const int current = settings.currentRotationPosition();
        const auto restore = qScopeGuard([&] {
            settings.setRotationAltSortOrder(altOrder);
            settings.setCurrentRotationPosition(current);
        });
        settings.setRotationAltSortOrder(false);
        exec("UPDATE queuesongs SET keychg = -3, played = 1 WHERE qsongid = 21");
        TableModelRotation rotation;
        connect(worker.get(), &DatabaseWorker::rotationLoaded, &rotation, &TableModelRotation::onRotationLoaded);
        connect(&rotation, &TableModelRotation::requestCommitRotation, worker.get(), &DatabaseWorker::commitRotation);
        QSignalSpy errors(worker.get(), &DatabaseWorker::errorOccurred);
        worker->loadRotation();
        worker->setSingerPaused(2, true, -1);
        QCOMPARE(rotation.pausedSingers().size(), 1);
        QVERIFY(rotation.pausedSingerExists("b"));
        QVERIFY(!rotation.getSinger(2).isValid());
        QCOMPARE(rotation.nextSinger().id, 1);

        // An active-only write must preserve the omitted paused singer and their songs.
        rotation.singerMove(1, 0);
        QCOMPARE(errors.size(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 2").toInt(), 2);
        rotation.singerMove(0, 1);
        QCOMPARE(rotation.resumeAfterSingerId(), 1);
        worker->setSingerPaused(2, false, rotation.resumeAfterSingerId());
        QVERIFY(rotation.pausedSingers().isEmpty());
        QCOMPARE(rotation.upcomingSingerNames(3, false), QStringList({"A", "B"}));
        QCOMPARE(value("SELECT keychg FROM queuesongs WHERE qsongid = 21").toInt(), -3);
        QCOMPARE(value("SELECT played FROM queuesongs WHERE qsongid = 21").toInt(), 1);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 22").toInt(), 1);

        // A paused current cursor should retain its next singer in circular mode.
        rotation.setCurrentSinger(1);
        QCOMPARE(rotation.nextSinger().id, 2);
        worker->setSingerPaused(1, true, -1);
        QCOMPARE(rotation.nextSinger().id, 2);
        worker->setSingerPaused(2, true, -1);
        worker->setSingerPaused(3, true, -1);
        QVERIFY(!rotation.nextSinger().isValid());
        QCOMPARE(rotation.resumeAfterSingerId(), -1);
        worker->setSingerPaused(2, false, -1);
        QCOMPARE(rotation.nextSinger().id, 2);

        worker->clearRotation();
        QVERIFY(rotation.pausedSingers().isEmpty());
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs").toInt(), 0);
        QCOMPARE(errors.size(), 0);
    }

    void resumeFollowsOnDeckSingerWithoutAPlayableSong()
    {
        Settings settings;
        const bool altOrder = settings.rotationAltSortOrder();
        const int current = settings.currentRotationPosition();
        const auto restore = qScopeGuard([&] {
            settings.setRotationAltSortOrder(altOrder);
            settings.setCurrentRotationPosition(current);
        });
        exec("UPDATE rotationSingers SET name = 'Mike' WHERE singerid = 1");
        exec("UPDATE rotationSingers SET name = 'Alex' WHERE singerid = 2");
        exec("UPDATE rotationSingers SET name = 'Larry' WHERE singerid = 3");
        exec("UPDATE queueSongs SET played = 1 WHERE singer = 2");
        exec("INSERT INTO queueSongs (qsongid, singer, song, keychg, played, position) VALUES (31, 3, 3, 0, 0, 0)");
        TableModelRotation rotation;
        connect(worker.get(), &DatabaseWorker::rotationLoaded, &rotation, &TableModelRotation::onRotationLoaded);
        worker->loadRotation();
        rotation.setCurrentSinger(1);

        for (bool alternateOrder : {false, true}) {
            settings.setRotationAltSortOrder(alternateOrder);
            worker->setSingerPaused(3, true, -1);
            QCOMPARE(rotation.nextSinger().id, 1);
            QCOMPARE(rotation.resumeAfterSingerId(), 2);
            worker->setSingerPaused(3, false, rotation.resumeAfterSingerId());
            QCOMPARE(rotation.upcomingSingerNames(3, true), QStringList({"Alex", "Larry", "Mike"}));

            worker->setSingerPaused(3, true, -1);
            QCOMPARE(rotation.resumeAfterSingerId(true), 1);
            worker->setSingerPaused(3, false, rotation.resumeAfterSingerId(true));
            QCOMPARE(rotation.upcomingSingerNames(3, true), QStringList({"Larry", "Alex", "Mike"}));
        }
    }

    void staleRotationCannotEraseDelayedSingerAddition()
    {
        TableModelRotation rotation;
        QList<QList<okj::RotationSinger>> rotations;
        connect(worker.get(), &DatabaseWorker::rotationLoaded, this,
                [&](const QList<okj::RotationSinger> &singers) { rotations.append(singers); });
        connect(&rotation, &TableModelRotation::requestCommitRotation, worker.get(), &DatabaseWorker::commitRotation);
        QSignalSpy errors(worker.get(), &DatabaseWorker::errorOccurred);
        worker->loadRotation();
        rotation.onRotationLoaded(rotations.last());
        worker->addSinger("Delayed", TableModelRotation::ADD_BOTTOM, false);
        // The GUI still shows A/B/Empty, because the add reply has not arrived.
        rotation.singerMove(1, 0);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(value("SELECT COUNT(*) FROM rotationsingers").toInt(), 4);
        QCOMPARE(value("SELECT position FROM rotationsingers WHERE singerid = 1").toInt(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM rotationsingers WHERE name = 'Delayed'").toInt(), 1);
        rotation.onRotationLoaded(rotations.last());
        rotation.singerMove(1, 0);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(value("SELECT position FROM rotationsingers WHERE singerid = 2").toInt(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM rotationsingers").toInt(), 4);
        disconnect(worker.get(), nullptr, this, nullptr);
    }

    void rotationFailureRollsBackAndPreservesMetadata()
    {
        TableModelRotation rotation;
        connect(worker.get(), &DatabaseWorker::rotationLoaded, &rotation, &TableModelRotation::onRotationLoaded);
        connect(&rotation, &TableModelRotation::requestCommitRotation, worker.get(), &DatabaseWorker::commitRotation);
        QSignalSpy errors(worker.get(), &DatabaseWorker::errorOccurred);
        QSignalSpy loaded(worker.get(), &DatabaseWorker::rotationLoaded);
        exec("UPDATE rotationsingers SET regularid = 42 WHERE singerid = 1");
        worker->loadRotation();
        exec("CREATE TRIGGER fail_second_position BEFORE UPDATE OF position ON rotationsingers "
             "WHEN OLD.singerid = 1 BEGIN SELECT RAISE(ABORT, 'injected rotation write failure'); END");
        loaded.clear();
        rotation.singerMove(1, 0); // First UPDATE succeeds; second must roll everything back.
        QCOMPARE(errors.size(), 1);
        QCOMPARE(loaded.size(), 0);
        QCOMPARE(value("SELECT position FROM rotationsingers WHERE singerid = 2").toInt(), 1);
        QCOMPARE(value("SELECT position FROM rotationsingers WHERE singerid = 1").toInt(), 0);
        exec("DROP TRIGGER fail_second_position");
        worker->loadRotation();
        rotation.singerMove(1, 0);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(value("SELECT regularid FROM rotationsingers WHERE singerid = 1").toInt(), 42);
        // Deleting a singer and its queue is atomic too.
        exec("CREATE TRIGGER fail_singer_delete BEFORE DELETE ON rotationsingers "
             "BEGIN SELECT RAISE(ABORT, 'injected delete failure'); END");
        loaded.clear();
        rotation.singerDelete(2);
        QCOMPARE(errors.size(), 2);
        QCOMPARE(loaded.size(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 2").toInt(), 2);
        QCOMPARE(value("SELECT COUNT(*) FROM rotationsingers").toInt(), 3);
        exec("DROP TRIGGER fail_singer_delete");
        worker->loadRotation();
        rotation.singerDelete(2);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 2").toInt(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 1").toInt(), 1);
    }

    void staleQueueCannotEraseWorkerAppendOrPlayedChange()
    {
        QSignalSpy errors(worker.get(), &DatabaseWorker::errorOccurred);
        QSignalSpy updated(worker.get(), &DatabaseWorker::queueUpdated);
        queue->loadSinger(2);
        deliver(0);
        worker->addSongToQueue(2, 1, 3);
        updated.clear();
        queue->move(1, 0);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(updated.size(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 2").toInt(), 3);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 21").toInt(), 0);
        queue->loadSinger(2);
        deliver(1);
        worker->setQueueSongPlayed(2, 21, true);
        updated.clear();
        queue->remove(22);
        QCOMPARE(errors.size(), 2);
        QCOMPARE(updated.size(), 0);
        QCOMPARE(value("SELECT played FROM queuesongs WHERE qsongid = 21").toInt(), 1);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE qsongid = 22").toInt(), 1);
    }

    void queueTransferAppendsToTheSavedDestinationAndKeepsTheEntry()
    {
        exec("UPDATE rotationsingers SET paused = 1, position = -1 WHERE singerid = 2");
        exec("UPDATE queuesongs SET position = 7 WHERE qsongid = 22");
        exec("UPDATE queuesongs SET position = 3, keychg = -3, played = 1, artist = 'saved artist', title = 'saved title', "
             "discid = 'saved disc', path = 'saved path' WHERE qsongid = 11");
        exec("INSERT INTO queuesongs (qsongid, singer, song, played, position) VALUES "
             "(12, 1, 2, 0, NULL), (13, 1, 3, 0, 10), (14, 1, 1, 0, 10)");
        QSignalSpy errors(worker.get(), &DatabaseWorker::errorOccurred);
        QSignalSpy updated(worker.get(), &DatabaseWorker::queueUpdated);
        QSignalSpy loaded(worker.get(), &DatabaseWorker::rotationLoaded);
        QSignalSpy finished(worker.get(), &DatabaseWorker::queueSongTransferFinished);

        worker->transferQueueSong(1, 2, 11);

        QCOMPARE(errors.size(), 0);
        QCOMPARE(updated.size(), 2);
        QCOMPARE(updated.at(0).at(0).toInt(), 1);
        QCOMPARE(updated.at(1).at(0).toInt(), 2);
        QCOMPARE(loaded.size(), 1);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first(), QVariantList({1, 2, 11, true}));
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 1").toInt(), 3);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 12").toInt(), 0);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 13").toInt(), 1);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 14").toInt(), 2);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 2").toInt(), 3);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 22").toInt(), 7);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE qsongid = 11 AND singer = 2 AND song = 1 "
                       "AND position = 8 AND keychg = -3 AND played = 1 AND artist = 'saved artist' "
                       "AND title = 'saved title' AND discid = 'saved disc' AND path = 'saved path'").toInt(), 1);
    }

    void queueTransferRejectsStaleEntriesAndRollsBackOnFailure()
    {
        QSignalSpy errors(worker.get(), &DatabaseWorker::errorOccurred);
        QSignalSpy updated(worker.get(), &DatabaseWorker::queueUpdated);
        QSignalSpy failed(worker.get(), &DatabaseWorker::writeFailed);
        QSignalSpy finished(worker.get(), &DatabaseWorker::queueSongTransferFinished);

        worker->transferQueueSong(2, 3, 11); // Wrong owner.
        worker->transferQueueSong(1, 999, 11); // Destination removed.
        worker->transferQueueSong(1, 1, 11); // Same singer.
        worker->transferQueueSong(1, 3, 999); // Queue entry removed.
        exec("INSERT INTO queuesongs (qsongid, singer, song, played, position) VALUES (12, 1, 2, 0, 1)");
        exec("CREATE TRIGGER fail_queue_transfer AFTER UPDATE OF position ON queuesongs "
             "WHEN OLD.qsongid = 12 BEGIN SELECT RAISE(FAIL, 'injected queue transfer failure'); END");
        worker->transferQueueSong(1, 3, 11);

        QCOMPARE(errors.size(), 5);
        QCOMPARE(failed.size(), 5);
        QCOMPARE(updated.size(), 0);
        QCOMPARE(finished.size(), 5);
        for (const auto &result : finished)
            QVERIFY(!result.at(3).toBool());
        QCOMPARE(finished.last(), QVariantList({1, 3, 11, false}));
        QCOMPARE(value("SELECT singer FROM queuesongs WHERE qsongid = 11").toInt(), 1);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 12").toInt(), 1);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs WHERE singer = 3").toInt(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs").toInt(), 4);

        exec("DROP TRIGGER fail_queue_transfer");
        worker->transferQueueSong(1, 3, 11);
        QCOMPARE(errors.size(), 5);
        QCOMPARE(updated.size(), 2);
        QCOMPARE(finished.size(), 6);
        QCOMPARE(finished.last(), QVariantList({1, 3, 11, true}));
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 11 AND singer = 3").toInt(), 0);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 12 AND singer = 1").toInt(), 0);
    }

    void regularTrackingSavesAnEmptySingerAndKeepsTheSavedIdentity()
    {
        QSignalSpy saved(worker.get(), &DatabaseWorker::regularSingerSaved);
        QSignalSpy errors(worker.get(), &DatabaseWorker::errorOccurred);
        connect(worker.get(), &DatabaseWorker::regularSingerSaved, this, [&] {
            QVERIFY(value("SELECT COUNT(*) FROM historySingers").toInt() > 0);
        });
        worker->setSingerRegular(3, true);
        QCOMPARE(saved.size(), 1);
        QCOMPARE(value("SELECT regular FROM rotationSingers WHERE singerid = 3").toInt(), 1);
        const int emptyId = value("SELECT id FROM historySingers WHERE name = 'Empty'").toInt();
        QVERIFY(emptyId > 0);
        QCOMPARE(value("SELECT COUNT(*) FROM historySongs").toInt(), 0);
        worker->setSingerRegular(3, false);
        QCOMPARE(saved.size(), 1);
        QCOMPARE(value("SELECT regular FROM rotationSingers WHERE singerid = 3").toInt(), 0);
        QCOMPARE(value("SELECT id FROM historySingers WHERE name = 'Empty'").toInt(), emptyId);

        exec("INSERT INTO historySingers (id, name) VALUES (77, 'a')");
        exec("INSERT INTO regularVenueSingers VALUES (12, 77)");
        worker->setSingerRegular(1, true);
        QCOMPARE(saved.size(), 2);
        QCOMPARE(value("SELECT regular FROM rotationSingers WHERE singerid = 1").toInt(), 1);
        QCOMPARE(value("SELECT COUNT(*) FROM historySingers").toInt(), 2);
        const okj::QueueSong song{.id = 11, .singerId = 1, .dbSongId = 1, .keyChange = -2,
                                 .artist = "Artist A", .title = "Song A", .songId = "A", .path = "/a"};
        worker->recordKaraokePlay(song, "A", QDateTime::currentDateTime());
        QCOMPARE(value("SELECT historySinger FROM historySongs WHERE filepath = '/a'").toInt(), 77);
        worker->setSingerRegular(1, false);
        QCOMPARE(saved.size(), 2);
        QCOMPARE(value("SELECT singerId FROM regularVenueSingers WHERE venueId = 12").toInt(), 77);
        QCOMPARE(value("SELECT COUNT(*) FROM historySongs WHERE historySinger = 77").toInt(), 1);
        QCOMPARE(errors.size(), 0);
    }

    void automaticHistoryKeepsAmbiguousLegacyNamesSeparate()
    {
        exec("INSERT INTO historySingers (id, name) VALUES (77, 'ada'), (78, 'ADA')");
        QSignalSpy recorded(worker.get(), &DatabaseWorker::karaokePlayRecorded);
        const okj::QueueSong song{.id = 11, .singerId = 1, .dbSongId = 1, .artist = "Artist A",
                                 .title = "Song A", .songId = "A", .path = "/a"};
        worker->recordKaraokePlay(song, "Ada", QDateTime::currentDateTime());
        QCOMPARE(recorded.size(), 1);
        QCOMPARE(value("SELECT COUNT(*) FROM historySingers").toInt(), 3);
        QCOMPARE(value("SELECT name FROM historySingers JOIN historySongs ON historySinger = historySingers.id").toString(),
                 QString("Ada"));
        QCOMPARE(value("SELECT played FROM queueSongs WHERE qsongid = 11").toInt(), 1);
    }

    void regularEnrollmentSharesTheRotationTransaction()
    {
        QSignalSpy saved(worker.get(), &DatabaseWorker::regularSingerSaved);
        QSignalSpy errors(worker.get(), &DatabaseWorker::errorOccurred);
        exec("CREATE TRIGGER fail_regular BEFORE INSERT ON historySingers "
             "BEGIN SELECT RAISE(ABORT, 'injected enrollment failure'); END");
        worker->setSingerRegular(3, true);
        worker->addSinger("No songs", 0, true);
        QVERIFY(!worker->addSingerWithSong("With a song", 0, 1, 0, true));
        QCOMPARE(errors.size(), 3);
        QCOMPARE(saved.size(), 0);
        QCOMPARE(value("SELECT regular FROM rotationSingers WHERE singerid = 3").toInt(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM rotationSingers").toInt(), 3);
        QCOMPARE(value("SELECT COUNT(*) FROM queueSongs").toInt(), 3);
        QCOMPARE(value("SELECT COUNT(*) FROM historySingers").toInt(), 0);

        exec("DROP TRIGGER fail_regular");
        worker->addSinger("No songs", 0, true);
        QVERIFY(worker->addSingerWithSong("With a song", 0, 1, 0, true));
        QCOMPARE(saved.size(), 2);
        QCOMPARE(value("SELECT COUNT(*) FROM rotationSingers WHERE regular = 1").toInt(), 2);
        QCOMPARE(value("SELECT COUNT(*) FROM historySingers").toInt(), 2);
        QCOMPARE(value("SELECT COUNT(*) FROM queueSongs").toInt(), 4);
        QCOMPARE(value("SELECT COUNT(*) FROM historySongs").toInt(), 0);
    }

    void karaokePlayCommitsAllWritesOrNone()
    {
        exec("CREATE TRIGGER fail_played BEFORE UPDATE OF played ON queuesongs "
             "BEGIN SELECT RAISE(ABORT, 'injected play failure'); END");
        QSignalSpy saved(worker.get(), &DatabaseWorker::karaokePlayRecorded);
        QSignalSpy errors(worker.get(), &DatabaseWorker::errorOccurred);
        const okj::QueueSong song{.id = 11, .singerId = 1, .dbSongId = 1, .keyChange = -2,
                                 .artist = "Artist A", .title = "Song A", .songId = "A", .path = "/a"};
        const auto playedAt = QDateTime::currentDateTime();
        worker->recordKaraokePlay(song, "A", playedAt);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(saved.size(), 0);
        QCOMPARE(value("SELECT plays FROM dbsongs WHERE songid = 1").toInt(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM historySingers").toInt(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM historySongs").toInt(), 0);
        QCOMPARE(value("SELECT played FROM queuesongs WHERE qsongid = 11").toInt(), 0);

        exec("DROP TRIGGER fail_played");
        worker->recordKaraokePlay(song, "A", playedAt);
        worker->recordKaraokePlay(song, "A", playedAt.addSecs(1));
        QCOMPARE(errors.size(), 1);
        QCOMPARE(saved.size(), 2);
        QCOMPARE(saved.last().at(2).toInt(), 2);
        QCOMPARE(value("SELECT plays FROM dbsongs WHERE songid = 1").toInt(), 2);
        QCOMPARE(value("SELECT COUNT(*) FROM historySongs").toInt(), 1);
        QCOMPARE(value("SELECT plays FROM historySongs WHERE filepath = '/a'").toInt(), 2);
        QCOMPARE(value("SELECT keychange FROM historySongs WHERE filepath = '/a'").toInt(), -2);
        QCOMPARE(value("SELECT played FROM queuesongs WHERE qsongid = 11").toInt(), 1);
    }

    void queueStatementAndCommitFailuresRollBack()
    {
        QSignalSpy errors(worker.get(), &DatabaseWorker::errorOccurred);
        QSignalSpy updated(worker.get(), &DatabaseWorker::queueUpdated);
        queue->loadSinger(2);
        deliver(0);
        exec("CREATE TRIGGER fail_queue_update BEFORE UPDATE OF position ON queuesongs "
             "WHEN OLD.qsongid = 21 BEGIN SELECT RAISE(ABORT, 'injected queue failure'); END");
        queue->move(1, 0);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(updated.size(), 0);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 22").toInt(), 1);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 21").toInt(), 0);
        exec("DROP TRIGGER fail_queue_update");
        // A deferred foreign key fails at COMMIT after all UPDATEs have succeeded.
        auto background = QSqlDatabase::database("openkj_background");
        QSqlQuery pragma(background);
        QVERIFY(pragma.exec("PRAGMA foreign_keys = ON"));
        exec("CREATE TABLE parent (id INTEGER PRIMARY KEY)");
        exec("CREATE TABLE child (id INTEGER REFERENCES parent(id) DEFERRABLE INITIALLY DEFERRED)");
        exec("CREATE TRIGGER fail_commit AFTER UPDATE OF position ON queuesongs "
             "BEGIN INSERT INTO child VALUES (999); END");
        queue->loadSinger(2);
        deliver(1);
        queue->move(1, 0);
        QCOMPARE(errors.size(), 2);
        QCOMPARE(updated.size(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM child").toInt(), 0);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 21").toInt(), 0);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 22").toInt(), 1);
        exec("DROP TRIGGER fail_commit");
        queue->loadSinger(2);
        deliver(2);
        queue->move(1, 0);
        QCOMPARE(errors.size(), 2);
        QCOMPARE(updated.size(), 1);
        // Consecutive model commits use the expected result of the previous write.
        queue->move(0, 1);
        QCOMPARE(errors.size(), 2);
        QCOMPARE(updated.size(), 2);
        QCOMPARE(value("SELECT position FROM queuesongs WHERE qsongid = 21").toInt(), 0);
    }

    void songbookSubmissionReportsItsOwnCommitResult()
    {
        QSignalSpy saved(worker.get(), &DatabaseWorker::songbookRequestSaved);
        exec("CREATE TRIGGER fail_request_insert BEFORE INSERT ON queuesongs "
             "BEGIN SELECT RAISE(ABORT, 'injected insert failure'); END");
        worker->queueSongbookRequest(1, -1, "Request singer", 0, 1, -2);
        worker->queueSongbookRequest(2, 2, {}, 0, 1, 3);
        QCOMPARE(saved.size(), 2);
        QCOMPARE(saved.at(0).at(0).toULongLong(), quint64(1));
        QCOMPARE(saved.at(1).at(0).toULongLong(), quint64(2));
        QVERIFY(!saved.at(0).at(1).toBool());
        QVERIFY(!saved.at(1).at(1).toBool());
        QCOMPARE(value("SELECT COUNT(*) FROM rotationsingers").toInt(), 3);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs").toInt(), 3);

        exec("DROP TRIGGER fail_request_insert");
        worker->queueSongbookRequest(3, -1, "Request singer", 0, 1, -2);
        worker->queueSongbookRequest(4, 2, {}, 0, 1, 3);
        worker->queueSongbookRequest(5, 999, {}, 0, 1, 0);
        worker->queueSongbookRequest(6, -1, "Missing song", 0, 999, 0);
        QCOMPARE(saved.size(), 6);
        QVERIFY(saved.at(2).at(1).toBool());
        QVERIFY(saved.at(3).at(1).toBool());
        QVERIFY(!saved.at(4).at(1).toBool());
        QVERIFY(!saved.at(5).at(1).toBool());
        QCOMPARE(value("SELECT COUNT(*) FROM rotationsingers").toInt(), 4);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs").toInt(), 5);
        QCOMPARE(value("SELECT keychg FROM queuesongs JOIN rotationsingers ON singer = singerid "
                       "WHERE name = 'Request singer' AND song = 1").toInt(), -2);
        QCOMPARE(value("SELECT keychg FROM queuesongs WHERE singer = 2 AND song = 1 AND position = 2").toInt(), 3);
    }

    void compoundWritesAndFailedBeginDoNotReportSuccess()
    {
        QSignalSpy errors(worker.get(), &DatabaseWorker::errorOccurred);
        QSignalSpy added(worker.get(), &DatabaseWorker::singerAdded);
        QSignalSpy updated(worker.get(), &DatabaseWorker::queueUpdated);
        QSignalSpy loaded(worker.get(), &DatabaseWorker::rotationLoaded);
        exec("CREATE TRIGGER fail_queue_insert BEFORE INSERT ON queuesongs "
             "BEGIN SELECT RAISE(ABORT, 'injected insert failure'); END");
        worker->addSingerWithSong("Failed singer", 0, 1, 0);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(added.size(), 0);
        QCOMPARE(updated.size(), 0);
        QCOMPARE(loaded.size(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM rotationsingers").toInt(), 3);
        QVERIFY(library->refreshSong(1));
        queue->loadSinger(2);
        deliver(0);
        QSignalSpy modelErrors(queue.get(), &TableModelQueueSongs::databaseWriteError);
        QCOMPARE(queue->add(1), -1);
        QCOMPARE(modelErrors.size(), 1);
        QCOMPARE(queue->rowCount(), 2);
        exec("DROP TRIGGER fail_queue_insert");
        exec("CREATE TRIGGER fail_rotation_clear BEFORE DELETE ON rotationsingers "
             "BEGIN SELECT RAISE(ABORT, 'injected clear failure'); END");
        worker->clearRotation();
        QCOMPARE(errors.size(), 2);
        QCOMPARE(loaded.size(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM queuesongs").toInt(), 3);
        auto background = QSqlDatabase::database("openkj_background");
        QVERIFY(background.transaction());
        worker->addSinger("Failed begin", 0, false);
        QCOMPARE(errors.size(), 3);
        QCOMPARE(added.size(), 0);
        QCOMPARE(loaded.size(), 0);
        QVERIFY(background.rollback());
    }

};

QTEST_MAIN(QueueLoadingTest)
#include "queue_loading_test.moc"
