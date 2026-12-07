#include "trackkeyestimator.h"
#include "zipfilepath.h"

#include <QDataStream>
#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <gst/gst.h>
#include <numbers>
#include <utility>
#include <zip.h>

namespace {

using okj::TrackKeyStatus;
constexpr int sampleRate = 22050;
constexpr int progressionSeconds = 8;
using Chord = std::array<int, 4>;
constexpr std::array<Chord, progressionSeconds> majorProgression{
    Chord{36, 60, 64, 67}, Chord{36, 60, 64, 67}, Chord{41, 60, 65, 69}, Chord{43, 59, 62, 67},
    Chord{36, 60, 64, 67}, Chord{41, 60, 65, 69}, Chord{43, 59, 62, 67}, Chord{36, 60, 64, 67},
};
constexpr std::array<Chord, progressionSeconds> minorProgression{
    Chord{36, 60, 63, 67}, Chord{36, 60, 63, 67}, Chord{41, 60, 65, 68}, Chord{43, 59, 62, 67},
    Chord{36, 60, 63, 67}, Chord{44, 60, 63, 68}, Chord{43, 59, 62, 67}, Chord{36, 60, 63, 67},
};

bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

bool writeWave(const QString &path, int pitchClass, bool minor = false, int loops = 1)
{
    QByteArray progression;
    QDataStream samples(&progression, QIODevice::WriteOnly);
    samples.setByteOrder(QDataStream::LittleEndian);
    if (pitchClass < 0) {
        progression.fill('\0', progressionSeconds * sampleRate * sizeof(qint16));
    } else {
        for (const auto &chord : minor ? minorProgression : majorProgression) {
            std::array<double, 4> increment;
            for (size_t voice = 0; voice < chord.size(); ++voice) {
                const auto frequency = 440.0 * std::exp2((chord[voice] + pitchClass - 69.0) / 12.0);
                increment[voice] = 2.0 * std::numbers::pi * frequency / sampleRate;
            }

            for (int frame = 0; frame < sampleRate; ++frame) {
                double value = 0;
                for (size_t voice = 0; voice < chord.size(); ++voice) {
                    const double phase = increment[voice] * frame;
                    const double weight = voice == 0 ? 0.26 : 0.14;
                    value += weight * (std::sin(phase) + 0.16 * std::sin(2.0 * phase) + 0.06 * std::sin(3.0 * phase));
                }
                // Fade at the chord boundaries to keep clicks out of the test signal.
                const auto distance = std::min(frame, sampleRate - frame - 1);
                const double envelope = std::min(1.0, double(distance) / (sampleRate / 50));
                samples << qint16(value * envelope * 30000.0);
            }
        }
    }
    if (samples.status() != QDataStream::Ok)
        return false;

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const auto dataSize = quint32(progression.size() * loops);
    QDataStream header(&file);
    header.setByteOrder(QDataStream::LittleEndian);
    header.writeRawData("RIFF", 4);
    header << quint32(36 + dataSize);
    header.writeRawData("WAVEfmt ", 8);
    header << quint32(16) << quint16(1) << quint16(1) << quint32(sampleRate)
           << quint32(sampleRate * sizeof(qint16)) << quint16(sizeof(qint16)) << quint16(16);
    header.writeRawData("data", 4);
    header << dataSize;
    if (header.status() != QDataStream::Ok)
        return false;
    for (int loop = 0; loop < loops; ++loop) {
        if (file.write(progression) != progression.size())
            return false;
    }
    return file.flush();
}

bool writeKaraokeArchive(const QString &archivePath, const QString &audioPath, const QString &cdgPath)
{
    auto *archive = zip_open(okj::zipFilePath(archivePath).constData(), ZIP_CREATE | ZIP_TRUNCATE, nullptr);
    if (!archive)
        return false;
    auto discard = qScopeGuard([archive] { zip_discard(archive); });
    for (const auto &[name, path] : {std::pair{"track.wav", audioPath}, std::pair{"track.cdg", cdgPath}}) {
        auto *source = zip_source_file(archive, okj::zipFilePath(path).constData(), 0, 0);
        if (!source)
            return false;
        if (zip_file_add(archive, name, source, 0) < 0) {
            zip_source_free(source);
            return false;
        }
    }
    if (zip_close(archive) != 0)
        return false;
    discard.dismiss();
    return true;
}

bool setModifiedTime(const QString &path, const QDateTime &modifiedTime)
{
    QFile file(path);
    return file.open(QIODevice::ReadWrite) && file.setFileTime(modifiedTime, QFileDevice::FileModificationTime);
}

void compareKey(const okj::TrackKeyResult &result, int pitchClass, bool minor)
{
    QCOMPARE(result.status, TrackKeyStatus::Estimated);
    QVERIFY(result.key.has_value());
    QCOMPARE(result.key->pitchClass, pitchClass);
    QCOMPARE(result.key->minor, minor);
}

class TrackKeyTest : public QObject
{
    Q_OBJECT

    const std::atomic_bool m_keepGoing{false};

private slots:
    void initTestCase()
    {
        GError *error = nullptr;
        const bool initialized = gst_init_check(nullptr, nullptr, &error);
        const auto detail = error ? QByteArray(error->message) : QByteArray();
        g_clear_error(&error);
        QVERIFY2(initialized, detail.constData());
    }

    void estimateKnownKey_data()
    {
        QTest::addColumn<int>("pitchClass");
        QTest::addColumn<bool>("minor");
        QTest::addColumn<QString>("suffix");
        QTest::newRow("C major, audio") << 0 << false << QString("wav");
        QTest::newRow("A minor, loose CD+G") << 9 << true << QString("cdg");
        QTest::newRow("F sharp major, karaoke ZIP") << 6 << false << QString("zip");
    }

    void estimateKnownKey()
    {
        QFETCH(int, pitchClass);
        QFETCH(bool, minor);
        QFETCH(QString, suffix);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto audio = directory.filePath(QStringLiteral("Backing track café #1.wav"));
        const auto cdg = directory.filePath(QStringLiteral("Backing track café #1.cdg"));
        const auto track = directory.filePath(QStringLiteral("Backing track café #1.") + suffix);
        QVERIFY(writeWave(audio, pitchClass, minor));
        if (suffix != "wav")
            QVERIFY(writeFile(cdg, QByteArray(7200, '\0')));
        if (suffix == "zip")
            QVERIFY(writeKaraokeArchive(track, audio, cdg));

        compareKey(okj::estimateTrackKey(directory.filePath("library.sqlite"), track, m_keepGoing),
                   pitchClass, minor);
    }

    void cacheTracksTheAudioCompanion()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto library = directory.filePath("library.sqlite");
        const auto cdg = directory.filePath("pair.cdg");
        const auto audio = directory.filePath("pair.wav");
        const auto modified = QDateTime::currentDateTimeUtc().addSecs(-60);
        QVERIFY(writeFile(cdg, QByteArray(7200, '\0')));
        QVERIFY(writeWave(audio, 0));
        QVERIFY(setModifiedTime(audio, modified));
        const auto storedTime = QFileInfo(audio).lastModified();
        const auto storedSize = QFileInfo(audio).size();
        compareKey(okj::estimateTrackKey(library, cdg, m_keepGoing), 0, false);

        // Deliberately preserve the fingerprint to verify that a second lookup reads the saved estimate.
        QVERIFY(writeWave(audio, 9, true));
        QVERIFY(setModifiedTime(audio, modified));
        QCOMPARE(QFileInfo(audio).size(), storedSize);
        QCOMPARE(QFileInfo(audio).lastModified(), storedTime);
        compareKey(okj::estimateTrackKey(library, audio, m_keepGoing), 0, false);

        QVERIFY(setModifiedTime(audio, modified.addSecs(2)));
        compareKey(okj::estimateTrackKey(library, cdg, m_keepGoing), 9, true);
        QVERIFY(QFile::remove(audio));
        QCOMPARE(okj::estimateTrackKey(library, cdg, m_keepGoing).status, TrackKeyStatus::Unavailable);
    }

    void reportsSilenceUnreadableAudioAndCancellation()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto library = directory.filePath("library.sqlite");
        const auto silent = directory.filePath("silent.wav");
        const auto damaged = directory.filePath("damaged.wav");
        QVERIFY(writeWave(silent, -1));
        QVERIFY(writeFile(damaged, "invalid audio"));
        const auto silence = okj::estimateTrackKey(library, silent, m_keepGoing);
        QCOMPARE(silence.status, TrackKeyStatus::NoKey);
        QVERIFY(!silence.key.has_value());
        QCOMPARE(okj::estimateTrackKey(library, damaged, m_keepGoing).status, TrackKeyStatus::DecodeFailed);
        QCOMPARE(okj::estimateTrackKey(library, directory.filePath("missing.wav"), m_keepGoing).status,
                 TrackKeyStatus::Unavailable);

        const std::atomic_bool cancelled{true};
        const auto result = okj::estimateTrackKey(library, silent, cancelled);
        QCOMPARE(result.status, TrackKeyStatus::Cancelled);
        QVERIFY(!result.key.has_value());
    }

    void measureFourMinuteTrack()
    {
        const bool measureSynthetic = qEnvironmentVariableIsSet("OPENKJ_MEASURE_TRACK_KEY");
        const auto mp4 = qEnvironmentVariable("OPENKJ_MEASURE_TRACK_KEY_MP4");
        if (!measureSynthetic && mp4.isEmpty())
            QSKIP("Set OPENKJ_MEASURE_TRACK_KEY for synthetic timing or OPENKJ_MEASURE_TRACK_KEY_MP4 to an MP4 path.");

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto library = directory.filePath("library.sqlite");
        const auto measure = [&](const char *label, const QString &track) {
            QElapsedTimer timer;
            timer.start();
            const auto result = okj::estimateTrackKey(library, track, m_keepGoing);
            qInfo().noquote() << label << timer.nsecsElapsed() / 1e6 << "ms";
            return result;
        };
        if (measureSynthetic) {
            const auto audio = directory.filePath("track.wav");
            const auto cdg = directory.filePath("track.cdg");
            const auto archive = directory.filePath("track.zip");
            QVERIFY(writeWave(audio, 0, false, 240 / progressionSeconds));
            QVERIFY(writeFile(cdg, QByteArray(7200, '\0')));
            QVERIFY(writeKaraokeArchive(archive, audio, cdg));
            compareKey(measure("Loose CD+G, first estimate", cdg), 0, false);
            compareKey(measure("Loose CD+G, cached estimate", cdg), 0, false);
            compareKey(measure("Karaoke ZIP, first estimate", archive), 0, false);
            compareKey(measure("Karaoke ZIP, cached estimate", archive), 0, false);
        }
        if (!mp4.isEmpty()) {
            const auto result = measure("MP4, first estimate", mp4);
            QCOMPARE(result.status, TrackKeyStatus::Estimated);
            QVERIFY(result.key.has_value());
            qInfo() << "MP4 key: pitch class" << result.key->pitchClass
                    << (result.key->minor ? "minor" : "major") << "(C = 0)";
            compareKey(measure("MP4, cached estimate", mp4), result.key->pitchClass, result.key->minor);
        }
    }
};

}

QTEST_GUILESS_MAIN(TrackKeyTest)
#include "track_key_test.moc"
