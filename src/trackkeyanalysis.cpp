#include "trackkeyanalysis.h"

#include "localmediauri.h"
#include "mzarchive.h"
#include "okjutil.h"

#include <QDeadlineTimer>
#include <QFileInfo>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <cstring>
#include <limits>
#include <utility>

#include <gst/app/gstappsink.h>
#include <gst/audio/audio-format.h>
#include <keyfinder/keyfinder.h>

namespace {

using okj::TrackKeyResult;
using okj::TrackKeyStatus;

constexpr int sampleRate = 44100;
constexpr int decodeDeadlineMs = 15000;

bool appendSample(GstSample *sample, KeyFinder::KeyFinder &finder, KeyFinder::Workspace &workspace,
                  bool &hasAudio)
{
    auto *buffer = gst_sample_get_buffer(sample);
    GstMapInfo map{};
    if (!buffer || !gst_buffer_map(buffer, &map, GST_MAP_READ))
        return false;
    const auto unmap = qScopeGuard([&] { gst_buffer_unmap(buffer, &map); });
    const auto frames = map.size / sizeof(float);
    if (map.size % sizeof(float) || frames > std::numeric_limits<unsigned int>::max())
        return false;
    if (!frames)
        return true;

    KeyFinder::AudioData audio;
    audio.setFrameRate(sampleRate);
    audio.setChannels(1);
    const auto frameCount = static_cast<unsigned int>(frames);
    audio.addToFrameCount(frameCount);
    for (unsigned int index = 0; index < frameCount; ++index) {
        float value;
        std::memcpy(&value, map.data + static_cast<gsize>(index) * sizeof(value), sizeof(value));
        audio.setSample(index, value);
    }
    finder.progressiveChromagram(std::move(audio), workspace);
    hasAudio = true;
    return true;
}

TrackKeyResult decodeAudioFile(const QString &path, const std::atomic_bool &cancelled)
{
    if (cancelled.load())
        return {TrackKeyStatus::Cancelled, {}};
    auto *pipeline = gst_element_factory_make("playbin", nullptr);
    if (!pipeline)
        return {TrackKeyStatus::DecodeFailed, {}};
    const auto closePipeline = qScopeGuard([pipeline] {
        gst_element_set_state(pipeline, GST_STATE_NULL);
        gst_object_unref(pipeline);
    });

    const auto description = QByteArrayLiteral("audioconvert ! audioresample ! audio/x-raw,format="
        GST_AUDIO_NE(F32) ",layout=interleaved,channels=1,rate=") + QByteArray::number(sampleRate) +
        " ! appsink name=key-analysis sync=false max-buffers=8 wait-on-eos=true enable-last-sample=false";
    GError *error = nullptr;
    auto *sinkBin = gst_parse_bin_from_description(description.constData(), TRUE, &error);
    if (error || !sinkBin) {
        g_clear_error(&error);
        if (sinkBin)
            gst_object_unref(sinkBin);
        return {TrackKeyStatus::DecodeFailed, {}};
    }
    gst_object_ref_sink(sinkBin);
    const auto releaseBin = qScopeGuard([sinkBin] { gst_object_unref(sinkBin); });
    auto *sink = gst_bin_get_by_name(GST_BIN(sinkBin), "key-analysis");
    if (!sink)
        return {TrackKeyStatus::DecodeFailed, {}};
    const auto releaseSink = qScopeGuard([sink] { gst_object_unref(sink); });

    // Select the backing audio stream without creating a video output or
    // running the live karaoke playback effects.
    constexpr guint playAudio = 1u << 1; // GST_PLAY_FLAG_AUDIO
    const auto uri = localMediaUri(path);
    g_object_set(pipeline, "uri", uri.constData(), "flags", playAudio, "audio-sink", sinkBin, nullptr);
    auto *bus = gst_element_get_bus(pipeline);
    const auto releaseBus = qScopeGuard([bus] { gst_object_unref(bus); });
    QDeadlineTimer deadline(decodeDeadlineMs);
    if (gst_element_set_state(pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE)
        return {TrackKeyStatus::DecodeFailed, {}};

    KeyFinder::KeyFinder finder;
    KeyFinder::Workspace workspace;
    bool hasAudio = false;
    bool complete = false;
    constexpr auto messages = static_cast<GstMessageType>(GST_MESSAGE_ERROR | GST_MESSAGE_EOS);
    while (!cancelled.load() && !deadline.hasExpired()) {
        auto *sample = gst_app_sink_try_pull_sample(GST_APP_SINK(sink), 40 * GST_MSECOND);
        const GstClockTime busTimeout = sample ? 0 : 10 * GST_MSECOND;
        if (sample) {
            const auto releaseSample = qScopeGuard([sample] { gst_sample_unref(sample); });
            if (!cancelled.load() && !appendSample(sample, finder, workspace, hasAudio))
                return {TrackKeyStatus::DecodeFailed, {}};
        }

        // Pulling may return immediately before the sink starts or after EOS.
        // Wait briefly on the bus in either case instead of polling in a loop.
        if (auto *message = gst_bus_timed_pop_filtered(bus, busTimeout, messages)) {
            complete = GST_MESSAGE_TYPE(message) == GST_MESSAGE_EOS;
            gst_message_unref(message);
            break;
        }
    }
    if (cancelled.load())
        return {TrackKeyStatus::Cancelled, {}};
    if (deadline.hasExpired())
        return {TrackKeyStatus::TimedOut, {}};
    if (!complete || !hasAudio)
        return {TrackKeyStatus::DecodeFailed, {}};

    // Appsink waits for its queued samples to be pulled before EOS.
    finder.finalChromagram(workspace);
    const auto key = finder.keyOfChromagram(workspace);
    if (cancelled.load())
        return {TrackKeyStatus::Cancelled, {}};
    if (deadline.hasExpired())
        return {TrackKeyStatus::TimedOut, {}};
    if (key == KeyFinder::SILENCE)
        return {TrackKeyStatus::NoKey, {}};

    // KeyFinder's values start at A major and alternate major/minor.
    const int value = static_cast<int>(key);
    return {TrackKeyStatus::Estimated, okj::MusicalKey{(value / 2 + 9) % 12, value % 2 == 1}};
}

bool isReadableFile(const QFileInfo &info)
{
    return info.isFile() && info.isReadable();
}

} // namespace

QString okj::resolveTrackKeySource(const QString &path)
{
    const QFileInfo source(path);
    if (path.isEmpty() || !isReadableFile(source))
        return {};
    if (!path.endsWith(".cdg", Qt::CaseInsensitive))
        return source.absoluteFilePath();

    const QFileInfo companion(findMatchingAudioFile(path));
    return isReadableFile(companion) ? companion.absoluteFilePath() : QString{};
}

TrackKeyResult okj::analyzeTrackKeyAudio(const QString &sourcePath, const std::atomic_bool &cancelled)
{
    if (cancelled.load())
        return {TrackKeyStatus::Cancelled, {}};
    if (sourcePath.isEmpty() || !isReadableFile(QFileInfo(sourcePath)))
        return {TrackKeyStatus::Unavailable, {}};

    try {
        if (!sourcePath.endsWith(".zip", Qt::CaseInsensitive))
            return decodeAudioFile(sourcePath, cancelled);

        MzArchive archive(sourcePath);
        QTemporaryDir directory;
        if (archive.isValidKaraokeFile(false, &cancelled) && directory.isValid()) {
            const auto audio = "audio" + archive.audioExtension();
            if (archive.extractAudio(directory.path(), audio, &cancelled, false))
                return decodeAudioFile(directory.filePath(audio), cancelled);
        }
    } catch (const KeyFinder::Exception &) {
        // The estimator rejects malformed PCM such as non-finite samples.
        // Report that as an analysis failure without exposing library errors.
    }
    return {cancelled.load() ? TrackKeyStatus::Cancelled : TrackKeyStatus::DecodeFailed, {}};
}
