#include "../src/analytics.h"
#include "../src/analyticstab.h"
#include "../src/databasecleanup.h"
#include "../src/databaseschema.h"
#include "../src/databaseworker.h"
#include "../src/settings.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTabBar>
#include <QTableWidget>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTimeZone>
#include <spdlog/sinks/null_sink.h>

#include <algorithm>
#include <memory>

namespace analytics = okj::analytics;

class AnalyticsTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_temp;
    QSqlDatabase m_database;
    QString m_path;
    std::unique_ptr<DatabaseWorker> m_worker;

    void exec(const QString &sql)
    {
        QSqlQuery query(m_database);
        QVERIFY2(query.exec(sql), qPrintable(query.lastError().text()));
    }

    int number(const QString &sql)
    {
        QSqlQuery query(m_database);
        if (!query.exec(sql) || !query.next()) {
            QTest::qFail(qPrintable(sql + " " + query.lastError().text()), __FILE__, __LINE__);
            return -1;
        }
        return query.value(0).toInt();
    }

    QList<okj::QueueSong> queueForSinger(int singerId)
    {
        QList<okj::QueueSong> queue;
        const auto connected = connect(m_worker.get(), &DatabaseWorker::queueLoaded, this,
            [&queue](int, quint64, const QList<okj::QueueSong> &songs) { queue = songs; });
        m_worker->loadQueue(singerId, 1);
        disconnect(connected);
        return queue;
    }

    void addLibrarySongs()
    {
        exec("INSERT INTO dbSongs (songid, artist, title, discid, path, filename) VALUES "
             "(1, 'Artist', 'First song', 'V1', '/first.zip', 'first.zip'), "
             "(2, 'Artist', 'Second song', 'V2', '/second.zip', 'second.zip')");
    }

    static QDateTime showTime(const QDate &date, int hour, int minute = 0)
    {
        return QDateTime(date, QTime(hour, minute), QTimeZone::fromSecondsAheadOfUtc(-4 * 3600));
    }

    static void respondToConfirmation(QWidget &parent, QAbstractButton &action, QMessageBox::ButtonRole role)
    {
        QTimer unexpectedDialog;
        unexpectedDialog.setSingleShot(true);
        connect(&unexpectedDialog, &QTimer::timeout, &parent, [&parent] {
            if (auto *dialog = parent.findChild<QMessageBox *>())
                dialog->reject();
            QTest::qFail("Unexpected Analytics confirmation dialog", __FILE__, __LINE__);
        });
        unexpectedDialog.start(2000);
        QTimer::singleShot(0, &parent, [&parent, role] {
            auto *dialog = parent.findChild<QMessageBox *>();
            QVERIFY(dialog);
            for (auto *button : dialog->buttons()) {
                if (dialog->buttonRole(button) == role) {
                    button->click();
                    return;
                }
            }
            dialog->reject();
            QFAIL("The expected Analytics confirmation button was missing");
        });
        action.click();
    }

private slots:
    void initTestCase()
    {
        QLocale::setDefault(QLocale::c());
        QStandardPaths::setTestModeEnabled(true);
        spdlog::null_logger_mt("logger");
        QVERIFY(m_temp.isValid());
#ifdef Q_OS_LINUX
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_temp.filePath("settings"));
#endif
    }

    void init()
    {
        m_path = m_temp.filePath(QString::fromLatin1(QTest::currentTestFunction()) + ".sqlite");
        m_database = QSqlDatabase::addDatabase("QSQLITE", "analytics-test");
        QCOMPARE(okj::openAndMigrateDatabase(m_database, m_path), QString());
        m_worker = std::make_unique<DatabaseWorker>(m_path);
        QSignalSpy errors(m_worker.get(), &DatabaseWorker::errorOccurred);
        m_worker->init();
        QCOMPARE(errors.size(), 0);
    }

    void cleanup()
    {
        m_worker.reset();
        QSqlDatabase::removeDatabase("openkj_background");
        m_database.close();
        m_database = {};
        QSqlDatabase::removeDatabase("analytics-test");
    }

    void countsCommittedAddsAndConfirmedPlays()
    {
        addLibrarySongs();
        const auto now = QDateTime::currentDateTime();
        QCOMPARE(analytics::startSession(m_database, now), QString());
        const auto sessions = analytics::sessions(m_database);
        QCOMPARE(sessions.size(), 1);
        const auto sessionId = sessions.first().id;

        QSignalSpy errors(m_worker.get(), &DatabaseWorker::errorOccurred);
        QVERIFY(m_worker->addSingerWithSong("Ada", 0, 1, 0));
        m_worker->addSinger("Ben", 1, false);
        const int adaId = number("SELECT singerid FROM rotationSingers WHERE name = 'Ada'");
        const int benId = number("SELECT singerid FROM rotationSingers WHERE name = 'Ben'");
        QVERIFY(m_worker->addSongToQueue(adaId, 2, 0));
        QVERIFY(!m_worker->addSingerWithSong("Rolled back", 2, 999, 0));
        QVERIFY(!m_worker->addSongToQueue(adaId, 999, 0));
        QCOMPARE(errors.size(), 2);

        const auto originalQueue = queueForSinger(adaId);
        QCOMPARE(originalQueue.size(), 2);
        auto reordered = originalQueue;
        reordered.swapItemsAt(0, 1);
        reordered[0].position = 0;
        reordered[1].position = 1;
        m_worker->commitQueue(adaId, reordered, originalQueue);
        QCOMPARE(queueForSinger(adaId).first().id, reordered.first().id);
        m_worker->transferQueueSong(adaId, benId, originalQueue.first().id);
        const auto benQueue = queueForSinger(benId);
        QCOMPARE(benQueue.size(), 1);
        QCOMPARE(benQueue.first().id, originalQueue.first().id);
        m_worker->setQueueSongPlayed(benId, benQueue.first().id, true);
        QCOMPARE(errors.size(), 2);

        QString error;
        auto activity = analytics::sessionActivity(m_database, sessionId, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(activity.signedUp, 2);
        QCOMPARE(activity.songsQueued, 2);
        QCOMPARE(activity.songsPlayed, 0);

        exec("CREATE TRIGGER fail_tracked_play BEFORE UPDATE OF played ON queueSongs "
             "BEGIN SELECT RAISE(ABORT, 'injected playback write failure'); END");
        m_worker->recordKaraokePlay(benQueue.first(), {}, now.addSecs(1));
        QCOMPARE(errors.size(), 3);
        QCOMPARE(analytics::sessionActivity(m_database, sessionId).songsPlayed, 0);
        QCOMPARE(number("SELECT plays FROM dbSongs WHERE songid = 1"), 0);
        exec("DROP TRIGGER fail_tracked_play");

        m_worker->recordKaraokePlay(benQueue.first(), {}, now.addSecs(2));
        m_worker->recordKaraokePlay(benQueue.first(), {}, now.addSecs(3));
        const okj::QueueSong direct{.dbSongId = 2, .artist = "Artist", .title = "Second song",
                                    .songId = "V2", .path = "/second.zip"};
        m_worker->recordKaraokePlay(direct, {}, now.addSecs(4));
        QCOMPARE(errors.size(), 3);

        activity = analytics::sessionActivity(m_database, sessionId, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(activity.signedUp, 2);
        QCOMPARE(activity.singersWhoSang, 1);
        QCOMPARE(activity.turns, 2);
        QCOMPARE(activity.songsQueued, 2);
        QCOMPARE(activity.songsPlayed, 3);
        QCOMPARE(activity.unassignedPlays, 1);
        QCOMPARE(number("SELECT plays FROM dbSongs WHERE songid = 1"), 2);
        QCOMPARE(number("SELECT plays FROM dbSongs WHERE songid = 2"), 1);
    }

    void keepsOvernightSessionsIntactAndDeduplicatesTheDay()
    {
        addLibrarySongs();
        exec("INSERT INTO rotationSingers (singerid, name, position) VALUES (1, 'Ada', 0), (2, 'Ben', 1)");
        const QDate firstDay(2025, 6, 13);
        const auto secondDay = firstDay.addDays(1);
        const auto firstOpen = showTime(firstDay, 21);
        const auto firstClose = showTime(secondDay, 1);
        const okj::QueueSong ada{.singerId = 1, .dbSongId = 1, .artist = "Artist", .title = "First song",
                                 .songId = "V1", .path = "/first.zip"};
        const okj::QueueSong ben{.singerId = 2, .dbSongId = 2, .artist = "Artist", .title = "Second song",
                                 .songId = "V2", .path = "/second.zip"};

        QCOMPARE(analytics::startSession(m_database, firstOpen), QString());
        m_worker->recordKaraokePlay(ada, {}, showTime(firstDay, 23, 58));
        m_worker->recordKaraokePlay(ada, {}, showTime(secondDay, 0, 3));
        QCOMPARE(analytics::finishSession(m_database, firstClose), QString());

        const auto secondOpen = showTime(secondDay, 20);
        QCOMPARE(analytics::startSession(m_database, secondOpen), QString());
        m_worker->recordKaraokePlay(ada, {}, showTime(secondDay, 21));
        m_worker->recordKaraokePlay(ben, {}, showTime(secondDay, 22));
        QCOMPARE(analytics::finishSession(m_database, showTime(secondDay, 23)), QString());

        const auto idleDay = secondDay.addDays(4);
        QCOMPARE(analytics::startSession(m_database, showTime(idleDay, 15)), QString());
        QCOMPARE(analytics::finishSession(m_database, showTime(idleDay, 16)), QString());

        QString error;
        const auto dates = analytics::days(m_database, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(dates, (QList<QDate>{idleDay, secondDay, firstDay}));
        QCOMPARE(analytics::dayActivity(m_database, firstDay).songsPlayed, 1);
        const auto busiest = analytics::dayActivity(m_database, secondDay, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(busiest.singersWhoSang, 2);
        QCOMPARE(busiest.turns, 3);
        QCOMPARE(busiest.songsPlayed, 3);
        const auto adaActivity = std::find_if(busiest.singers.begin(), busiest.singers.end(),
            [](const analytics::Singer &singer) { return singer.name == "Ada"; });
        QVERIFY(adaActivity != busiest.singers.end());
        QCOMPARE(adaActivity->turns, 2);
        QCOMPARE(adaActivity->songs.size(), 1);
        QCOMPARE(adaActivity->songs.first().title, QString("First song"));
        QCOMPARE(adaActivity->songs.first().plays, 2);
        QCOMPARE(analytics::dayActivity(m_database, idleDay).songsPlayed, 0);

        const auto firstDaySessions = analytics::sessions(m_database, firstDay);
        QCOMPARE(firstDaySessions.size(), 1);
        const auto overnight = firstDaySessions.first();
        QCOMPARE(overnight.openedAt, firstOpen);
        QCOMPARE(overnight.endedAt, firstClose);
        QCOMPARE(overnight.status, analytics::SessionStatus::Finished);
        QCOMPARE(analytics::sessionActivity(m_database, overnight.id).songsPlayed, 2);

        const auto secondDaySessions = analytics::sessions(m_database, secondDay);
        QCOMPARE(secondDaySessions.size(), 2);
        QList<qint64> playedBySession;
        for (const auto &session : secondDaySessions)
            playedBySession.append(analytics::sessionActivity(m_database, session.id).songsPlayed);
        QCOMPARE(playedBySession, (QList<qint64>{2, 2}));
    }

    void groupsASavedRegularAcrossRotationRebuilds()
    {
        addLibrarySongs();
        const auto today = QDate::currentDate();
        const auto opened = QDateTime(today, QTime(0, 0), QTimeZone::LocalTime);
        QCOMPARE(analytics::startSession(m_database, opened), QString());
        QVERIFY(m_worker->addSingerWithSong("Ada", 0, 1, 0, true));
        const int firstId = number("SELECT singerid FROM rotationSingers WHERE name = 'Ada'");
        const auto firstQueue = queueForSinger(firstId);
        QCOMPARE(firstQueue.size(), 1);
        m_worker->recordKaraokePlay(firstQueue.first(), "Ada", opened.addSecs(60));
        QCOMPARE(analytics::finishSession(m_database, opened.addSecs(120)), QString());

        m_worker->clearRotation();
        QCOMPARE(analytics::startSession(m_database, opened.addSecs(180)), QString());
        QVERIFY(m_worker->addSingerWithSong("Ada", 0, 2, 0, true));
        const int secondId = number("SELECT singerid FROM rotationSingers WHERE name = 'Ada'");
        QVERIFY(secondId != firstId);
        const auto secondQueue = queueForSinger(secondId);
        QCOMPARE(secondQueue.size(), 1);
        m_worker->recordKaraokePlay(secondQueue.first(), "Ada", opened.addSecs(240));

        QString error;
        const auto activity = analytics::dayActivity(m_database, today, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(activity.signedUp, 1);
        QCOMPARE(activity.singersWhoSang, 1);
        QCOMPARE(activity.turns, 2);
        QCOMPARE(activity.singers.size(), 1);
        QCOMPARE(activity.singers.first().name, QString("Ada"));
        QCOMPARE(activity.singers.first().songs.size(), 2);
        QCOMPARE(number("SELECT COUNT(*) FROM historySingers WHERE name = 'Ada'"), 1);
    }

    void measuresHandoffsAgainstQueueReadiness()
    {
        addLibrarySongs();
        QVERIFY(m_worker->addSingerWithSong("Ada", 0, 1, 0));
        const auto now = QDateTime::currentDateTime();
        QCOMPARE(analytics::startSession(m_database, now.addSecs(-120)), QString());
        QVERIFY(m_worker->addSingerWithSong("Ben", 1, 2, 0));
        const int adaId = number("SELECT singerid FROM rotationSingers WHERE name = 'Ada'");
        const int benId = number("SELECT singerid FROM rotationSingers WHERE name = 'Ben'");
        const auto adaQueue = queueForSinger(adaId);
        const auto benQueue = queueForSinger(benId);
        QCOMPARE(adaQueue.size(), 1);
        QCOMPARE(benQueue.size(), 1);

        QSignalSpy errors(m_worker.get(), &DatabaseWorker::errorOccurred);
        const auto previousEnd = now.addSecs(-30);
        m_worker->recordKaraokePlay(adaQueue.first(), {}, now.addSecs(20), 50000, previousEnd);
        m_worker->recordKaraokePlay(benQueue.first(), {}, now.addSecs(40), 70000, previousEnd);
        QCOMPARE(errors.size(), 0);

        const auto sessions = analytics::sessions(m_database);
        QCOMPARE(sessions.size(), 1);
        const auto activity = analytics::sessionActivity(m_database, sessions.first().id);
        QCOMPARE(activity.songsQueued, 1);
        QCOMPARE(activity.songsPlayed, 2);
        QCOMPARE(activity.medianGapMs.value_or(-1), 60000);
        QCOMPARE(activity.medianReadyGapMs.value_or(-1), 50000);
        QCOMPARE(activity.medianEmptyGapMs.value_or(-1), 70000);
    }

    void summarizesTypicalTurnoutOnKaraokeDaysOnly()
    {
        addLibrarySongs();
        exec("INSERT INTO rotationSingers (singerid, name, position) VALUES "
             "(1, 'Ada', 0), (2, 'Ben', 1), (3, 'Cora', 2), (4, 'Dee', 3), (5, 'Eli', 4)");
        const QDate today(2025, 9, 17);
        QString error;
        const auto empty = analytics::recentTurnout(m_database, today, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(empty.last30Days.sampleDays, 0);
        QCOMPARE(empty.last90Days.sampleDays, 0);
        QVERIFY(!empty.last30Days.medianSingers.has_value());
        QVERIFY(!empty.last90Days.medianSingers.has_value());

        QSignalSpy errors(m_worker.get(), &DatabaseWorker::errorOccurred);
        const auto show = [&](int daysAgo, int hour, const QList<int> &singers) {
            const auto opened = showTime(today.addDays(-daysAgo), hour);
            QCOMPARE(analytics::startSession(m_database, opened), QString());
            for (int singerId : singers) {
                const okj::QueueSong song{.singerId = singerId, .dbSongId = 1, .artist = "Artist",
                                          .title = "First song", .songId = "V1", .path = "/first.zip"};
                m_worker->recordKaraokePlay(song, {}, opened.addSecs(60));
            }
            QCOMPARE(analytics::finishSession(m_database, opened.addSecs(120)), QString());
        };
        show(90, 18, {1}); // Just outside both windows.
        show(89, 18, {1, 2, 3, 4});
        show(30, 18, {1, 2, 3, 4, 5});
        show(29, 18, {1, 2});
        show(7, 18, {0}); // A start without an assigned singer.
        show(5, 18, {}); // An app session without karaoke activity.
        show(0, 14, {1, 1});
        show(0, 18, {1, 2, 3});
        show(-1, 18, {1});
        QCOMPARE(errors.size(), 0);

        const auto turnout = analytics::recentTurnout(m_database, today, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(turnout.last30Days.sampleDays, 2);
        QCOMPARE(turnout.last30Days.medianSingers.value_or(-1), 2.5);
        QCOMPARE(turnout.last90Days.sampleDays, 4);
        QCOMPARE(turnout.last90Days.medianSingers.value_or(-1), 3.5);

        QVERIFY(m_worker->addSongToQueue(1, 2, 0));
        QCOMPARE(analytics::clearActivity(m_database, showTime(today.addDays(2), 18)), QString());
        const auto cleared = analytics::recentTurnout(m_database, today, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(cleared.last30Days.sampleDays, 0);
        QCOMPARE(cleared.last90Days.sampleDays, 0);
        QVERIFY(!cleared.last30Days.medianSingers.has_value());
        QVERIFY(!cleared.last90Days.medianSingers.has_value());
        QCOMPARE(analytics::rotationReadiness(m_database).readySingers, 1);
    }

    void countsOnlyReadySongsInTheActiveRotation()
    {
        QString error;
        const auto empty = analytics::rotationReadiness(m_database, 0, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(empty.readySingers, 0);
        QCOMPARE(empty.activeSingers, 0);

        addLibrarySongs();
        exec("INSERT INTO dbSongs (songid, path, healthExcluded) VALUES "
             "(3, '/excluded.zip', 1), (4, '', 0)");
        exec("INSERT INTO rotationSingers (singerid, name, position, paused) VALUES "
             "(1, 'Ada', 0, 0), (2, 'Ben', 1, 0), (3, 'Cora', 2, 0), (4, 'Dee', 3, 0), "
             "(5, 'Eli', 4, 0), (6, 'Fran', -1, 1)");
        exec("INSERT INTO queueSongs (qsongid, singer, song, played, position) VALUES "
             "(11, 1, 1, 0, 0), (12, 1, 2, 0, 1), (21, 2, 1, 0, 0), "
             "(31, 3, 3, 0, 0), (32, 3, 999, 0, 1), (33, 3, 4, 0, 2), "
             "(41, 4, 1, 1, 0), (42, 4, 2, 0, NULL), (61, 6, 1, 0, 0)");

        const auto ready = analytics::rotationReadiness(m_database, 0, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(ready.activeSingers, 5);
        QCOMPARE(ready.readySingers, 2);
        QCOMPARE(analytics::rotationReadiness(m_database, 11).readySingers, 2);
        const auto whilePlayingOnlySong = analytics::rotationReadiness(m_database, 21, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(whilePlayingOnlySong.activeSingers, 5);
        QCOMPARE(whilePlayingOnlySong.readySingers, 1);
    }

    void recoversTheLastCheckpointAndClearsOnlyActivity()
    {
        addLibrarySongs();
        const QDate firstDay(2025, 7, 1);
        const auto opened = showTime(firstDay, 19);
        const auto lastSeen = showTime(firstDay, 23, 45);
        const okj::QueueSong song{.dbSongId = 1, .artist = "Artist", .title = "First song",
                                  .songId = "V1", .path = "/first.zip"};
        QCOMPARE(analytics::startSession(m_database, opened), QString());
        m_worker->recordKaraokePlay(song, {}, showTime(firstDay, 21));
        QCOMPARE(analytics::checkpoint(m_database, lastSeen), QString());

        m_database.close();
        QVERIFY2(m_database.open(), qPrintable(m_database.lastError().text()));
        QCOMPARE(analytics::recoverInterruptedSessions(m_database), QString());
        QVERIFY(!analytics::trackingActive(m_database));
        QCOMPARE(analytics::days(m_database), (QList<QDate>{firstDay}));
        const auto recovered = analytics::sessions(m_database, firstDay);
        QCOMPARE(recovered.size(), 1);
        QCOMPARE(recovered.first().status, analytics::SessionStatus::Interrupted);
        QCOMPARE(recovered.first().endedAt, lastSeen);
        QCOMPARE(analytics::sessionActivity(m_database, recovered.first().id).songsPlayed, 1);
        QCOMPARE(analytics::sessions(m_database, firstDay.addDays(1)).size(), 0);

        const auto reopened = showTime(firstDay.addDays(2), 17);
        QCOMPARE(analytics::startSession(m_database, reopened), QString());
        m_worker->recordKaraokePlay(song, {}, reopened.addSecs(60));
        QCOMPARE(analytics::clearActivity(m_database, reopened.addSecs(120)), QString());
        const auto sessions = analytics::sessions(m_database);
        QCOMPARE(sessions.size(), 1);
        QCOMPARE(sessions.first().status, analytics::SessionStatus::Running);
        QCOMPARE(sessions.first().openedAt, reopened);
        QCOMPARE(analytics::sessionActivity(m_database, sessions.first().id).songsPlayed, 0);
        QVERIFY(analytics::sessions(m_database, firstDay).isEmpty());
        const auto lifetime = analytics::lifetimeSongs(m_database);
        QCOMPARE(lifetime.size(), 1);
        QCOMPARE(lifetime.first().plays, 2);

        // A confirmed play can reach the database worker after the history reset.
        m_worker->recordKaraokePlay(song, {}, reopened.addSecs(90));
        QCOMPARE(analytics::sessionActivity(m_database, sessions.first().id).songsPlayed, 0);
        QCOMPARE(number("SELECT plays FROM dbSongs WHERE songid = 1"), 3);
        m_worker->recordKaraokePlay(song, {}, reopened.addSecs(180));
        QCOMPARE(analytics::sessionActivity(m_database, sessions.first().id).songsPlayed, 1);
        exec("UPDATE dbSongs SET plays = 3 WHERE songid = 2");
        exec("DELETE FROM dbSongs WHERE songid = 2");
        QCOMPARE(analytics::lifetimeSongs(m_database).size(), 2);
        QCOMPARE(okj::clearKaraokeLibrary(m_database).error, QString());
        QVERIFY(analytics::lifetimeSongs(m_database).isEmpty());
        QCOMPARE(analytics::sessionActivity(m_database, sessions.first().id).songsPlayed, 1);
    }

    void tracksOnlyExplicitlyStartedSessions()
    {
        addLibrarySongs();
        const QDate showDate(2025, 10, 17);
        const auto opened = showTime(showDate, 19);
        QCOMPARE(analytics::recoverInterruptedSessions(m_database), QString());
        QString error;
        QVERIFY(!analytics::trackingActive(m_database, &error));
        QVERIFY2(error.isEmpty(), qPrintable(error));

        QSignalSpy errors(m_worker.get(), &DatabaseWorker::errorOccurred);
        QVERIFY(m_worker->addSingerWithSong("Ada", 0, 1, 0, true));
        const int adaId = number("SELECT singerid FROM rotationSingers WHERE name = 'Ada'");
        const auto beforeStart = queueForSinger(adaId);
        QCOMPARE(beforeStart.size(), 1);
        m_worker->recordKaraokePlay(beforeStart.first(), "Ada", opened.addSecs(-60));
        QVERIFY(queueForSinger(adaId).first().played);
        QCOMPARE(number("SELECT plays FROM dbSongs WHERE songid = 1"), 1);
        QCOMPARE(number("SELECT plays FROM historySongs WHERE filepath = '/first.zip'"), 1);
        QVERIFY(analytics::sessions(m_database).isEmpty());
        QVERIFY(analytics::days(m_database).isEmpty());

        QCOMPARE(analytics::startSession(m_database, opened), QString());
        QCOMPARE(analytics::startSession(m_database, opened.addSecs(1)), QString());
        QVERIFY(analytics::trackingActive(m_database));
        const auto active = analytics::sessions(m_database);
        QCOMPARE(active.size(), 1);
        QCOMPARE(active.first().openedAt, opened);
        const auto firstSessionId = active.first().id;

        QVERIFY(m_worker->addSongToQueue(adaId, 2, 0));
        const auto tracked = queueForSinger(adaId);
        QCOMPARE(tracked.size(), 2);
        const auto nextSong = tracked.last();
        // The worker saves the playback and lifetime count, but the Activity period has a later start.
        m_worker->recordKaraokePlay(nextSong, "Ada", opened.addSecs(-2));
        QVERIFY(queueForSinger(adaId).last().played);
        QCOMPARE(analytics::sessionActivity(m_database, firstSessionId).songsPlayed, 0);

        m_worker->recordKaraokePlay(nextSong, "Ada", opened.addSecs(10), 15000, opened.addSecs(-5));
        auto activity = analytics::sessionActivity(m_database, firstSessionId, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(activity.singersWhoSang, 1);
        QCOMPARE(activity.songsQueued, 1);
        QCOMPARE(activity.songsPlayed, 1);
        QCOMPARE(activity.gaps, 0);
        QCOMPARE(number("SELECT plays FROM dbSongs WHERE songid = 2"), 2);
        QCOMPARE(number("SELECT plays FROM historySongs WHERE filepath = '/second.zip'"), 2);

        const auto closed = opened.addSecs(120);
        QCOMPARE(analytics::finishSession(m_database, closed), QString());
        QVERIFY(!analytics::trackingActive(m_database));
        const auto saved = analytics::sessions(m_database);
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().status, analytics::SessionStatus::Finished);
        QCOMPARE(saved.first().endedAt, closed);

        const auto offDay = showDate.addDays(1);
        m_worker->recordKaraokePlay(nextSong, "Ada", showTime(offDay, 14));
        QVERIFY(!analytics::days(m_database).contains(offDay));
        QCOMPARE(analytics::sessionActivity(m_database, firstSessionId).songsPlayed, 1);

        const auto reopened = showTime(showDate.addDays(2), 20);
        QCOMPARE(analytics::startSession(m_database, reopened), QString());
        const auto sessions = analytics::sessions(m_database);
        QCOMPARE(sessions.size(), 2);
        QCOMPARE(sessions.first().openedAt, reopened);
        QVERIFY(sessions.first().id != firstSessionId);
        QCOMPARE(analytics::sessionActivity(m_database, sessions.first().id).songsPlayed, 0);
        QCOMPARE(errors.size(), 0);
    }

    void deletesOnlyTheCurrentSessionAndItsActivity()
    {
        addLibrarySongs();
        const auto opened = showTime(QDate::currentDate(), 9);
        QCOMPARE(analytics::startSession(m_database, opened), QString());
        QVERIFY(m_worker->addSingerWithSong("Ada", 0, 1, 0, true));
        const int adaId = number("SELECT singerid FROM rotationSingers WHERE name = 'Ada'");
        const auto firstQueue = queueForSinger(adaId);
        QCOMPARE(firstQueue.size(), 1);
        m_worker->recordKaraokePlay(firstQueue.first(), "Ada", opened.addSecs(5));
        QCOMPARE(analytics::finishSession(m_database, opened.addSecs(10)), QString());
        const auto saved = analytics::sessions(m_database, opened.date());
        QCOMPARE(saved.size(), 1);

        QCOMPARE(analytics::startSession(m_database, opened.addSecs(20)), QString());
        QVERIFY(m_worker->addSongToQueue(adaId, 2, 0));
        const auto secondQueue = queueForSinger(adaId);
        QCOMPARE(secondQueue.size(), 2);
        m_worker->recordKaraokePlay(secondQueue.last(), "Ada", opened.addSecs(25));
        const auto today = analytics::sessions(m_database, opened.date());
        QCOMPARE(today.size(), 2);
        const auto deletedId = today.first().id;
        QCOMPARE(analytics::dayActivity(m_database, opened.date()).songsPlayed, 2);

        exec("CREATE TRIGGER prevent_session_delete BEFORE DELETE ON analyticsSessions "
             "BEGIN SELECT RAISE(ABORT, 'injected session delete failure'); END");
        const auto error = analytics::finishSession(m_database, opened.addSecs(30), true);
        QVERIFY2(error.contains("injected session delete failure"), qPrintable(error));
        QVERIFY(analytics::trackingActive(m_database));
        QCOMPARE(analytics::sessionActivity(m_database, deletedId).songsPlayed, 1);
        exec("DROP TRIGGER prevent_session_delete");

        QCOMPARE(analytics::finishSession(m_database, opened.addSecs(30), true), QString());
        QVERIFY(!analytics::trackingActive(m_database));
        const auto remaining = analytics::sessions(m_database, opened.date());
        QCOMPARE(remaining.size(), 1);
        QCOMPARE(remaining.first().id, saved.first().id);
        QCOMPARE(analytics::dayActivity(m_database, opened.date()).songsPlayed, 1);
        QCOMPARE(analytics::sessionActivity(m_database, deletedId).signedUp, 0);
        QCOMPARE(analytics::sessionActivity(m_database, deletedId).songsQueued, 0);
        QCOMPARE(analytics::sessionActivity(m_database, deletedId).songsPlayed, 0);
        QCOMPARE(number("SELECT plays FROM dbSongs WHERE songid = 2"), 1);
        QCOMPARE(number("SELECT plays FROM historySongs WHERE filepath = '/second.zip'"), 1);
        QVERIFY(queueForSinger(adaId).last().played);

        const auto newDay = showTime(opened.date().addDays(3), 17);
        QCOMPARE(analytics::startSession(m_database, newDay), QString());
        QCOMPARE(analytics::finishSession(m_database, newDay.addSecs(1), true), QString());
        QVERIFY(!analytics::days(m_database).contains(newDay.date()));
        QCOMPARE(analytics::sessions(m_database).size(), 1);
    }

    void remembersTrackActivityAcrossCleanReopens()
    {
        Settings previousSettings;
        auto *preferences = previousSettings.findChild<QSettings *>(QString(), Qt::FindDirectChildrenOnly);
        QVERIFY(preferences);
        const auto key = QStringLiteral("analytics/trackActivity");
        const auto previousValue = preferences->value(key);
        const auto restorePreference = qScopeGuard([&] {
            if (previousValue.isValid())
                preferences->setValue(key, previousValue);
            else
                preferences->remove(key);
            previousSettings.sync();
        });
        preferences->remove(key);
        previousSettings.sync();
        QVERIFY(!Settings().analyticsTrackActivity());

        const auto saveSelection = [this, &previousSettings, preferences] {
            previousSettings.setAnalyticsTrackActivity(analytics::trackingActive(m_database));
            previousSettings.sync();
            return preferences->status();
        };
        const auto openWithPreference = [this](const QDateTime &openedAt) {
            m_database.close();
            QVERIFY2(m_database.open(), qPrintable(m_database.lastError().text()));
            QCOMPARE(analytics::recoverInterruptedSessions(m_database), QString());
            if (Settings().analyticsTrackActivity())
                QCOMPARE(analytics::startSession(m_database, openedAt), QString());
        };

        const auto firstOpen = showTime(QDate(2025, 10, 17), 19);
        QCOMPARE(analytics::startSession(m_database, firstOpen), QString());
        QCOMPARE(saveSelection(), QSettings::NoError);
        const auto firstClose = firstOpen.addSecs(60);
        QCOMPARE(analytics::finishSession(m_database, firstClose), QString());

        const auto secondOpen = firstOpen.addDays(1);
        openWithPreference(secondOpen);
        QVERIFY(analytics::trackingActive(m_database));
        const auto afterReopen = analytics::sessions(m_database);
        QCOMPARE(afterReopen.size(), 2);
        QCOMPARE(afterReopen.first().openedAt, secondOpen);
        QCOMPARE(afterReopen.first().status, analytics::SessionStatus::Running);
        QCOMPARE(afterReopen.last().openedAt, firstOpen);
        QCOMPARE(afterReopen.last().endedAt, firstClose);
        QCOMPARE(afterReopen.last().status, analytics::SessionStatus::Finished);

        QCOMPARE(analytics::finishSession(m_database, secondOpen.addSecs(60)), QString());
        QCOMPARE(saveSelection(), QSettings::NoError);
        const auto thirdOpen = secondOpen.addDays(1);
        openWithPreference(thirdOpen);
        QVERIFY(!analytics::trackingActive(m_database));
        QVERIFY(!Settings().analyticsTrackActivity());
        QCOMPARE(analytics::sessions(m_database).size(), 2);
        QVERIFY(!analytics::days(m_database).contains(thirdOpen.date()));
    }

    void preservesLifetimeCountAcrossRemovalAndReaddition()
    {
        addLibrarySongs();
        exec("UPDATE dbSongs SET plays = 7, lastplay = '2025-06-01T20:30:00Z' WHERE songid = 1");
        auto lifetime = analytics::lifetimeSongs(m_database);
        QCOMPARE(lifetime.size(), 1);
        QCOMPARE(lifetime.first().plays, 7);
        QVERIFY(!lifetime.first().archived);
        const auto lastPlayedAt = lifetime.first().lastPlayedAt;
        QVERIFY(lastPlayedAt.isValid());

        exec("DELETE FROM dbSongs WHERE songid = 1");
        lifetime = analytics::lifetimeSongs(m_database);
        QCOMPARE(lifetime.size(), 1);
        QCOMPARE(lifetime.first().path, QString("/first.zip"));
        QCOMPARE(lifetime.first().plays, 7);
        QCOMPARE(lifetime.first().lastPlayedAt, lastPlayedAt);
        QVERIFY(lifetime.first().archived);

        exec("INSERT INTO dbSongs (songid, artist, title, discid, path) VALUES "
             "(3, 'Different artist', 'Different song', 'V3', '/first.zip')");
        QCOMPARE(number("SELECT plays FROM dbSongs WHERE songid = 3"), 0);
        QCOMPARE(analytics::lifetimeSongs(m_database).size(), 1);
        QVERIFY(analytics::lifetimeSongs(m_database).first().archived);
        exec("DELETE FROM dbSongs WHERE songid = 3");

        exec("INSERT INTO dbSongs (songid, artist, title, discid, path, filename) VALUES "
             "(4, 'Artist', 'First song', 'V1', '/first.zip', 'first.zip')");
        lifetime = analytics::lifetimeSongs(m_database);
        QCOMPARE(lifetime.size(), 1);
        QCOMPARE(lifetime.first().plays, 7);
        QVERIFY(!lifetime.first().archived);
        QCOMPARE(number("SELECT plays FROM dbSongs WHERE songid = 4"), 7);
    }

    void activityCheckboxStartsTracksAndShowsKeepDeleteCancel()
    {
        AnalyticsTab tab(m_database);
        tab.show();
        QSignalSpy toggles(&tab, &AnalyticsTab::trackingActiveChanged);
        auto *track = tab.findChild<QCheckBox *>("analyticsTrackActivity");
        QVERIFY(track);
        QTRY_VERIFY(track->isEnabled());
        QVERIFY(!track->isChecked());
        QVERIFY(!tab.trackingActive());
        QVERIFY(analytics::sessions(m_database).isEmpty());

        const auto beforeClick = QDateTime::currentDateTime();
        track->click();
        QVERIFY(track->isChecked());
        QVERIFY(tab.trackingActive());
        QVERIFY(analytics::trackingActive(m_database));
        const auto started = analytics::sessions(m_database);
        QCOMPARE(started.size(), 1);
        QVERIFY(started.first().openedAt >= beforeClick);
        QCOMPARE(toggles.size(), 1);
        QCOMPARE(toggles.first().first().toBool(), true);

        respondToConfirmation(tab, *track, QMessageBox::RejectRole);
        QVERIFY(track->isChecked());
        QVERIFY(analytics::trackingActive(m_database));
        QCOMPARE(toggles.size(), 1);
        QCOMPARE(analytics::sessions(m_database).first().id, started.first().id);

        respondToConfirmation(tab, *track, QMessageBox::AcceptRole);
        QVERIFY(!track->isChecked());
        QVERIFY(!analytics::trackingActive(m_database));
        QCOMPARE(toggles.size(), 2);
        QCOMPARE(toggles.last().first().toBool(), false);
        const auto kept = analytics::sessions(m_database);
        QCOMPARE(kept.size(), 1);
        QCOMPARE(kept.first().id, started.first().id);
        QCOMPARE(kept.first().status, analytics::SessionStatus::Finished);

        track->click();
        QVERIFY(track->isChecked());
        QCOMPARE(analytics::sessions(m_database).size(), 2);
        respondToConfirmation(tab, *track, QMessageBox::DestructiveRole);
        QVERIFY(!track->isChecked());
        QVERIFY(!tab.trackingActive());
        QVERIFY(!analytics::trackingActive(m_database));
        QCOMPARE(toggles.size(), 4);
        QCOMPARE(toggles.last().first().toBool(), false);
        const auto remaining = analytics::sessions(m_database);
        QCOMPARE(remaining.size(), 1);
        QCOMPARE(remaining.first().id, kept.first().id);
    }

    void showsTurnoutRangeAndLiveQueueReadiness()
    {
        AnalyticsTab tab(m_database);
        tab.resize(880, 630);
        tab.show();
        auto *readiness = tab.findChild<QLabel *>("analyticsRotationReadiness");
        auto *turnout = tab.findChild<QLabel *>("analyticsTypicalTurnout");
        auto *range = tab.findChild<QComboBox *>("analyticsTurnoutRange");
        QVERIFY(readiness && turnout && range);
        QTRY_COMPARE(readiness->text(), QString("No active singers"));
        QTRY_COMPARE(turnout->text(), QString("No karaoke days in this range."));
        QCOMPARE(range->currentData().toInt(), 30);

        addLibrarySongs();
        exec("INSERT INTO rotationSingers (singerid, name, position) VALUES "
             "(1, 'Ada', 0), (2, 'Ben', 1), (3, 'Cora', 2)");
        const auto today = QDate::currentDate();
        const auto older = showTime(today.addDays(-40), 17);
        QCOMPARE(analytics::startSession(m_database, older), QString());
        okj::QueueSong song{.dbSongId = 1, .artist = "Artist", .title = "First song",
                            .songId = "V1", .path = "/first.zip"};
        for (int singerId : {1, 2, 3}) {
            song.singerId = singerId;
            m_worker->recordKaraokePlay(song, {}, older.addSecs(singerId));
        }
        QCOMPARE(analytics::finishSession(m_database, older.addSecs(60)), QString());
        const auto newer = showTime(today.addDays(-2), 17);
        QCOMPARE(analytics::startSession(m_database, newer), QString());
        song.singerId = 1;
        m_worker->recordKaraokePlay(song, {}, newer.addSecs(1));
        QCOMPARE(analytics::finishSession(m_database, newer.addSecs(60)), QString());
        QVERIFY(m_worker->addSongToQueue(1, 1, 0));

        tab.refresh();
        tab.refreshRotationReadiness();
        QTRY_COMPARE(readiness->text(), QString("1 of 3 singers have a song ready"));
        QTRY_COMPARE(turnout->text(), QString("Median 1 singer · 1 karaoke day"));
        const int last90Days = range->findData(90);
        QVERIFY(last90Days >= 0);
        range->setCurrentIndex(last90Days);
        QTRY_COMPARE(turnout->text(), QString("Median 2 singers · 2 karaoke days"));

        const auto queue = queueForSinger(1);
        QCOMPARE(queue.size(), 1);
        tab.setPlayingQueueId(queue.first().id);
        QTRY_COMPARE(readiness->text(), QString("0 of 3 singers have a song ready"));
        QVERIFY(m_worker->addSongToQueue(1, 2, 0));
        tab.refreshRotationReadiness();
        QTRY_COMPARE(readiness->text(), QString("1 of 3 singers have a song ready"));
    }

    void showsDayAndSessionDetailsAndLifetimeSearch()
    {
        addLibrarySongs();
        exec("INSERT INTO rotationSingers (singerid, name, position) VALUES (1, 'Ada', 0), (2, 'Ben', 1)");
        const QDate date(2025, 8, 6);
        const okj::QueueSong ada{.singerId = 1, .dbSongId = 1, .artist = "Artist", .title = "First song",
                                 .songId = "V1", .path = "/first.zip"};
        const okj::QueueSong ben{.singerId = 2, .dbSongId = 2, .artist = "Artist", .title = "Second song",
                                 .songId = "V2", .path = "/second.zip"};
        QCOMPARE(analytics::startSession(m_database, showTime(date, 12)), QString());
        m_worker->recordKaraokePlay(ada, {}, showTime(date, 13));
        QCOMPARE(analytics::finishSession(m_database, showTime(date, 14)), QString());
        QCOMPARE(analytics::startSession(m_database, showTime(date, 19)), QString());
        m_worker->recordKaraokePlay(ben, {}, showTime(date, 20));
        QCOMPARE(analytics::finishSession(m_database, showTime(date, 21)), QString());

        AnalyticsTab tab(m_database);
        tab.resize(880, 630);
        tab.show();
        auto *views = tab.findChild<QTabWidget *>("analyticsViews");
        auto *scope = tab.findChild<QTabBar *>("analyticsScope");
        auto *period = tab.findChild<QComboBox *>("analyticsPeriodPicker");
        auto *daySessions = tab.findChild<QComboBox *>("analyticsDaySessions");
        auto *singers = tab.findChild<QTableWidget *>("analyticsSingers");
        auto *singerSongs = tab.findChild<QTableWidget *>("analyticsSingerSongs");
        QVERIFY(views && scope && period && daySessions && singers && singerSongs);
        QTRY_COMPARE(period->count(), 2);
        scope->setCurrentIndex(1);
        QCOMPARE(period->count(), 1);
        QCOMPARE(period->currentData().toDate(), date);
        QCOMPARE(daySessions->count(), 3);
        QCOMPARE(singers->rowCount(), 2);
        QCOMPARE(singers->item(0, 1)->text(), QString("1"));
        QCOMPARE(singers->item(1, 1)->text(), QString("1"));

        const auto sessions = analytics::sessions(m_database, date);
        QCOMPARE(sessions.size(), 2);
        for (const auto &session : sessions) {
            const int index = daySessions->findData(session.id);
            QVERIFY(index > 0);
            daySessions->setCurrentIndex(index);
            daySessions->activated(index);
            QCOMPARE(scope->currentIndex(), 0);
            QCOMPARE(period->currentData().toLongLong(), session.id);
            const bool matinee = session.openedAt == showTime(date, 12);
            singers->selectRow(matinee ? 0 : 1);
            QCOMPARE(singerSongs->rowCount(), 1);
            QCOMPARE(singerSongs->item(0, 0)->text(), matinee ? QString("First song") : QString("Second song"));
            scope->setCurrentIndex(1);
        }

        auto *clear = tab.findChild<QPushButton *>("analyticsClearActivity");
        QVERIFY(clear && clear->isEnabled());
        QSignalSpy cleared(&tab, &AnalyticsTab::activityCleared);
        respondToConfirmation(tab, *clear, QMessageBox::RejectRole);
        QCOMPARE(cleared.size(), 0);
        QCOMPARE(analytics::sessions(m_database).size(), 2);
        respondToConfirmation(tab, *clear, QMessageBox::DestructiveRole);
        QCOMPARE(cleared.size(), 1);
        QCOMPARE(period->count(), 0);

        auto *lifetime = tab.findChild<QTableView *>("analyticsLifetimeSongs");
        auto *search = tab.findChild<QLineEdit *>("analyticsSongSearch");
        QVERIFY(lifetime && search);
        views->setCurrentIndex(1);
        QTRY_COMPARE(lifetime->model()->rowCount(), 2);
        search->setText("v1");
        QCOMPARE(lifetime->model()->rowCount(), 1);
        QVERIFY(lifetime->model()->index(0, 0).data().toString().contains("First song"));
        search->setText("no such song");
        QCOMPARE(lifetime->model()->rowCount(), 0);
        search->clear();
        QCOMPARE(lifetime->model()->rowCount(), 2);
    }
};

QTEST_MAIN(AnalyticsTest)
#include "analytics_test.moc"
