#include "databaseschema.h"
#include "librarytabdata.h"
#include "zipfilepath.h"

#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <zip.h>

namespace {

using okj::LibraryTrackIssue;

QList<int> trackIds(const okj::LibraryProblems &problems)
{
    QList<int> ids;
    for (const auto &track : problems.tracks)
        ids.append(track.id);
    return ids;
}

bool writeMedia(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

bool writeKaraokeArchive(const QString &path)
{
    auto *archive = zip_open(okj::zipFilePath(path).constData(), ZIP_CREATE | ZIP_TRUNCATE, nullptr);
    if (!archive)
        return false;
    auto discard = qScopeGuard([archive] { zip_discard(archive); });
    for (const auto *name : {"track.cdg", "track.mp3"}) {
        auto *entry = zip_source_buffer(archive, "media", 5, 0);
        if (!entry)
            return false;
        if (zip_file_add(archive, name, entry, 0) < 0) {
            zip_source_free(entry);
            return false;
        }
    }
    if (zip_close(archive) != 0)
        return false;
    discard.dismiss();
    return true;
}

class LibraryTabDataTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_temporary;
    QString m_directory;
    QString m_path;
    QSqlDatabase m_database;

    void addSource(const QString &path)
    {
        QSqlQuery query(m_database);
        QVERIFY(query.prepare("INSERT INTO sourceDirs (path, pattern) VALUES (?, 0)"));
        query.addBindValue(path);
        QVERIFY2(query.exec(), qPrintable(query.lastError().text()));
    }

    void addTrack(int id, const QString &path, const QString &songId = QStringLiteral("SC001"))
    {
        QSqlQuery query(m_database);
        QVERIFY(query.prepare("INSERT INTO dbSongs (songid, artist, title, discid, path) VALUES (?, 'Artist', ?, ?, ?)"));
        query.addBindValue(id);
        query.addBindValue(QStringLiteral("Song %1").arg(id));
        query.addBindValue(songId);
        query.addBindValue(path);
        QVERIFY2(query.exec(), qPrintable(query.lastError().text()));
    }

private slots:
    void init()
    {
        QVERIFY(m_temporary.isValid());
        m_directory = m_temporary.filePath(QString::fromLatin1(QTest::currentTestFunction()));
        m_path = m_directory + "/library.sqlite";
        m_database = QSqlDatabase::addDatabase("QSQLITE", "library-tab-data-fixture");
        const auto error = okj::openAndMigrateDatabase(m_database, m_path);
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }

    void cleanup()
    {
        m_database.close();
        m_database = {};
        QSqlDatabase::removeDatabase("library-tab-data-fixture");
    }

    void bulkChecksSeparateOfflineSourcesAndClearRepairedIssues()
    {
        const auto online = m_directory + "/Karaoke";
        const auto offline = m_directory + "/Karaoke_Offline";
        QVERIFY(QDir().mkpath(online));
        addSource(online);
        addSource(offline);
        const auto healthy = online + "/healthy.mp4";
        const auto damaged = online + "/damaged.zip";
        const auto missing = online + "/missing.mp4";
        const auto graphics = online + "/pair.cdg";
        const auto offlineTrack = offline + "/first.mp4";
        const auto offlinePeer = offline + "/second.mp4";
        // This sibling must never inherit the offline source's status by prefix alone.
        const auto unmatched = m_directory + "/Karaoke_Offline_Other/track.mp4";
        QVERIFY(writeMedia(healthy, "video"));
        QVERIFY(writeMedia(damaged, "invalid archive"));
        QVERIFY(writeMedia(graphics, "graphics"));
        addTrack(1, healthy);
        addTrack(2, damaged);
        addTrack(3, missing);
        addTrack(4, graphics);
        addTrack(5, offlineTrack);
        addTrack(6, offlinePeer);
        addTrack(7, online + "/dropped.mp4", "!!DROPPED!!");
        addTrack(8, unmatched);

        const std::atomic_bool cancelled{false};
        const auto initial = okj::readLibraryProblems(m_path, cancelled);
        QVERIFY2(initial.error.isEmpty(), qPrintable(initial.error));
        QVERIFY(initial.tracks.isEmpty());

        const auto first = okj::checkLibraryTracks(m_path, 0, {}, cancelled);
        QVERIFY2(first.error.isEmpty(), qPrintable(first.error));
        QVERIFY(!first.cancelled);
        QCOMPARE(first.checked, 5);
        QCOMPARE(first.checkedOfflineSources, 1);
        QCOMPARE(trackIds(first), (QList<int>{2, 3, 4, 8}));
        QCOMPARE(first.tracks.at(0).health.issue, LibraryTrackIssue::InvalidArchive);
        QCOMPARE(first.tracks.at(1).health.issue, LibraryTrackIssue::FileMissing);
        QCOMPARE(first.tracks.at(2).health.issue, LibraryTrackIssue::MissingAudio);
        QCOMPARE(first.tracks.at(3).health.issue, LibraryTrackIssue::FileMissing);
        for (const auto &track : first.tracks) {
            QVERIFY(track.health.checkedAt.isValid());
            QVERIFY(!track.health.flagged);
            QVERIFY(!track.health.excluded);
        }

        const auto individual = okj::checkLibraryTracks(m_path, 5, offlineTrack, cancelled);
        QVERIFY2(individual.error.isEmpty(), qPrintable(individual.error));
        QCOMPARE(individual.checked, 0);
        QCOMPARE(individual.checkedOfflineSources, 1);
        QCOMPARE(trackIds(individual), (QList<int>{2, 3, 4, 5, 8}));
        QCOMPARE(individual.tracks.at(3).health.issue, LibraryTrackIssue::SourceUnavailable);

        QVERIFY(writeKaraokeArchive(damaged));
        QVERIFY(writeMedia(missing, "video"));
        QVERIFY(writeMedia(online + "/pair.WAV", "audio"));
        QVERIFY(QDir().mkpath(offline));
        QVERIFY(writeMedia(offlineTrack, "video"));
        QVERIFY(writeMedia(offlinePeer, "video"));

        const auto repaired = okj::checkLibraryTracks(m_path, 0, {}, cancelled);
        QVERIFY2(repaired.error.isEmpty(), qPrintable(repaired.error));
        QCOMPARE(repaired.checked, 7);
        QCOMPARE(repaired.checkedOfflineSources, 0);
        QCOMPARE(trackIds(repaired), QList<int>{8});
        QCOMPARE(repaired.tracks.constFirst().health.issue, LibraryTrackIssue::FileMissing);
        QCOMPARE(trackIds(okj::readLibraryProblems(m_path, cancelled)), QList<int>{8});

        const auto repeated = okj::checkLibraryTracks(m_path, 0, {}, cancelled);
        QVERIFY2(repeated.error.isEmpty(), qPrintable(repeated.error));
        QCOMPARE(repeated.checked, 7);
        QCOMPARE(trackIds(repeated), QList<int>{8});
    }

    void excludesAndRestoresWithoutLosingSongIdOrPlaybackIssue()
    {
        const auto path = m_directory + "/known.mp4";
        QVERIFY(writeMedia(path, "video"));
        addTrack(1, path);
        const std::atomic_bool cancelled{false};
        QVERIFY(okj::markLibraryTrackBad(m_database, 1, path).isEmpty());
        QVERIFY(okj::saveLibraryTrackCheck(m_database, 1, path, LibraryTrackIssue::PlaybackFailed).isEmpty());
        const auto review = okj::checkLibraryTracks(m_path, 1, path, cancelled);
        QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
        QCOMPARE(review.checked, 1);
        QCOMPARE(trackIds(review), QList<int>{1});
        QCOMPARE(review.tracks.constFirst().songId, QString("SC001"));
        QVERIFY(review.tracks.constFirst().health.flagged);
        QVERIFY(review.tracks.constFirst().health.excluded);
        QCOMPARE(review.tracks.constFirst().health.issue, LibraryTrackIssue::PlaybackFailed);

        QVERIFY(okj::setLibraryTrackExcluded(m_database, 1, path, false).isEmpty());
        QVERIFY(okj::setLibraryTrackFlag(m_database, 1, path, false).isEmpty());
        const auto restored = okj::readLibraryProblems(m_path, cancelled);
        QVERIFY2(restored.error.isEmpty(), qPrintable(restored.error));
        QCOMPARE(trackIds(restored), QList<int>{1});
        QVERIFY(!restored.tracks.constFirst().health.flagged);
        QVERIFY(!restored.tracks.constFirst().health.excluded);
        QCOMPARE(restored.tracks.constFirst().songId, QString("SC001"));
        QCOMPARE(restored.tracks.constFirst().health.issue, LibraryTrackIssue::PlaybackFailed);

        QVERIFY(okj::saveLibraryTrackCheck(m_database, 1, path, LibraryTrackIssue::NotChecked).isEmpty());
        const auto cleared = okj::readLibraryProblems(m_path, cancelled);
        QVERIFY2(cleared.error.isEmpty(), qPrintable(cleared.error));
        QVERIFY(cleared.tracks.isEmpty());
    }

    void cancelledAndStaleChecksLeaveLibraryUnchanged()
    {
        const auto path = m_directory + "/missing.mp4";
        addTrack(1, path);
        std::atomic_bool cancelled{true};
        const auto skipped = okj::checkLibraryTracks(m_path, 0, {}, cancelled);
        QVERIFY2(skipped.error.isEmpty(), qPrintable(skipped.error));
        QVERIFY(skipped.cancelled);
        QCOMPARE(skipped.checked, 0);

        cancelled.store(false);
        const auto stale = okj::checkLibraryTracks(m_path, 1, m_directory + "/previous.mp4", cancelled);
        QVERIFY(!stale.error.isEmpty());
        QVERIFY(!stale.cancelled);
        QCOMPARE(stale.checked, 0);
        const auto review = okj::readLibraryProblems(m_path, cancelled);
        QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
        QVERIFY(review.tracks.isEmpty());
    }
};

} // namespace

QTEST_GUILESS_MAIN(LibraryTabDataTest)
#include "library_tab_data_test.moc"
