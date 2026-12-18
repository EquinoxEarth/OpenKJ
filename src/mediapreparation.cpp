#include "mediapreparation.h"
#include "localmediauri.h"
#include "mzarchive.h"
#include "okjutil.h"
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <algorithm>
#include <gst/gst.h>

bool karaokeLevelIsQuiet(const GstStructure *level)
{
    // Fading music can have isolated peaks well above its sustained level.
    // Check every channel before the output fader, retaining a peak limit for transients.
    const auto below = [level](const char *field, double limitDb) {
        const auto *value = gst_structure_get_value(level, field);
        const auto *channels = value ? static_cast<const GValueArray *>(g_value_get_boxed(value)) : nullptr;
        return channels && channels->n_values > 0 &&
            std::all_of(channels->values, channels->values + channels->n_values, [limitDb](const GValue &db) {
                return g_value_get_double(&db) <= limitDb;
            });
    };
    constexpr double quietRmsDb = -42.0;
    constexpr double maxPeakDb = -30.0;
    return below("rms", quietRmsDb) && below("peak", maxPeakDb);
}

enum class AudioProbe { Intro, Tail };

static std::optional<qint64> probeKaraokeAudio(const QString &audioFile, const std::atomic_bool &cancelled,
                                              AudioProbe probe)
{
    if (audioFile.isEmpty() || cancelled.load())
        return std::nullopt;

    GError *error = nullptr;
    auto *sink = gst_parse_bin_from_description(
        "audioconvert ! level interval=50000000 ! fakesink sync=false", TRUE, &error);
    if (error || !sink) {
        g_clear_error(&error);
        if (sink)
            gst_object_unref(sink);
        return std::nullopt;
    }
    auto *pipeline = gst_element_factory_make("playbin", nullptr);
    if (!pipeline) {
        gst_object_unref(sink);
        return std::nullopt;
    }

    gst_object_ref_sink(sink);
    constexpr guint playAudio = 1u << 1; // GST_PLAY_FLAG_AUDIO
    const auto uri = localMediaUri(audioFile);
    g_object_set(pipeline, "uri", uri.constData(), "flags", playAudio, "audio-sink", sink, nullptr);
    gst_object_unref(sink);
    auto *bus = gst_element_get_bus(pipeline);
    const auto cleanup = qScopeGuard([&] {
        gst_element_set_state(pipeline, GST_STATE_NULL);
        gst_object_unref(bus);
        gst_object_unref(pipeline);
    });

    const QDeadlineTimer deadline(probe == AudioProbe::Tail ? 750 : 1500);
    gint64 end = 0;
    if (gst_element_set_state(pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE)
        return std::nullopt;

    constexpr auto scanLimit = 30 * GST_SECOND;
    constexpr double audiblePeakDb = -55.0;
    auto previousStart = GST_CLOCK_TIME_NONE;
    auto previousEnd = GST_CLOCK_TIME_NONE;
    while (!cancelled.load() && !deadline.hasExpired()) {
        auto *message = gst_bus_timed_pop_filtered(bus, 20 * GST_MSECOND,
            static_cast<GstMessageType>(GST_MESSAGE_ELEMENT | GST_MESSAGE_ERROR | GST_MESSAGE_EOS));
        if (!message)
            continue;
        const auto release = qScopeGuard([&] { gst_message_unref(message); });
        if (probe == AudioProbe::Tail && GST_MESSAGE_TYPE(message) == GST_MESSAGE_EOS &&
            GST_CLOCK_TIME_IS_VALID(previousStart) && previousEnd >= previousStart + 2 * GST_SECOND &&
            (end <= 0 || previousEnd + 100 * GST_MSECOND >= guint64(end)))
            return previousStart / GST_MSECOND;
        if (GST_MESSAGE_TYPE(message) != GST_MESSAGE_ELEMENT)
            break;

        const auto *level = gst_message_get_structure(message);
        guint64 start, duration;
        if (!level || !gst_structure_has_name(level, "level") ||
            !gst_structure_get_uint64(level, "stream-time", &start) || !GST_CLOCK_TIME_IS_VALID(start) ||
            !gst_structure_get_uint64(level, "duration", &duration) || !GST_CLOCK_TIME_IS_VALID(duration))
            continue;
        if (probe == AudioProbe::Tail) {
            // MP3 streams without a duration header may not report a length
            // until several frames have been decoded. Retry during playback.
            if (end <= 0 && gst_element_query_duration(pipeline, GST_FORMAT_TIME, &end) && end > 0) {
                const auto target = end - 15 * gint64(GST_SECOND);
                if (target > 0 && start < guint64(target) &&
                    gst_element_seek_simple(pipeline, GST_FORMAT_TIME,
                        GstSeekFlags(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE), target)) {
                    previousStart = previousEnd = GST_CLOCK_TIME_NONE;
                    continue;
                }
            }
            if (!duration)
                continue;
            if (!karaokeLevelIsQuiet(level)) {
                previousStart = previousEnd = GST_CLOCK_TIME_NONE;
                continue;
            }
            if (!GST_CLOCK_TIME_IS_VALID(previousEnd) ||
                std::max(start, previousEnd) - std::min(start, previousEnd) > GST_MSECOND)
                previousStart = start;
            previousEnd = start + duration;
            continue;
        }
        if (start >= scanLimit || duration > scanLimit - start)
            break;

        const auto *peaks = gst_structure_get_value(level, "peak");
        const auto *channels = peaks ? static_cast<const GValueArray *>(g_value_get_boxed(peaks)) : nullptr;
        const bool audible = channels && channels->n_values > 0 && duration > 0 &&
            std::any_of(channels->values, channels->values + channels->n_values, [](const GValue &peak) {
                return g_value_get_double(&peak) > audiblePeakDb;
            });
        if (audible && GST_CLOCK_TIME_IS_VALID(previousEnd) &&
            std::max(start, previousEnd) - std::min(start, previousEnd) <= GST_MSECOND)
            return previousStart / GST_MSECOND;
        previousStart = audible ? start : GST_CLOCK_TIME_NONE;
        previousEnd = audible ? start + duration : GST_CLOCK_TIME_NONE;
    }
    return std::nullopt;
}

std::optional<qint64> findKaraokeAudioOnset(const QString &audioFile, const std::atomic_bool &cancelled)
{
    return probeKaraokeAudio(audioFile, cancelled, AudioProbe::Intro);
}

std::optional<qint64> findQuietKaraokeTail(const QString &audioFile, const std::atomic_bool &cancelled)
{
    return probeKaraokeAudio(audioFile, cancelled, AudioProbe::Tail);
}

PreparedKaraokeMedia prepareKaraokeZip(const QString &filename,
                                  const std::shared_ptr<std::atomic_bool> &cancelled)
{
    PreparedKaraokeMedia result;
    QElapsedTimer timer;
    timer.start();
    if (cancelled->load())
        return result;
    // Construction, archive access, and extraction all stay on this thread.
    result.sourceGainKey = okj::TrackGainKey::fromFile(filename);
    MzArchive archive(filename);
    if (!archive.checkCDG() || !archive.checkAudio()) {
        result.error = QStringLiteral("Zip file does not contain a valid karaoke track.  CDG or audio file missing or corrupt.");
        result.sourceFileError = true;
    } else if (!cancelled->load()) {
        result.directory = std::make_shared<QTemporaryDir>();
        if (!result.directory->isValid()) {
            result.error = QStringLiteral("Failed to create temporary directory.");
        } else {
            const auto audioName = "tmp" + archive.audioExtension();
            if (!archive.extractAudio(result.directory->path(), audioName, cancelled.get()))
                result.error = QStringLiteral("Failed to extract audio file.");
            else if (!cancelled->load() && !archive.extractCdg(result.directory->path(), "tmp.cdg", cancelled.get()))
                result.error = QStringLiteral("Failed to extract CDG file.");
            if (!cancelled->load() && result.error.isEmpty()) {
                result.audioFile = result.directory->filePath(audioName);
                result.cdgFile = result.directory->filePath("tmp.cdg");
                result.cdgLastDrawMs = cdgLastDrawPositionMs(result.cdgFile, cancelled.get());
            }
        }
    }
    if (cancelled->load() || !result.error.isEmpty()) {
        result.directory.reset();
        result.audioFile.clear();
        result.cdgFile.clear();
    }
    result.elapsedMs = timer.elapsed();
    return result;
}

namespace {
bool copyUntilCancelled(const QString &source, const QString &target, const std::atomic_bool &cancelled)
{
    QFile input(source), output(target);
    if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly))
        return false;
    while (!cancelled.load()) {
        char buffer[64 * 1024];
        const auto size = input.read(buffer, sizeof(buffer));
        if (size <= 0)
            return size == 0 && output.flush();
        if (output.write(buffer, size) != size)
            return false;
    }
    return false;
}
}

PreparedKaraokeMedia prepareKaraokePair(const QString &filename,
                                        const std::shared_ptr<std::atomic_bool> &cancelled, bool stageFiles)
{
    PreparedKaraokeMedia result;
    QElapsedTimer timer;
    timer.start();
    if (cancelled->load())
        return result;

    const QFileInfo cdg(filename);
    if (!cdg.isFile() || !cdg.isReadable()) {
        result.error = QStringLiteral("CDG file missing or unreadable.");
        result.sourceFileError = true;
    } else if (cdg.size() == 0) {
        result.error = QStringLiteral("CDG file contains no data.");
        result.sourceFileError = true;
    } else {
        const auto audioPath = findMatchingAudioFile(filename);
        const QFileInfo audio(audioPath);
        if (!audio.isFile() || !audio.isReadable()) {
            result.error = QStringLiteral("Audio file missing or unreadable.");
            result.sourceFileError = true;
        } else if (audio.size() == 0) {
            result.error = QStringLiteral("Audio file contains no data.");
            result.sourceFileError = true;
        } else if (!stageFiles) {
            result.cdgFile = filename;
            result.audioFile = audioPath;
        } else if (!cancelled->load()) {
            result.sourceGainKey = okj::TrackGainKey::fromFile(audioPath);
            result.directory = std::make_shared<QTemporaryDir>();
            if (!result.directory->isValid()) {
                result.error = QStringLiteral("Failed to create temporary directory.");
            } else {
                result.audioFile = result.directory->filePath("song." + audio.suffix());
                result.cdgFile = result.directory->filePath("song.cdg");
                if (!copyUntilCancelled(audioPath, result.audioFile, *cancelled) ||
                    !copyUntilCancelled(filename, result.cdgFile, *cancelled))
                    result.error = QStringLiteral("Failed to copy the CDG or its audio file.");
                else
                    result.cdgLastDrawMs = cdgLastDrawPositionMs(result.cdgFile, cancelled.get());
            }
        }
    }
    if (cancelled->load() || !result.error.isEmpty()) {
        result.directory.reset();
        result.audioFile.clear();
        result.cdgFile.clear();
    }
    result.elapsedMs = timer.elapsed();
    return result;
}

PreparedKaraokeMedia prepareKaraokeVideo(const QString &filename,
                                       const std::shared_ptr<std::atomic_bool> &cancelled)
{
    PreparedKaraokeMedia result;
    QElapsedTimer timer;
    timer.start();
    if (cancelled->load())
        return result;
    const QFileInfo video(filename);
    QFile source(video.absoluteFilePath());
    if (!video.isFile()) {
        result.error = QStringLiteral("Video file missing or unreadable.");
        result.sourceFileError = true;
    } else if (!source.open(QIODevice::ReadOnly)) {
        result.error = QStringLiteral("Unable to open video file: ") + source.errorString();
        result.sourceFileError = true;
    } else if (source.size() == 0) {
        result.error = QStringLiteral("Video file contains no data.");
        result.sourceFileError = true;
    } else if (!cancelled->load()) {
        result.audioFile = source.fileName();
    }
    result.elapsedMs = timer.elapsed();
    return result;
}

qint64 cdgLastDrawPositionMs(const QString &path, const std::atomic_bool *cancelled)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return -1;

    constexpr qint64 packetSize = 24;
    constexpr qint64 chunkPackets = 4096;
    qint64 end = file.size() / packetSize;
    while (end > 0 && (!cancelled || !cancelled->load())) {
        const qint64 start = qMax(qint64(0), end - chunkPackets);
        if (!file.seek(start * packetSize))
            return -1;
        const auto bytes = file.read((end - start) * packetSize);
        if (bytes.size() != (end - start) * packetSize)
            return -1;
        for (qint64 packet = end - start; packet > 0;) {
            const auto offset = --packet * packetSize;
            const int instruction = bytes[offset + 1] & 0x3f;
            // Canvas presets erase tiles and are often written at the very end.
            // Only tile and scroll commands mark the last lyric graphics.
            if ((bytes[offset] & 0x3f) == 9 &&
                (instruction == 6 || instruction == 38 || instruction == 20 || instruction == 24))
                return ((start + packet) * 10) / 3;
        }
        end = start;
    }
    return -1;
}
