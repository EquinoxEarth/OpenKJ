#include "mediapreparation.h"
#include "mediabackend.h"
#include "audionormalization.h"
#include <QSqlDatabase>
#include "mzarchive.h"
#include "localmediauri.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMutexLocker>
#include <QScopedValueRollback>
#include <math.h>
#include <algorithm>
#include <cmath>
#include <utility>
#include <QtConcurrent/QtConcurrentRun>

// MediaBackend constructor & methods
MediaBackend::MediaBackend(QObject *parent, QString objectName, MediaType type)
    : QObject(parent), m_objName(objectName), m_type(type)
{
    m_cdgScalePool.setMaxThreadCount(1);
    connect(&m_cdgScaleWatcher, &QFutureWatcherBase::finished, this, [this] {
        presentVideoFrame(m_cdgScaleWatcher.future().takeResult(), m_scalingGeneration);
    });

    m_loggingPrefix = "[" + objectName.toStdString() + "]";
    m_logger = spdlog::get("logger");
    if (!m_logger) {
        m_logger = spdlog::default_logger();
    }

    m_logger->info("{} Initializing GStreamer media backend", m_loggingPrefix);

    if (!gst_is_initialized()) {
        QElapsedTimer initializationTimer;
        initializationTimer.start();
        gst_init(nullptr, nullptr);
        m_logger->info("{} GStreamer initialization completed in {} ms", m_loggingPrefix,
                       initializationTimer.elapsed());
    }

    setupPipeline();
    m_normalizeAudio = (m_type == Karaoke && m_settings.normalizeKaraokeAudio()) ||
                       (m_type == BackgroundMusic && m_settings.normalizeBreakMusicAudio());

    // Set up AudioFader
    m_fader = new AudioFader(this);
    m_fader->setObjName(objectName);
    connect(m_fader, &AudioFader::volumeChanged, this, &MediaBackend::applyOutputGain);
    m_normalizationRamp.setDuration(500);
    connect(&m_normalizationRamp, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_normalizationGain = value.toDouble();
        applyOutputGain(m_fader->volume());
    });
    connect(m_fader, &AudioFader::fadeComplete, this, [this]() {
        if (m_stopAfterFade && m_fader->state() == AudioFader::FadedOut) {
            rawStop();
        }
    });
    connect(&m_crossfadeRamp, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_crossfadeGain = value.toDouble();
        applyOutputGain(m_fader->volume());
    });
    connect(&m_crossfadeRamp, &QVariantAnimation::finished, this, [this] { finishCrossfade(); });

    connect(&m_cdgStateWatcher, &QFutureWatcher<CdgStateResult>::finished, this, [this] {
        m_cdgStateBusy = false;
        const auto result = m_cdgStateWatcher.result();
        m_logger->info("{} CDG state request {}: {}ms, cancelled={}", m_loggingPrefix,
                       gst_element_state_get_name(result.target), result.elapsedMs, result.cancelled);
        const bool cancelled = result.cancelled || result.revision != m_cdgStateRevision->load();
        if (cancelled && !result.cancelled) {
            // Stop may arrive after the worker returned but before this slot.
            // Finish native cleanup asynchronously before replaying controls.
            requestCdgState(GST_STATE_NULL);
            return;
        }
        if (!cancelled) {
            if (result.audio == GST_STATE_CHANGE_FAILURE || result.cdg == GST_STATE_CHANGE_FAILURE) {
                failPlayback(tr("Unable to change synchronized CDG playback state"));
            } else if (result.target == GST_STATE_PLAYING) {
                m_cdgStartPending = false;
                m_logger->info("{} Coordinated CDG start: preroll={}ms, runningTime={}ms, shared base time",
                               m_loggingPrefix, m_cdgStartTimer.elapsed(), m_cdgRunningTime / GST_MSECOND);
            }
        }
        if (std::exchange(m_stopCompletionPending, false))
            emit stopCompleted();
        auto controls = std::move(m_deferredControls);
        m_deferredControls.clear();
        for (auto &control : controls)
            control();
    });

    // Set up CDG tempo timer for synchronizing CDG graphics with audio playback
    m_cdgTempoTimer.setSingleShot(true);
    m_cdgTempoTimer.setInterval(250);

    connect(&m_cdgTempoTimer, &QTimer::timeout, this, [this]() {
        if (m_cdgStateBusy) {
            m_cdgTempoTimer.start();
            return;
        }
        if (!m_cdgPipeline)
            return;

        gint64 cdgPosition = GST_CLOCK_TIME_NONE;

        if (gst_element_query_position(
                m_cdgPipeline,
                GST_FORMAT_TIME,
                &cdgPosition) &&
            GST_CLOCK_TIME_IS_VALID(cdgPosition)) {

            seekCdg(cdgPosition / GST_MSECOND);
        }
    });

    // Set up video tempo timer for synchronizing video playback with audio playback
    m_videoTempoTimer.setSingleShot(true);
    m_videoTempoTimer.setInterval(250);

    connect(
        &m_videoTempoTimer,
        &QTimer::timeout,
        this,
        [this]() {
            if (!m_rateControlledVideo || !m_pipeline)
                return;

            if (m_state != PlayingState &&
                m_state != PausedState)
                return;

            const double requestedRate =
                static_cast<double>(m_tempoPercent) / 100.0;

            // Do not issue another flushing seek if the
            // requested rate is already applied.
            if (std::abs(requestedRate - m_appliedVideoRate) < 0.0001)
                return;

            seekVideoRate(position());
        }
    );

    // Apply saved settings on startup
    if (m_type == Karaoke) {
        setAudioOutputDevice(m_settings.audioOutputDevice());
    } else if (m_type == BackgroundMusic) {
        setAudioOutputDevice(m_settings.effectiveAudioOutputDeviceBm());
    } else if (m_type != VideoPreview) {
        setAudioOutputDevice("Default");
    }

    connect(&m_eventTimer, &QTimer::timeout, this, &MediaBackend::eventTimer_timeout);
    m_eventTimer.start(100);
}

MediaBackend::~MediaBackend() {
    m_eventTimer.stop();
    ++*m_cdgStateRevision;
    // Streaming callbacks refer to this backend until the worker puts both
    // pipelines in NULL. Destruction is the only place that joins the task.
    if (m_cdgStateBusy) {
        m_cdgStateWatcher.waitForFinished();
        m_cdgStateBusy = false;
    }
    rawStop();

    destroyCdgPipeline();

    if (m_pipeline) {
        gst_element_set_state(m_pipeline, GST_STATE_NULL);
        gst_object_unref(m_pipeline);
        m_pipeline = nullptr;
    }

    if (m_sharedClock) {
        gst_object_unref(m_sharedClock);
        m_sharedClock = nullptr;
    }   
    m_tempDir.reset();
}

void MediaBackend::setupPipeline() {
    m_pipeline = gst_element_factory_make("playbin", nullptr);
    if (!m_pipeline) {
        m_logger->error("{} Failed to create playbin", m_loggingPrefix);
        return;
    }

    // Use one clock for the audio and CDG pipelines.
    if (!m_sharedClock)
        m_sharedClock = gst_system_clock_obtain();

    gst_pipeline_use_clock(
        GST_PIPELINE(m_pipeline),
        m_sharedClock
    );

    if (m_type == VideoPreview) {
        m_activeOutputDevice.clear();
        m_requestedOutputDevice.clear();
        m_muted = true;
        // Even a silent CD+G preview needs a clocked audio stream.
        auto *sink = gst_element_factory_make("fakesink", nullptr);
        if (sink) {
            gst_object_ref_sink(sink);
            g_object_set(sink, "sync", TRUE, nullptr);
            g_object_set(m_pipeline, "audio-sink", sink, nullptr);
            gst_object_unref(sink);
        }
        g_object_set(m_pipeline, "mute", TRUE, nullptr);
        return;
    }

    // Audio bin
    m_audioBin = gst_bin_new("audio_sink_bin");
    
    m_pitch = gst_element_factory_make("pitch", "pitch");
    // Create a scaletempo element for MP4 file tempo adjustment
    m_scaleTempo = gst_element_factory_make(
        "scaletempo", "scale_tempo"
    );
    m_eq = gst_element_factory_make("equalizer-10bands", "eq");
    m_panorama = gst_element_factory_make("audiopanorama", "panorama");
    m_volumeElement = gst_element_factory_make("volume", "vol");
    // The DSP chain uses floating-point audio at the source rate. Native
    // outputs may require a different format/rate (e.g. Windows shared audio).
    auto *outputConvert = gst_element_factory_make("audioconvert", "output_convert");
    auto *outputResample = gst_element_factory_make("audioresample", "output_resample");
    m_audioSink = gst_element_factory_make("autoaudiosink", "audio_sink");

    if (m_audioBin && m_pitch && m_scaleTempo && m_eq && m_panorama &&
        m_volumeElement && outputConvert && outputResample && m_audioSink) {
        gst_bin_add_many(GST_BIN(m_audioBin), m_pitch, m_scaleTempo, m_eq, m_panorama,
                         m_volumeElement, outputConvert, outputResample, m_audioSink, nullptr);

        if (m_type == Karaoke) {
            m_karaokeLevel = gst_element_factory_make("level", nullptr);
            if (m_karaokeLevel) {
                g_object_set(m_karaokeLevel, "post-messages", FALSE, nullptr);
                gst_bin_add(GST_BIN(m_audioBin), m_karaokeLevel);

                // SoundTouch creates new buffers without forwarding DISCONT.
                // Give the meter a fresh timestamp at the start of each segment.
                auto *pad = gst_element_get_static_pad(m_karaokeLevel, "sink");
                gst_pad_add_probe(pad, GstPadProbeType(GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM | GST_PAD_PROBE_TYPE_BUFFER),
                    +[](GstPad *, GstPadProbeInfo *info, gpointer data) {
                        auto &newSegment = *static_cast<bool *>(data);
                        if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM) {
                            if (GST_EVENT_TYPE(gst_pad_probe_info_get_event(info)) == GST_EVENT_SEGMENT)
                                newSegment = true;
                        } else if (std::exchange(newSegment, false)) {
                            auto *buffer = gst_buffer_make_writable(gst_pad_probe_info_get_buffer(info));
                            GST_BUFFER_FLAG_SET(buffer, GST_BUFFER_FLAG_DISCONT);
                            GST_PAD_PROBE_INFO_DATA(info) = buffer;
                        }
                        return GST_PAD_PROBE_OK;
                    }, new bool(false), +[](gpointer data) { delete static_cast<bool *>(data); });
                gst_object_unref(pad);
            } else {
                m_logger->warn("{} Audio level meter unavailable for CD+G silence detection", m_loggingPrefix);
            }
        }

        auto *outputStage = outputConvert;
        if (m_type == Karaoke || m_type == BackgroundMusic) {
            // Downmix after the recording tap. The output converter can send
            // the resulting mono signal to both channels of a stereo device.
            outputStage = gst_element_factory_make("audioconvert", "mono_convert");
            m_downmixFilter = gst_element_factory_make("capsfilter", "downmix_caps");
            if (!outputStage || !m_downmixFilter) {
                gst_clear_object(&outputStage);
                gst_clear_object(&m_downmixFilter);
                m_logger->error("{} Failed to create downmix elements", m_loggingPrefix);
                return;
            }
            gst_bin_add_many(GST_BIN(m_audioBin), outputStage, m_downmixFilter, nullptr);
            if (!gst_element_link_many(outputStage, m_downmixFilter, outputConvert, nullptr)) {
                m_logger->error("{} Failed to link mono converter", m_loggingPrefix);
                m_downmixFilter = nullptr;
                return;
            }
        }
        const bool meterLinked = m_karaokeLevel ? gst_element_link_many(m_scaleTempo, m_karaokeLevel, m_eq, nullptr)
                                               : gst_element_link(m_scaleTempo, m_eq);
        if (!gst_element_link(m_pitch, m_scaleTempo) || !meterLinked ||
            !gst_element_link_many(m_eq, m_panorama, m_volumeElement, outputStage, nullptr) ||
            !gst_element_link_many(outputConvert, outputResample, m_audioSink, nullptr)) {
            m_logger->error("{} Failed to link audio output elements", m_loggingPrefix);
            return;
        }

        GstPad *pad = gst_element_get_static_pad(m_pitch, "sink");
        gst_element_add_pad(m_audioBin, gst_ghost_pad_new("sink", pad));
        gst_object_unref(pad);
        
        g_object_set(G_OBJECT(m_pipeline), "audio-sink", m_audioBin, nullptr);
    } else {
        m_logger->error("{} Failed to create audio elements", m_loggingPrefix);
    }
}

void MediaBackend::applyDownmix()
{
    if (!m_downmixFilter)
        return;
    const bool enabled = m_type == Karaoke ? m_settings.audioDownmix() : m_settings.audioDownmixBm();
    if (enabled == m_downmixEnabled)
        return;

    // Called only after stopping for new media, before GStreamer negotiates audio.
    auto *caps = enabled ? gst_caps_new_simple("audio/x-raw", "channels", G_TYPE_INT, 1, nullptr)
                         : gst_caps_new_any();
    g_object_set(m_downmixFilter, "caps", caps, nullptr);
    gst_caps_unref(caps);
    m_downmixEnabled = enabled;
}

bool MediaBackend::setupCdgPipeline(const QString &cdgPath)
{
    destroyCdgPipeline();

    if (cdgPath.isEmpty())
        return false;

    GError *error = nullptr;

    GstElement *pipeline = gst_parse_launch(
        "filesrc name=cdg_source ! "
        "cdgparse ! cdgdec ! videoconvert ! "
        "video/x-raw,format=RGB ! "
        "appsink name=cdg_sink "
        "sync=true max-buffers=2 drop=true",
        &error
    );

    if (error) {
        m_logger->error(
            "{} CDG pipeline error: {}",
            m_loggingPrefix,
            error->message
        );
        g_error_free(error);
        error = nullptr;
    }

    if (!pipeline)
        return false;

    GstElement *source = gst_bin_get_by_name(
        GST_BIN(pipeline), "cdg_source"
    );

    GstElement *sink = gst_bin_get_by_name(
        GST_BIN(pipeline), "cdg_sink"
    );

    if (!source || !sink) {
        m_logger->error(
            "{} Missing CDG source or appsink",
            m_loggingPrefix
        );

        if (source) gst_object_unref(source);
        if (sink) gst_object_unref(sink);

        gst_element_set_state(pipeline, GST_STATE_NULL);
        gst_object_unref(pipeline);
        return false;
    }

    QByteArray pathBytes = QFile::encodeName(cdgPath);

    g_object_set(
        G_OBJECT(source),
        "location",
        pathBytes.constData(),
        nullptr
    );

    GstAppSinkCallbacks callbacks{};
    callbacks.new_sample = &MediaBackend::onNewVideoSample;

    gst_app_sink_set_callbacks(
        GST_APP_SINK(sink),
        &callbacks,
        new VideoCallbackContext{this, std::make_shared<std::atomic_bool>(true)},
        +[](gpointer data) { delete static_cast<VideoCallbackContext *>(data); }
    );

    gst_object_unref(source);
    gst_object_unref(sink);
    
    // Use the same clock for the CDG pipeline as the main audio pipeline.
    if (m_sharedClock) {
        gst_pipeline_use_clock(
            GST_PIPELINE(pipeline),
            m_sharedClock
        );
    }
    // Store the CDG pipeline for later use.
    m_cdgPipeline = pipeline;

    m_logger->info(
        "{} Created separate CDG pipeline: {}",
        m_loggingPrefix,
        cdgPath.toStdString()
    );

    return true;
}

bool MediaBackend::seekCdg(qint64 positionMs)
{
    if (!m_cdgPipeline || positionMs < 0)
        return false;

    const double rate = m_tempoPercent / 100.0;

    if (rate <= 0.0)
        return false;

    const gboolean success = gst_element_seek(
        m_cdgPipeline,
        rate,
        GST_FORMAT_TIME,
        static_cast<GstSeekFlags>(
            GST_SEEK_FLAG_FLUSH |
            GST_SEEK_FLAG_ACCURATE
        ),
        GST_SEEK_TYPE_SET,
        static_cast<gint64>(positionMs) * GST_MSECOND,
        GST_SEEK_TYPE_NONE,
        GST_CLOCK_TIME_NONE
    );

    invalidateVideoFrames(false);

    if (!success) {
        m_logger->warn(
            "{} CDG seek/rate change failed: {} ms at {}%",
            m_loggingPrefix,
            positionMs,
            m_tempoPercent
        );
    }

    return success;
}

void MediaBackend::destroyCdgPipeline()
{
    if (!m_cdgPipeline)
        return;

    gst_element_set_state(m_cdgPipeline, GST_STATE_NULL);
    gst_object_unref(m_cdgPipeline);
    m_cdgPipeline = nullptr;
}

void MediaBackend::handleBusMessage(GstMessage *msg) {
    switch (GST_MESSAGE_TYPE(msg)) {
        case GST_MESSAGE_ELEMENT:
            if (m_karaokeLevel && GST_MESSAGE_SRC(msg) == GST_OBJECT(m_karaokeLevel) &&
                m_silenceDetect && (m_cdgLastDrawPosMs >= 0 || m_verifiedTailMs) && m_seekPhase == SeekPhase::Idle)
                readKaraokeLevel(gst_message_get_structure(msg));
            break;
        case GST_MESSAGE_EOS:
            m_logger->info("{} End of stream", m_loggingPrefix);
            finishCrossfade();
            m_state = EndOfMediaState;
            emit stateChanged(m_state);
            break;
        case GST_MESSAGE_ERROR: {
            GError *err = nullptr;
            gchar *debug_info = nullptr;
            gst_message_parse_error(msg, &err, &debug_info);
            m_logger->error("{} Error received from element {}: {}", m_loggingPrefix, GST_OBJECT_NAME(msg->src), err->message);
            m_logger->error("{} Debug info: {}", m_loggingPrefix, debug_info ? debug_info : "none");
            const auto message = QString::fromUtf8(err->message);
            g_clear_error(&err);
            g_free(debug_info);
            failPlayback(message);
            break;
        }
        case GST_MESSAGE_STATE_CHANGED: {
            if (GST_MESSAGE_SRC(msg) == GST_OBJECT(m_pipeline)) {
                GstState old_state, new_state, pending_state;
                gst_message_parse_state_changed(msg, &old_state, &new_state, &pending_state);
                if (new_state == GST_STATE_PLAYING) m_state = PlayingState;
                else if (new_state == GST_STATE_PAUSED) {
                    if (m_cdgStartPending)
                        break; // Preroll is internal, not a user pause.
                    m_state = PausedState;
                    if (m_crossfadeRamp.state() == QAbstractAnimation::Running)
                        m_crossfadeRamp.pause();
                }
                else if (new_state == GST_STATE_NULL) m_state = StoppedState;
                else
                    break;
                if (m_state == PlayingState)
                    startCrossfadeRamp();
                emit stateChanged(m_state);
            }
            break;
        }
        case GST_MESSAGE_ASYNC_DONE:
            m_logger->info(
            "{} GStreamer async operation completed; position={} ms",
            m_loggingPrefix,
            position()
        );
        break;

        case GST_MESSAGE_SEGMENT_DONE:
            m_logger->info(
            "{} GStreamer segment completed; position={} ms",
            m_loggingPrefix,
            position()
        );
    break;
        default:
            break;
    }
}

bool MediaBackend::isSilent() {
    return false;
}

void MediaBackend::setUseSilenceDetection(const bool &enabled)
{
    m_silenceDetect = enabled;
    resetSilenceDetection();
    if (m_karaokeLevel)
        g_object_set(m_karaokeLevel, "post-messages", gboolean(enabled && (m_cdgLastDrawPosMs >= 0 || m_verifiedTailMs)), nullptr);
}

void MediaBackend::resetSilenceDetection()
{
    m_silenceAllowedAt = GST_CLOCK_TIME_NONE;
    m_quietAudioStart = GST_CLOCK_TIME_NONE;
    m_quietAudioEnd = GST_CLOCK_TIME_NONE;
}

void MediaBackend::readKaraokeLevel(const GstStructure *level)
{
    guint64 start, length;
    if (!gst_structure_get_uint64(level, "running-time", &start) || !GST_CLOCK_TIME_IS_VALID(start) ||
        !gst_structure_get_uint64(level, "duration", &length) || !GST_CLOCK_TIME_IS_VALID(length) || length == 0)
        return;

    if (!karaokeLevelIsQuiet(level)) {
        m_quietAudioStart = m_quietAudioEnd = GST_CLOCK_TIME_NONE;
        return;
    }

    // A time discontinuity must not join quiet intervals across a seek or gap.
    if (!GST_CLOCK_TIME_IS_VALID(m_quietAudioEnd) ||
        std::max(start, m_quietAudioEnd) - std::min(start, m_quietAudioEnd) > GST_MSECOND)
        m_quietAudioStart = start;
    m_quietAudioEnd = start + length;
}

void MediaBackend::checkKaraokeSilence(qint64 positionMs)
{
    if (!m_silenceDetect || m_silenceDetectedEmitted || !m_cdgPipeline ||
        m_seekPhase != SeekPhase::Idle || m_cdgStartPending)
        return;

    const auto runningTime = gst_element_get_current_running_time(m_pipeline);
    if (!GST_CLOCK_TIME_IS_VALID(runningTime))
        return;

    if (!GST_CLOCK_TIME_IS_VALID(m_silenceAllowedAt)) {
        // Closing graphics can continue through silence. Only bypass them
        // after a scan has verified that the music does not resume.
        const bool verifiedTail = m_verifiedTailMs && positionMs >= *m_verifiedTailMs;
        if (!verifiedTail && m_cdgLastDrawPosMs < 0)
            return;
        // CDG position is in source time. The audio meter is after SoundTouch and
        // reports running time, which also works when karaoke tempo is adjusted.
        gint64 graphicsPosition = -1;
        if (!verifiedTail && !m_cdgGraphicsFinished &&
            (!gst_element_query_position(m_cdgPipeline, GST_FORMAT_TIME, &graphicsPosition) ||
             graphicsPosition < m_cdgLastDrawPosMs * qint64(GST_MSECOND)))
            return;
        m_silenceAllowedAt = runningTime;
    }

    if (!GST_CLOCK_TIME_IS_VALID(m_quietAudioStart))
        return;
    const auto quietStart = std::max(m_quietAudioStart, m_silenceAllowedAt);
    // A meter message can arrive before the output has played those samples.
    const auto quietEnd = std::min(m_quietAudioEnd, runningTime);
    if (quietEnd >= quietStart && quietEnd - quietStart >= 2 * GST_SECOND) {
        m_silenceDetectedEmitted = true;
        emit silenceDetected();
    }
}

void MediaBackend::setAudioOutputDevice(const AudioOutputDevice &device) {
    setAudioOutputDevice(device.name);
}

void MediaBackend::setAudioOutputDevice(const QString &deviceName, bool applyImmediately) {
    m_requestedOutputDevice = deviceName.isEmpty() && m_type != VideoPreview
        ? QStringLiteral("Default") : deviceName;
    if (applyImmediately)
        applyAudioOutputDevice();
}

bool MediaBackend::hasPreviewAudioOutput() const {
    return m_type == VideoPreview && !m_activeOutputDevice.isEmpty() && m_activeOutputDevice != "Default";
}

namespace {
QByteArray audioSinkDeviceId(GstElement *sink)
{
    if (!sink)
        return {};
    const auto *property = g_object_class_find_property(G_OBJECT_GET_CLASS(sink), "unique-id");
    if (!property || G_PARAM_SPEC_VALUE_TYPE(property) != G_TYPE_STRING ||
        !(property->flags & G_PARAM_READABLE) || !(property->flags & G_PARAM_WRITABLE))
        return {};
    gchar *id = nullptr;
    g_object_get(sink, "unique-id", &id, nullptr);
    const QByteArray result(id);
    g_free(id);
    return result;
}
}

void MediaBackend::applyAudioOutputDevice() {
    const bool preview = m_type == VideoPreview;
    if (!m_pipeline || (!preview && !m_audioSink) || m_cdgStateBusy)
        return;

    // Never unlink a running sink. A selection made during playback is applied
    // before the next start from NULL, keeping CDG synchronization intact.
    GstState current, pending;
    gst_element_get_state(m_pipeline, &current, &pending, 0);
    if (current != GST_STATE_NULL || pending > GST_STATE_NULL)
        return;

    if (m_requestedOutputDevice == m_activeOutputDevice) {
        // CoreAudio's sink clears its device ID on READY -> NULL. The sink
        // object is still attached, but must be told which device to reopen.
        if (!m_outputDeviceId.isEmpty()) {
            auto *sink = m_audioSink;
            if (preview)
                g_object_get(m_pipeline, "audio-sink", &sink, nullptr);
            if (sink && audioSinkDeviceId(sink).isEmpty())
                g_object_set(sink, "unique-id", m_outputDeviceId.constData(), nullptr);
            if (preview && sink)
                gst_object_unref(sink);
        }
        return;
    }

    GstElement *replacement = nullptr;
    QString selected = m_requestedOutputDevice;
    if (!selected.isEmpty() && selected != "Default") {
        auto *monitor = gst_device_monitor_new();
        const auto filter = gst_device_monitor_add_filter(monitor, "Audio/Sink", nullptr);
        auto *devices = filter ? gst_device_monitor_get_devices(monitor) : nullptr;
        for (auto *entry = devices; entry; entry = entry->next) {
            auto *device = GST_DEVICE(entry->data);
            auto *name = gst_device_get_display_name(device);
            if (selected == QString::fromUtf8(name))
                replacement = gst_device_create_element(device, nullptr);
            g_free(name);
            if (replacement)
                break;
        }
        g_list_free_full(devices, gst_object_unref);
        gst_object_unref(monitor);
        if (!replacement && !preview) {
            m_logger->warn("{} Audio output '{}' unavailable; using Default", m_loggingPrefix,
                           selected.toStdString());
            selected = "Default";
        }
    }
    if (preview) {
        // Never fall back to the system audio output for a preview.
        if (!replacement) {
            selected.clear();
            if (m_activeOutputDevice.isEmpty())
                return;
            replacement = gst_element_factory_make("fakesink", nullptr);
            if (!replacement)
                return;
            g_object_set(replacement, "sync", TRUE, nullptr);
        }
        m_outputDeviceId = audioSinkDeviceId(replacement);
        gst_object_ref_sink(replacement);
        g_object_set(m_pipeline, "audio-sink", replacement, nullptr);
        gst_object_unref(replacement);
        m_activeOutputDevice = selected;
        return;
    }
    if (!replacement)
        replacement = gst_element_factory_make("autoaudiosink", nullptr);
    if (!replacement)
        return;

    auto *upstream = gst_bin_get_by_name(GST_BIN(m_audioBin), "output_resample");
    if (!upstream) {
        gst_object_unref(replacement);
        return;
    }
    // Retain the old sink until the new link succeeds so failures can roll back.
    gst_object_ref(m_audioSink);
    gst_element_set_state(m_audioSink, GST_STATE_NULL);
    gst_element_unlink(upstream, m_audioSink);
    gst_bin_remove(GST_BIN(m_audioBin), m_audioSink);
    gst_bin_add(GST_BIN(m_audioBin), replacement);
    if (gst_element_link(upstream, replacement)) {
        gst_object_unref(m_audioSink);
        m_audioSink = replacement;
        m_outputDeviceId = audioSinkDeviceId(replacement);
        m_activeOutputDevice = selected;
        m_logger->info("{} Audio output: {}", m_loggingPrefix, selected.toStdString());
    } else {
        gst_bin_remove(GST_BIN(m_audioBin), replacement);
        gst_bin_add(GST_BIN(m_audioBin), m_audioSink);
        gst_element_link(upstream, m_audioSink);
        gst_object_unref(m_audioSink);
        m_logger->error("{} Failed to link selected audio output", m_loggingPrefix);
    }
    gst_object_unref(upstream);
}

GstFlowReturn MediaBackend::onNewVideoSample(
    GstAppSink *sink,
    gpointer userData)
{
    const auto *context = static_cast<VideoCallbackContext *>(userData);
    auto *backend = context->backend;
    const auto generation = backend->m_frameGeneration.load();

    GstSample *sample = gst_app_sink_pull_sample(sink);
    if (!sample)
        return GST_FLOW_EOS;

    if (!context->active->load() || !(generation & 1)) {
        gst_sample_unref(sample);
        return GST_FLOW_OK;
    }

    GstBuffer *buffer = gst_sample_get_buffer(sample);
    GstCaps *caps = gst_sample_get_caps(sample);

    GstVideoInfo info;

    if (!buffer || !caps ||
        !gst_video_info_from_caps(&info, caps)) {
        gst_sample_unref(sample);
        return GST_FLOW_ERROR;
    }

    GstVideoFrame videoFrame;

    if (!gst_video_frame_map(
            &videoFrame,
            &info,
            buffer,
            GST_MAP_READ)) {
        gst_sample_unref(sample);
        return GST_FLOW_ERROR;
    }

    QImage image(
        static_cast<const uchar*>(
            GST_VIDEO_FRAME_PLANE_DATA(&videoFrame, 0)
        ),
        GST_VIDEO_INFO_WIDTH(&info),
        GST_VIDEO_INFO_HEIGHT(&info),
        GST_VIDEO_FRAME_PLANE_STRIDE(&videoFrame, 0),
        QImage::Format_RGB888
    );

    // Take ownership of the pixels before releasing
    // the GStreamer buffer.
    QImage ownedImage = image.copy();

    gst_video_frame_unmap(&videoFrame);
    gst_sample_unref(sample);

    if (context->active->load() && !ownedImage.isNull())
        backend->queueVideoFrame(std::move(ownedImage), generation);

    return GST_FLOW_OK;
}

void MediaBackend::queueVideoFrame(QImage image, quint64 generation)
{
    QMutexLocker lock(&m_frameMutex);
    if (generation != m_frameGeneration.load())
        return;

    m_pendingFrame = std::move(image);
    if (!m_frameDeliveryQueued) {
        m_frameDeliveryQueued = true;
        QMetaObject::invokeMethod(this, &MediaBackend::deliverVideoFrame, Qt::QueuedConnection);
    }
}

void MediaBackend::deliverVideoFrame()
{
    QImage image;
    quint64 generation;
    {
        QMutexLocker lock(&m_frameMutex);
        image = std::exchange(m_pendingFrame, {});
        generation = m_frameGeneration.load();
        if (image.isNull() || m_seekPhase == SeekPhase::WaitingForPause) {
            m_frameDeliveryQueued = false;
            return;
        }
    }

    if (image.size() == QSize(300, 216)) {
        QList<QSize> sizes;
        for (const auto &display : m_videoSinks) {
            if (display && display->isVisible() && !display->window()->isMinimized() &&
                !display->size().isEmpty() && !sizes.contains(display->size()))
                sizes.append(display->size());
        }
        if (!sizes.isEmpty()) {
            m_scalingGeneration = generation;
            const auto aspect = m_settings.enforceAspectRatio() ? Qt::KeepAspectRatio : Qt::IgnoreAspectRatio;
            m_cdgScaleWatcher.setFuture(VideoDisplayFrame::prepareCdg(
                m_cdgScalePool, std::move(image), std::move(sizes), m_settings.cdgPrescalingEnabled(), aspect));
            return;
        }
    }
    presentVideoFrame(std::make_shared<VideoDisplayFrame>(image), generation);
}

void MediaBackend::presentVideoFrame(const std::shared_ptr<VideoDisplayFrame> &frame, quint64 generation)
{
    // Until the worker finishes, streaming callbacks only replace the pending image.
    {
        QMutexLocker lock(&m_frameMutex);
        m_frameDeliveryQueued = !m_pendingFrame.isNull();
        if (m_frameDeliveryQueued)
            QMetaObject::invokeMethod(this, &MediaBackend::deliverVideoFrame, Qt::QueuedConnection);
    }
    if (generation != m_frameGeneration.load() || m_seekPhase == SeekPhase::WaitingForPause)
        return;
    for (const auto &display : m_videoSinks) {
        if (display)
            display->updateSharedFrame(frame);
    }
    emit frameReady(frame->image(), generation);
}

void MediaBackend::invalidateVideoFrames(bool stopping)
{
    QMutexLocker lock(&m_frameMutex);
    const auto generation = m_frameGeneration.load();
    if (generation & 1)
        m_frameGeneration.store(generation + (stopping ? 1 : 2));
    m_pendingFrame = {};
    // A queued delivery can service a newer frame if one arrives first.
}

GstPad *MediaBackend::recordingMusicPad() const
{
    auto *pad = m_panorama ? gst_element_get_static_pad(m_panorama, "src") : nullptr;
    if (pad && !gst_pad_is_linked(pad))
        gst_clear_object(&pad);
    return pad;
}

void MediaBackend::setVideoOutputWidgets(
    const std::vector<QWidget*>& surfaces)
{
    if (m_playbinVideoActive)
        m_playbinVideoActive->store(false);
    m_playbinVideoActive = std::make_shared<std::atomic_bool>(true);
    m_videoSinks.clear();

    // Register every video display, including external monitors.
    for (auto *surface : surfaces) {
        if (auto *display = qobject_cast<VideoDisplay*>(surface))
            m_videoSinks.push_back(display);
    }

    if (!m_pipeline || m_videoSinks.empty())
        return;

    // Build a GStreamer sink that converts decoded video
    // into RGB frames suitable for QImage.
    GError *error = nullptr;

    GstElement *videoBin = gst_parse_bin_from_description(
        "videoconvert ! "
        "video/x-raw,format=RGB ! "
        "appsink name=openkj_video_sink "
        "sync=true max-buffers=2 drop=true",
        TRUE,
        &error
    );

    if (!videoBin) {
        m_logger->error(
            "{} Failed to create video bin: {}",
            m_loggingPrefix,
            error ? error->message : "Unknown error"
        );

        if (error)
            g_error_free(error);

        return;
    }

    if (error)
        g_error_free(error);

    GstElement *appSink = gst_bin_get_by_name(
        GST_BIN(videoBin),
        "openkj_video_sink"
    );

    if (!appSink) {
        m_logger->error(
            "{} Failed to find appsink",
            m_loggingPrefix
        );

        gst_object_unref(videoBin);
        return;
    }

    GstAppSinkCallbacks callbacks{};
    callbacks.new_sample = &MediaBackend::onNewVideoSample;

    gst_app_sink_set_callbacks(
        GST_APP_SINK(appSink),
        &callbacks,
        new VideoCallbackContext{this, m_playbinVideoActive},
        +[](gpointer data) { delete static_cast<VideoCallbackContext *>(data); }
    );

    gst_object_unref(appSink);

    // Give playbin our new video-output bin.
    g_object_set(
        G_OBJECT(m_pipeline),
        "video-sink",
        videoBin,
        nullptr
    );


    m_logger->info(
        "{} Configured appsink video output for {} displays",
        m_loggingPrefix,
        m_videoSinks.size()
    );
}

void MediaBackend::setVideoEnabled(const bool &enabled) {
    m_videoEnabled = enabled;
}

bool MediaBackend::hasActiveVideo() {
    return m_hasVideo;
}

qint64 MediaBackend::position() {
    if (m_cdgStateBusy)
        return m_stateChangePosition;
    if (m_pipeline) {
        gint64 pos = 0;
        if (gst_element_query_position(m_pipeline, GST_FORMAT_TIME, &pos)) {
            return pos / GST_MSECOND;
        }
    }
    return 0;
}

qint64 MediaBackend::duration() {
    if (m_cdgStateBusy)
        return m_stateChangeDuration;
    if (m_pipeline) {
        gint64 dur = 0;
        if (gst_element_query_duration(m_pipeline, GST_FORMAT_TIME, &dur)) {
            return dur / GST_MSECOND;
        }
    }
    return 0;
}

MediaBackend::State MediaBackend::state() {
    return m_state;
}

QStringList MediaBackend::getOutputDevices(QStringList *defaultOutputs) {
    QStringList list{"Default"};
    auto *monitor = gst_device_monitor_new();
    const auto filter = gst_device_monitor_add_filter(monitor, "Audio/Sink", nullptr);
    // A one-shot probe also refreshes USB/Bluetooth outputs each time Settings opens.
    auto *devices = filter ? gst_device_monitor_get_devices(monitor) : nullptr;
    for (auto *entry = devices; entry; entry = entry->next) {
        auto *device = GST_DEVICE(entry->data);
        auto *name = gst_device_get_display_name(device);
        const auto displayName = QString::fromUtf8(name);
        if (!displayName.isEmpty() && !list.contains(displayName))
            list.append(displayName);
        if (defaultOutputs && !displayName.isEmpty()) {
            auto *properties = gst_device_get_properties(device);
            gboolean isDefault = FALSE;
            if (properties && gst_structure_get_boolean(properties, "is-default", &isDefault) && isDefault)
                defaultOutputs->append(displayName);
            if (properties)
                gst_structure_free(properties);
        }
        g_free(name);
    }
    g_list_free_full(devices, gst_object_unref);
    gst_object_unref(monitor);
    return list;
}

QStringList MediaBackend::getPreviewOutputDevices(const QStringList &activeOutputs) {
    Settings settings;
    QStringList defaultOutputs;
    const auto devices = getOutputDevices(&defaultOutputs);
    auto choices = devices;
    choices.removeOne(QStringLiteral("Default"));
    const auto reserved = activeOutputs + QStringList{
        settings.audioOutputDevice(), settings.effectiveAudioOutputDeviceBm()};
    for (const auto &device : reserved) {
        if (device == "Default" || !devices.contains(device)) {
            // A missing assignment falls back to the system default.
            if (defaultOutputs.isEmpty())
                return {};
            for (const auto &name : defaultOutputs)
                choices.removeAll(name);
        } else {
            choices.removeAll(device);
        }
    }
    return choices;
}

void MediaBackend::eventTimer_timeout() {
    pollOutgoingTrack();
    // Even zero-timeout queries can contend with an element's state-change lock.
    if (m_cdgStateBusy)
        return;
     if (!m_pipeline)
        return;

    // Drain both buses before advancing playback. Only the audio pipeline
    // controls normal EOS and playback state.
    const auto drain = [this](GstElement *pipeline, bool graphicsOnly) {
        if (!pipeline)
            return true;
        auto *bus = gst_element_get_bus(pipeline);
        if (!bus)
            return true;
        bool keepGoing = true;
        for (int i = 0; i < 100 && keepGoing; ++i) {
            auto *message = gst_bus_pop(bus);
            if (!message)
                break;
            const auto revision = m_cdgStateRevision->load();
            if (graphicsOnly && GST_MESSAGE_TYPE(message) == GST_MESSAGE_EOS && m_seekPhase == SeekPhase::Idle)
                m_cdgGraphicsFinished = true;
            else if (!graphicsOnly || GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR)
                handleBusMessage(message);
            gst_message_unref(message);
            keepGoing = !m_cdgStateBusy && revision == m_cdgStateRevision->load();
        }
        gst_object_unref(bus);
        return keepGoing;
    };
    if (!drain(m_cdgPipeline, true) || !drain(m_pipeline, false))
        return;

    // Handle coordinated seek if needed.
    processCoordinatedSeek();
    processCdgStartup();
    if (m_cdgStateBusy)
        return;

    qint64 dur = duration();

    if (dur != m_lastDuration) {
        m_lastDuration = dur;
        emit durationChanged(dur);
    }

// Keep CDG graphics synchronized with audio playback.
// Diagnostic: monitor CDG/audio positions without correcting.
if (m_cdgPipeline &&
    m_pipeline &&
    m_state == PlayingState) {

    if (!m_cdgSyncTimer.isValid())
        m_cdgSyncTimer.start();

    const qint64 now = m_cdgSyncTimer.elapsed();

    if (m_lastCdgSyncCheckMs < 0 ||
        now - m_lastCdgSyncCheckMs >= 1000) {

        m_lastCdgSyncCheckMs = now;

        gint64 audioPos = GST_CLOCK_TIME_NONE;
        gint64 cdgPos = GST_CLOCK_TIME_NONE;

        QElapsedTimer queryTimer;
        queryTimer.start();
        const gboolean audioOk = gst_element_query_position(
            m_pipeline,
            GST_FORMAT_TIME,
            &audioPos
        );

        const gboolean cdgOk = gst_element_query_position(
            m_cdgPipeline,
            GST_FORMAT_TIME,
            &cdgPos
        );

        if (audioOk && cdgOk &&
            GST_CLOCK_TIME_IS_VALID(audioPos) &&
            GST_CLOCK_TIME_IS_VALID(cdgPos)) {

            const qint64 audioMs = audioPos / GST_MSECOND;
            const qint64 cdgMs = cdgPos / GST_MSECOND;

            m_logger->info(
                "{} SYNC tempo={} audio={}ms cdg={}ms diff={}ms querySpan={}us baseDiff={}us",
                m_loggingPrefix,
                m_tempoPercent,
                audioMs,
                cdgMs,
                audioMs - cdgMs,
                queryTimer.nsecsElapsed() / 1000,
                (static_cast<gint64>(gst_element_get_base_time(m_pipeline)) -
                 static_cast<gint64>(gst_element_get_base_time(m_cdgPipeline))) / 1000
            );
        }
    }
}

    if (m_state == PlayingState) {
        const auto pos = position();
        if (m_karaokeIntroFade && m_seekPhase == SeekPhase::Idle && !m_cdgStartPending) {
            const double rate = m_rateControlledVideo ? m_appliedVideoRate : m_tempoPercent / 100.0;
            if (m_karaokeIntroFade->onsetMs - pos <= m_karaokeIntroFade->leadMs * rate) {
                m_karaokeIntroFade.reset();
                emit karaokeIntroFadeDue();
            }
        }
        emit positionChanged(pos);

        if (m_type == BackgroundMusic && m_breakMusicCrossfadeMs > 0 &&
            !m_crossfadeRequested && !m_outgoingPipeline && !m_stopAfterFade && dur > 0 && pos > 0) {
            // Short tracks must retain a portion at full gain before the next overlap.
            const auto overlap = std::min(m_breakMusicCrossfadeMs, dur / 2);
            const auto remaining = dur - pos;
            if (remaining > 0 && remaining <= overlap) {
                m_crossfadeRequested = true;
                emit crossfadeRequested(remaining);
                return; // The receiver may have replaced the current track.
            }
        }

        // Start watching the final draw before the fade, without querying
        // graphics on every timer tick throughout the entire song.
        if (m_cdgPipeline && (pos >= m_cdgLastDrawPosMs || m_cdgGraphicsFinished ||
                              GST_CLOCK_TIME_IS_VALID(m_quietAudioStart)))
            checkKaraokeSilence(pos);
    }
}

void MediaBackend::play(bool startSilent) {
    if (deferControl([this, startSilent] { play(startSilent); }))
        return;
    m_playbackFailed = false;
    applyAudioOutputDevice();
    startAudioNormalization((m_state == StoppedState || m_state == EndOfMediaState) && !m_cdgStartPending);
    if (!(m_frameGeneration.load() & 1))
        ++m_frameGeneration;
    m_stopAfterFade = false;
    m_crossfadePaused = false;
    if (m_crossfadeStartupTimer.isValid())
        m_crossfadeStartupTimer.start();
    // Set gain before starting the pipeline, including silent playlist advances.
    if (m_outgoingPipeline) {
        if (startSilent || m_suppressedForKaraoke)
            m_fader->immediateOut();
        gst_element_set_state(m_outgoingPipeline, GST_STATE_PLAYING);
    } else if (startSilent || m_suppressedForKaraoke)
        m_fader->immediateOut();
    else if (m_fade)
        m_fader->fadeIn(false);
    else
        m_fader->immediateIn();
    if (m_cdgPipeline && m_pipeline) {
        if (m_seekPhase != SeekPhase::Idle) {
            m_resumeAfterSeek = true;
            return;
        }
        prepareCdgPlayback();
        return;
    }
    if (m_pipeline) {
        gst_element_set_state(m_pipeline, GST_STATE_PLAYING);
        // Schedule initial tempo adjustment without tying it to every GStreamer state transition.
        if (m_rateControlledVideo &&
            m_tempoPercent != 100 &&
            std::abs(
                static_cast<double>(m_tempoPercent) / 100.0 -
                m_appliedVideoRate
            ) > 0.0001) {

            m_videoTempoTimer.start();
        }
    }
    
    if (m_cdgPipeline) {
        gst_element_set_state(m_cdgPipeline, GST_STATE_PLAYING);
    }
}

void MediaBackend::prepareCdgPlayback() {
    if (m_cdgStartPending || m_state == PlayingState)
        return;
    m_cdgStartPending = true;
    m_cdgStartTimer.start();
    requestCdgState(GST_STATE_PAUSED);
}

void MediaBackend::processCdgStartup() {
    if (m_cdgStateBusy)
        return;
    // Once both PLAYING transitions finish, let GStreamer manage future pause
    // and flushing-seek running times again. The common base time stays intact.
    if (!m_cdgStartPending) {
        if (m_cdgPipeline && gst_element_get_start_time(m_pipeline) == GST_CLOCK_TIME_NONE) {
            GstState audioState, cdgState;
            const auto audio = gst_element_get_state(m_pipeline, &audioState, nullptr, 0);
            const auto cdg = gst_element_get_state(m_cdgPipeline, &cdgState, nullptr, 0);
            if (audio != GST_STATE_CHANGE_ASYNC && cdg != GST_STATE_CHANGE_ASYNC &&
                audioState == GST_STATE_PLAYING && cdgState == GST_STATE_PLAYING) {
                gst_element_set_start_time(m_pipeline, 0);
                gst_element_set_start_time(m_cdgPipeline, 0);
            }
        }
        return;
    }
    GstState audioState, cdgState;
    const auto audio = gst_element_get_state(m_pipeline, &audioState, nullptr, 0);
    const auto cdg = gst_element_get_state(m_cdgPipeline, &cdgState, nullptr, 0);
    if (audio == GST_STATE_CHANGE_FAILURE || cdg == GST_STATE_CHANGE_FAILURE ||
        m_cdgStartTimer.elapsed() > 5000) {
        failPlayback(tr("Synchronized CDG playback failed to preroll"));
        return;
    }
    if (audio == GST_STATE_CHANGE_ASYNC || cdg == GST_STATE_CHANGE_ASYNC ||
        audioState != GST_STATE_PAUSED || cdgState != GST_STATE_PAUSED)
        return;

    const auto runningTime = gst_element_get_start_time(m_pipeline);
    if (GST_CLOCK_TIME_IS_VALID(runningTime))
        m_cdgRunningTime = runningTime;
    requestCdgState(GST_STATE_PLAYING);
}

bool MediaBackend::deferControl(std::function<void()> control) {
    if (!m_cdgStateBusy)
        return false;
    m_deferredControls.push_back(std::move(control));
    return true;
}

void MediaBackend::requestCdgState(GstState target) {
    if (target != GST_STATE_NULL) {
        m_stateChangePosition = position();
        m_stateChangeDuration = duration();
    }
    m_cdgStateBusy = true;
    auto audio = GST_ELEMENT(gst_object_ref(m_pipeline));
    auto cdg = GST_ELEMENT(gst_object_ref(m_cdgPipeline));
    auto clock = GST_CLOCK(gst_object_ref(m_sharedClock));
    const auto revision = m_cdgStateRevision->load();
    m_cdgStateWatcher.setFuture(QtConcurrent::run(
        [audio, cdg, clock, target, revision, cancellation = m_cdgStateRevision,
         runningTime = m_cdgRunningTime] {
            QElapsedTimer timer;
            timer.start();
            CdgStateResult result{target, revision, GST_STATE_CHANGE_SUCCESS, GST_STATE_CHANGE_SUCCESS, false, 0};
            if (cancellation->load() == revision) {
                if (target == GST_STATE_PLAYING) {
                    const auto base = gst_clock_get_time(clock) + 20 * GST_MSECOND - runningTime;
                    for (auto pipeline : {audio, cdg}) {
                        gst_element_set_start_time(pipeline, GST_CLOCK_TIME_NONE);
                        gst_element_set_base_time(pipeline, base);
                    }
                }
                result.audio = gst_element_set_state(audio, target);
                if (cancellation->load() == revision)
                    result.cdg = gst_element_set_state(cdg, target);
            }
            result.cancelled = cancellation->load() != revision;
            if (result.cancelled || result.audio == GST_STATE_CHANGE_FAILURE || result.cdg == GST_STATE_CHANGE_FAILURE) {
                for (auto pipeline : {audio, cdg}) {
                    gst_element_set_state(pipeline, GST_STATE_NULL);
                    gst_element_set_start_time(pipeline, 0);
                }
            }
            if (target == GST_STATE_NULL) {
                gst_element_set_start_time(audio, 0);
                gst_element_set_start_time(cdg, 0);
            }
            result.elapsedMs = timer.elapsed();
            gst_object_unref(audio);
            gst_object_unref(cdg);
            gst_object_unref(clock);
            return result;
        }));
}

void MediaBackend::pause() {
    m_crossfadePaused = true;
    if (m_outgoingPipeline) {
        gst_element_set_state(m_outgoingPipeline, GST_STATE_PAUSED);
        if (m_crossfadeRamp.state() == QAbstractAnimation::Running)
            m_crossfadeRamp.pause();
    }
    if (m_cdgStateBusy) {
        m_cdgStartPending = false;
        m_resumeAfterSeek = false;
        deferControl([this] { pause(); });
        return;
    }
    applyAudioOutputDevice();
    if (m_cdgPipeline && m_sharedClock && !m_cdgStartPending && m_state == PlayingState) {
        const auto now = gst_clock_get_time(m_sharedClock);
        const auto base = gst_element_get_base_time(m_pipeline);
        m_cdgRunningTime = now > base ? now - base : 0;
    }
    m_cdgStartPending = false;
    m_resumeAfterSeek = false;
    if (m_cdgPipeline && gst_element_get_start_time(m_pipeline) == GST_CLOCK_TIME_NONE) {
        gst_element_set_start_time(m_pipeline, m_cdgRunningTime);
        gst_element_set_start_time(m_cdgPipeline, m_cdgRunningTime);
    }
    if (m_cdgPipeline && m_pipeline) {
        requestCdgState(GST_STATE_PAUSED);
    } else if (m_pipeline) {
        gst_element_set_state(m_pipeline, GST_STATE_PAUSED);
    }
}

void MediaBackend::setMedia(const QString &filename) {
    if (m_cdgStateBusy) {
        rawStop();
        deferControl([this, filename] { setMedia(filename); });
        return;
    }
    m_crossfadeRequested = false;
    rawStop();
    applyDownmix();
    m_cdgLastDrawPosMs = -1;
    m_verifiedTailMs.reset();
    setUseSilenceDetection(m_silenceDetect);
    m_normalizationPath.clear();
    m_normalizationKey = (m_type == Karaoke || m_type == BackgroundMusic)
        ? okj::TrackGainKey::fromFile(filename) : okj::TrackGainKey{};
    m_appliedVideoRate = 1.0;
    destroyCdgPipeline();
    m_filename = filename;
    m_cdgFilename.clear();
    m_tempDir.reset();

    // Determine the actual file path to play, which may be extracted from a zip archive.
    QString playPath = filename;

    // Determine if the media file is a type that requires rate-controlled video playback.
    const QString extension =
    QFileInfo(playPath).suffix().toLower();

    m_rateControlledVideo =
        extension == "mp4" ||
        extension == "m4v" ||
        extension == "mov" ||
        extension == "mkv" ||
        extension == "webm" ||
        extension == "avi";

    if (filename.endsWith(".zip", Qt::CaseInsensitive)) {
        m_tempDir = std::make_shared<QTemporaryDir>();
        if (m_tempDir->isValid()) {
            MzArchive archive(filename);
            if (archive.isValidKaraokeFile()) {
                QString audioExt = archive.audioExtension();
                QString tempAudio = "temp_audio" + audioExt;
                QString tempCdg = "temp_audio.cdg";
                if (archive.extractAudio(m_tempDir->path(), tempAudio) &&
                    archive.extractCdg(m_tempDir->path(), tempCdg)) {
                    playPath = m_tempDir->path() + QDir::separator() + tempAudio;
                    m_cdgFilename = m_tempDir->path() + QDir::separator() + tempCdg;
                } else {
                    emit audioError("Failed to extract zip archive");
                    return;
                }
            } else {
                emit audioError("Invalid zip archive: " + archive.getLastError());
                return;
            }
        } else {
            emit audioError("Failed to create temporary directory");
            return;
        }
    }

    if (!m_pipeline) return;

    // Reset SoundTouch when loading another media file, so that tempo and pitch adjustments start fresh.
    // This prevents switching from an MP3+G track at 120% to an MP4 from leaving SoundTouch at 120%, which would cause double speed adjustment.
    if (m_pitch) {
        const double audioTempo =
            m_rateControlledVideo
                ? 1.0
                : static_cast<double>(m_tempoPercent) / 100.0;

        g_object_set(
            G_OBJECT(m_pitch),
            "tempo",
            audioTempo,
            nullptr
        );
    }

    // Clear any CDG stream left over from the previous song.
    g_object_set(G_OBJECT(m_pipeline), "suburi", nullptr, nullptr);

    const auto uri = localMediaUri(playPath);
    m_normalizationPath = playPath;
    g_object_set(G_OBJECT(m_pipeline), "uri", uri.constData(), nullptr);
    
    if (!m_cdgFilename.isEmpty()) {
        if (setupCdgPipeline(m_cdgFilename) && m_type == Karaoke) {
            m_cdgLastDrawPosMs = cdgLastDrawPositionMs(m_cdgFilename);
            setUseSilenceDetection(m_silenceDetect);
        }
    }

    m_hasVideo = false;
    emit hasActiveVideoChanged(false);

    updateVolume();
    updateAudioFilters();
}

void MediaBackend::setMediaCdg(const QString &cdgFilename, const QString &audioFilename,
                               std::optional<okj::TrackGainKey> sourceGainKey,
                               std::shared_ptr<QTemporaryDir> directory, std::optional<qint64> lastDrawMs,
                               std::optional<qint64> verifiedTailMs) {
    if (m_cdgStateBusy) {
        rawStop();
        deferControl([this, cdgFilename, audioFilename, sourceGainKey, directory, lastDrawMs, verifiedTailMs] {
            setMediaCdg(cdgFilename, audioFilename, sourceGainKey, directory, lastDrawMs, verifiedTailMs);
        });
        return;
    }
    rawStop();
    applyDownmix();
    m_cdgLastDrawPosMs = -1;
    m_verifiedTailMs.reset();
    setUseSilenceDetection(m_silenceDetect);
    m_normalizationPath.clear();
    m_normalizationKey = {};
    if (m_type == Karaoke || m_type == BackgroundMusic)
        m_normalizationKey = sourceGainKey ? *sourceGainKey : okj::TrackGainKey::fromFile(audioFilename);
    m_appliedVideoRate = 1.0;
    destroyCdgPipeline();
    m_filename = audioFilename;
    m_cdgFilename = cdgFilename;
    m_tempDir = std::move(directory);
    m_rateControlledVideo = false;

    if (!m_pipeline) {
        emit audioError("Unable to initialize audio playback");
        return;
    }

    const bool preview = m_type == VideoPreview;
    const auto uri = localMediaUri(audioFilename);
    m_normalizationPath = audioFilename;
    g_object_set(G_OBJECT(m_pipeline), "uri", uri.constData(), "suburi", nullptr, nullptr);
    if (!setupCdgPipeline(m_cdgFilename) && preview) {
        emit audioError("Unable to initialize CDG playback");
        return;
    }

    if (m_type == Karaoke && m_cdgPipeline) {
        m_verifiedTailMs = verifiedTailMs;
        m_cdgLastDrawPosMs = lastDrawMs.value_or(-1);
        if (!lastDrawMs)
            m_cdgLastDrawPosMs = cdgLastDrawPositionMs(m_cdgFilename);
        setUseSilenceDetection(m_silenceDetect);
    }
    m_hasVideo = false;
    emit hasActiveVideoChanged(false);
    updateVolume();
    updateAudioFilters();
}

void MediaBackend::setMuted(const bool &muted) {
    m_muted = muted;
    // Also mute playbin itself, including its default sink if the custom
    // audio bin could not be attached (for example, a missing plugin).
    if (m_pipeline)
        g_object_set(G_OBJECT(m_pipeline), "mute", muted, nullptr);
    if (m_outgoingPipeline)
        g_object_set(m_outgoingPipeline, "mute", muted, nullptr);
    updateVolume();
    emit mutedChanged(muted);
}

bool MediaBackend::isMuted() {
    return m_muted;
}

void MediaBackend::setPosition(const qint64 &position)
{
    if (deferControl([this, position] { setPosition(position); }))
        return;
    if (!m_pipeline || position < 0)
        return;
    finishCrossfade(true);

    // MP4 and other single-pipeline media keep their
    // existing direct seeking behavior.
    if (!m_cdgPipeline) {
        if (m_rateControlledVideo) {
            m_videoTempoTimer.stop();
            seekVideoRate(position);
        } else {
            gst_element_seek_simple(
                m_pipeline,
                GST_FORMAT_TIME,
                static_cast<GstSeekFlags>(
                    GST_SEEK_FLAG_FLUSH |
                    GST_SEEK_FLAG_ACCURATE
                ),
                static_cast<gint64>(position) * GST_MSECOND
            );
            invalidateVideoFrames(false);
        }

        return;
    }

    // MP3+G: coordinate both pipelines.
    resetSilenceDetection();
    m_cdgGraphicsFinished = false;
    // Preserve the intended playback state, even if another
    // seek arrives while a coordinated seek is underway.
    if (m_seekPhase == SeekPhase::Idle) {
        m_resumeAfterSeek = (m_state == PlayingState || m_cdgStartPending);
    }

    m_cdgStartPending = false;
    m_seekTargetMs = position;
    invalidateVideoFrames(false);
    m_seekPhase = SeekPhase::WaitingForPause;
    m_seekTimer.start();

    // Don't allow a pending tempo adjustment to interrupt seeking.
    m_cdgTempoTimer.stop();

    m_logger->info(
        "{} Coordinated seek requested: {} ms",
        m_loggingPrefix,
        position
    );

    // Pause both pipelines before issuing either seek.
    applyAudioOutputDevice();
    const GstStateChangeReturn audioResult =
        gst_element_set_state(m_pipeline, GST_STATE_PAUSED);

    const GstStateChangeReturn cdgResult =
        gst_element_set_state(m_cdgPipeline, GST_STATE_PAUSED);

    if (audioResult == GST_STATE_CHANGE_FAILURE ||
        cdgResult == GST_STATE_CHANGE_FAILURE) {

        finishCoordinatedSeek(false);
    }
}

void MediaBackend::processCoordinatedSeek()
{
    if (m_seekPhase == SeekPhase::Idle)
        return;

    if (!m_pipeline || !m_cdgPipeline) {
        m_seekPhase = SeekPhase::Idle;
        return;
    }

    // Never wait indefinitely for an element that fails to preroll.
    constexpr qint64 seekTimeoutMs = 5000;

    if (m_seekTimer.elapsed() > seekTimeoutMs) {
        m_logger->error(
            "{} Coordinated seek timed out after {} ms",
            m_loggingPrefix,
            m_seekTimer.elapsed()
        );

        finishCoordinatedSeek(false);
        return;
    }

    GstState audioState = GST_STATE_VOID_PENDING;
    GstState cdgState = GST_STATE_VOID_PENDING;

    const GstStateChangeReturn audioResult =
        gst_element_get_state(
            m_pipeline,
            &audioState,
            nullptr,
            0
        );

    const GstStateChangeReturn cdgResult =
        gst_element_get_state(
            m_cdgPipeline,
            &cdgState,
            nullptr,
            0
        );

    if (audioResult == GST_STATE_CHANGE_FAILURE ||
        cdgResult == GST_STATE_CHANGE_FAILURE) {

        m_logger->error(
            "{} Pipeline state failure during coordinated seek",
            m_loggingPrefix
        );

        finishCoordinatedSeek(false);
        return;
    }

    // Both pipelines must complete their pending operations.
    if (audioResult == GST_STATE_CHANGE_ASYNC ||
        cdgResult == GST_STATE_CHANGE_ASYNC ||
        audioState != GST_STATE_PAUSED ||
        cdgState != GST_STATE_PAUSED) {
        return;
    }

    if (m_seekPhase == SeekPhase::WaitingForPause) {

        m_logger->info(
            "{} Both pipelines paused; seeking to {} ms",
            m_loggingPrefix,
            m_seekTargetMs
        );

        m_seekPhase = SeekPhase::WaitingForSeek;

        const gboolean audioSeekAccepted =
            gst_element_seek_simple(
                m_pipeline,
                GST_FORMAT_TIME,
                static_cast<GstSeekFlags>(
                    GST_SEEK_FLAG_FLUSH |
                    GST_SEEK_FLAG_ACCURATE
                ),
                static_cast<gint64>(m_seekTargetMs) *
                    GST_MSECOND
            );

        // Diagnostic: map the audio seek timeline to the CDG timeline.
        const double tempoRatio =
        static_cast<double>(m_tempoPercent) / 100.0;

        const qint64 cdgTargetMs = static_cast<qint64>(
            std::llround(m_seekTargetMs * tempoRatio)
        );

        const gboolean cdgSeekAccepted =
            seekCdg(cdgTargetMs);

        m_logger->info(
            "{} Tempo-aware seek: audio={}ms cdg={}ms tempo={}%",
            m_loggingPrefix,
            m_seekTargetMs,
            cdgTargetMs,
            m_tempoPercent
        );

        if (!audioSeekAccepted || !cdgSeekAccepted) {
            m_logger->error(
                "{} Coordinated seek rejected: audio={} cdg={}",
                m_loggingPrefix,
                audioSeekAccepted ? "yes" : "no",
                cdgSeekAccepted ? "yes" : "no"
            );

            finishCoordinatedSeek(false);
        }

        return;
    }

    if (m_seekPhase == SeekPhase::WaitingForSeek) {

        // Both pipelines have finished seeking and prerolling.
        // They are now ready to resume.

        gint64 audioPos = GST_CLOCK_TIME_NONE;
        gint64 cdgPos = GST_CLOCK_TIME_NONE;

        const gboolean audioOk = gst_element_query_position(
            m_pipeline, GST_FORMAT_TIME, &audioPos
        );

        const gboolean cdgOk = gst_element_query_position(
            m_cdgPipeline, GST_FORMAT_TIME, &cdgPos
        );

        if (audioOk && cdgOk &&
            GST_CLOCK_TIME_IS_VALID(audioPos) &&
            GST_CLOCK_TIME_IS_VALID(cdgPos)) {

            m_logger->info(
                "{} Seek ready: audio={}ms cdg={}ms diff={}ms",
                m_loggingPrefix,
                audioPos / GST_MSECOND,
                cdgPos / GST_MSECOND,
                (audioPos - cdgPos) / GST_MSECOND
            );
        }

        finishCoordinatedSeek(true);
    }
}

void MediaBackend::finishCoordinatedSeek(bool success)
{
    if (m_seekPhase == SeekPhase::Idle)
        return;

    const bool shouldResume = m_resumeAfterSeek;

    m_seekPhase = SeekPhase::Idle;
    m_resumeAfterSeek = false;

    if (!m_pipeline || !m_cdgPipeline)
        return;

    if (success) {
        m_logger->info(
            "{} Coordinated seek completed in {} ms",
            m_loggingPrefix,
            m_seekTimer.elapsed()
        );
    } else {
        m_logger->warn(
            "{} Coordinated seek did not complete successfully",
            m_loggingPrefix
        );
    }

    // Flushing seeks restart the running-time segment at zero.
    if (success)
        m_cdgRunningTime = 0;
    if (shouldResume) {
        prepareCdgPlayback();
    }
}

bool MediaBackend::seekVideoRate(qint64 positionMs)
{
    if (!m_pipeline || positionMs < 0)
        return false;

    const double rate =
        static_cast<double>(m_tempoPercent) / 100.0;

    if (rate <= 0.0)
        return false;

    const gboolean success = gst_element_seek(
        m_pipeline,
        rate,
        GST_FORMAT_TIME,
        static_cast<GstSeekFlags>(
            GST_SEEK_FLAG_FLUSH |
            GST_SEEK_FLAG_ACCURATE
        ),
        GST_SEEK_TYPE_SET,
        static_cast<gint64>(positionMs) * GST_MSECOND,
        GST_SEEK_TYPE_NONE,
        GST_CLOCK_TIME_NONE
    );

    invalidateVideoFrames(false);

    m_logger->info(
        "{} Video playback rate={}x position={}ms accepted={}",
        m_loggingPrefix,
        rate,
        positionMs,
        success ? "yes" : "no"
    );

    if (success) {
        m_appliedVideoRate = rate;
    }

    return success;
}

void MediaBackend::setVolume(const int &volume) {
    m_volume = volume;
    updateVolume();
}

void MediaBackend::setBreakMusicCrossfadeSeconds(double seconds)
{
    m_breakMusicCrossfadeMs = qRound64((std::isfinite(seconds) ? std::clamp(seconds, 0.0, 30.0) : 2.0) * 1000);
    if (m_breakMusicCrossfadeMs == 0)
        finishCrossfade(true);
}

bool MediaBackend::crossfadeTo(const QString &filename, qint64 durationMs)
{
    const QFileInfo file(filename);
    if (m_type != BackgroundMusic || m_state != PlayingState || m_stopAfterFade ||
        m_outgoingPipeline || m_cdgPipeline || !m_pipeline || durationMs <= 0 ||
        !file.isFile() || !file.isReadable())
        return false;

    // Keep the existing DSP and output alive. The new playbin gets the same
    // filters and routing through the normal setup/media-loading path.
    m_outgoingPipeline = std::exchange(m_pipeline, nullptr);
    m_outgoingVolume = std::exchange(m_volumeElement, nullptr);
    m_outgoingEq = std::exchange(m_eq, nullptr);
    m_outgoingTempDir = m_tempDir;
    m_outgoingNormalizationGain = m_normalizationGain;
    m_crossfadeGain = 0.0;
    if (m_playbinVideoActive)
        m_playbinVideoActive->store(false);
    m_pitch = m_scaleTempo = m_panorama = m_audioSink = m_audioBin = m_downmixFilter = nullptr;
    m_activeOutputDevice.clear();
    m_outputDeviceId.clear();
    m_downmixEnabled = false;
    setupPipeline();
    std::vector<QWidget *> surfaces;
    for (const auto &display : m_videoSinks) {
        if (display)
            surfaces.push_back(display);
    }
    setVideoOutputWidgets(surfaces);

    // Loading a crossfade replaces only the foreground track. Preserve the
    // karaoke duck/Stop envelope so neither track jumps in volume.
    const QScopedValueRollback loading(m_loadingCrossfade, true);
    setMedia(filename);
    m_crossfadeGain = 0.0;
    m_pendingCrossfadeMs = std::clamp<qint64>(durationMs, 1, 30000);
    m_crossfadeStartupTimer.start();
    if (m_pipeline)
        g_object_set(m_pipeline, "mute", m_muted, nullptr);
    applyOutputGain(m_fader->volume());
    play();
    return true;
}

void MediaBackend::startCrossfadeRamp()
{
    if (m_crossfadePaused)
        return;
    m_crossfadeStartupTimer.invalidate();
    if (m_crossfadeRamp.state() == QAbstractAnimation::Paused) {
        m_crossfadeRamp.resume();
        return;
    }
    if (!m_outgoingPipeline || m_pendingCrossfadeMs <= 0)
        return;
    auto fadeMs = std::exchange(m_pendingCrossfadeMs, 0);
    gint64 pos = 0, dur = 0;
    if (gst_element_query_position(m_outgoingPipeline, GST_FORMAT_TIME, &pos) &&
        gst_element_query_duration(m_outgoingPipeline, GST_FORMAT_TIME, &dur) && dur > pos)
        fadeMs = std::min(fadeMs, static_cast<qint64>((dur - pos) / GST_MSECOND));
    m_crossfadeRamp.setDuration(static_cast<int>(std::max<qint64>(1, fadeMs)));
    m_crossfadeRamp.setStartValue(0.0);
    m_crossfadeRamp.setEndValue(1.0);
    m_crossfadeRamp.start();
}

void MediaBackend::finishCrossfade(bool preserveStartup)
{
    m_crossfadeRamp.stop();
    m_pendingCrossfadeMs = 0;
    if (!preserveStartup)
        m_crossfadeStartupTimer.invalidate();
    if (m_outgoingPipeline) {
        gst_element_set_state(m_outgoingPipeline, GST_STATE_NULL);
        gst_object_unref(m_outgoingPipeline);
        m_outgoingPipeline = nullptr;
    }
    m_outgoingVolume = m_outgoingEq = nullptr;
    m_outgoingTempDir.reset();
    m_crossfadeGain = 1.0;
    applyOutputGain(m_fader ? m_fader->volume() : 1.0);
}

void MediaBackend::pollOutgoingTrack()
{
    if (m_crossfadeStartupTimer.isValid() && !m_crossfadePaused && m_crossfadeStartupTimer.elapsed() > 5000) {
        failPlayback(tr("The next Break Music track could not start"));
        return;
    }
    if (!m_outgoingPipeline)
        return;
    auto *bus = gst_element_get_bus(m_outgoingPipeline);
    bool ended = false;
    for (int i = 0; bus && i < 100; ++i) {
        auto *message = gst_bus_pop(bus);
        if (!message)
            break;
        ended |= GST_MESSAGE_TYPE(message) == GST_MESSAGE_EOS || GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR;
        gst_message_unref(message);
    }
    if (bus)
        gst_object_unref(bus);
    if (ended)
        finishCrossfade(true);
}

void MediaBackend::stop(const bool &skipFade) {
    m_karaokeIntroFade.reset();
    if (m_fade && !skipFade && m_state == PlayingState) {
        m_stopAfterFade = true;
        m_fader->fadeOut(false);
    } else {
        m_fader->immediateOut();
        rawStop();
    }
}

void MediaBackend::failPlayback(const QString &message)
{
    if (std::exchange(m_playbackFailed, true))
        return;
    rawStop();
    emit audioError(message);
}

void MediaBackend::rawStop() {
    QElapsedTimer stopTimer;
    stopTimer.start();
    ++*m_cdgStateRevision;
    m_deferredControls.clear();
    m_stateChangePosition = 0;
    m_stateChangeDuration = 0;
    m_cdgStartPending = false;
    m_cdgRunningTime = 0;
    m_cdgGraphicsFinished = false;
    m_silenceDetectedEmitted = false;
    m_karaokeIntroFade.reset();
    resetSilenceDetection();
    // Invalidate queued frames before waiting for the streaming threads to stop.
    invalidateVideoFrames(true);
    m_stopAfterFade = false;
    if (!m_loadingCrossfade) {
        finishCrossfade();
        m_fader->immediateOut();
    }
    cancelAudioNormalization();
    m_normalizationRamp.stop();
    m_normalizationGain = 1.0;
    // Prevent outstanding seek from restarting an old song.
    m_seekPhase = SeekPhase::Idle;
    m_resumeAfterSeek = false;
    m_cdgTempoTimer.stop();
    m_videoTempoTimer.stop();

    if (m_pipeline && !m_cdgStateBusy) {
        gst_element_set_state(m_pipeline, GST_STATE_NULL);
    }

    if (m_cdgPipeline && !m_cdgStateBusy) {
        gst_element_set_state(m_cdgPipeline, GST_STATE_NULL);
    }
    // Return ownership of timing to GStreamer for subsequent single-pipeline media.
    if (m_pipeline && !m_cdgStateBusy)
        gst_element_set_start_time(m_pipeline, 0);
    if (m_cdgPipeline && !m_cdgStateBusy)
        gst_element_set_start_time(m_cdgPipeline, 0);
    m_state = StoppedState;
    for (const auto &display : m_videoSinks) {
        if (display) {
            display->clearFrame();
        }
    }

    m_cdgTempoTimer.stop();
    m_cdgSyncTimer.invalidate();
    m_lastCdgSyncCheckMs = -1;
    m_lastCdgCorrectionMs = -1;
    if (stopTimer.elapsed() >= 50)
        m_logger->warn("{} Playback cleanup on UI thread took {}ms", m_loggingPrefix, stopTimer.elapsed());
    // A cancelled CDG state request finishes native cleanup in its worker.
    m_stopCompletionPending = m_cdgStateBusy;
    emit stateChanged(m_state);
    if (!m_stopCompletionPending)
        emit stopCompleted();
}

void MediaBackend::setPitchShift(const int &pitchShift) {
    m_pitchShift = pitchShift;
    emit pitchChanged(m_pitchShift);
    if (m_pitch) {
        double ratio = pow(1.0594630943592953, pitchShift);
        g_object_set(G_OBJECT(m_pitch), "pitch", ratio, nullptr);
    }
}

void MediaBackend::setSuppressedForKaraoke(bool suppressed, bool crossfade)
{
    if (m_type != BackgroundMusic || m_suppressedForKaraoke == suppressed)
        return;
    m_suppressedForKaraoke = suppressed;
    // A handoff must not interrupt a host's Break Music Stop.
    if (m_stopAfterFade)
        return;

    if (suppressed) {
        if (crossfade)
            fadeOut(false);
        else
            fadeOutImmediate();
    } else {
        if (crossfade)
            fadeIn(false);
        else
            fadeInImmediate();
    }
}

void MediaBackend::scheduleKaraokeIntroFade(qint64 onsetMs, qint64 silenceMs, bool fadeBreakMusic)
{
    const qint64 fadeMs = fadeBreakMusic ? AudioFader::fullFadeDurationMs : 0;
    m_karaokeIntroFade = KaraokeIntroFade{onsetMs, fadeMs + silenceMs};
}

void MediaBackend::fadeOut(const bool &waitForFade) {
    m_stopAfterFade = false;
    if (m_fade)
        m_fader->fadeOut(waitForFade);
    else
        m_fader->immediateOut();
}

void MediaBackend::fadeIn(const bool &waitForFade) {
    m_stopAfterFade = false;
    if (m_fade)
        m_fader->fadeIn(waitForFade);
    else
        m_fader->immediateIn();
}

void MediaBackend::fadeInImmediate() {
    m_stopAfterFade = false;
    m_fader->immediateIn();
}

void MediaBackend::fadeOutImmediate() {
    m_stopAfterFade = false;
    m_fader->immediateOut();
}

void MediaBackend::setTempo(const int &percent)
{
    if (deferControl([this, percent] { setTempo(percent); }))
        return;
    if (percent <= 0)
        return;

    // Capture CDG's actual position before changing its rate.
    gint64 cdgPosition = GST_CLOCK_TIME_NONE;
    bool haveCdgPosition = false;

    m_tempoPercent = percent;

    // Update audio tempo through SoundTouch.
    if (m_pitch) {
        const double audioTempo =
            m_rateControlledVideo
                ? 1.0
                : static_cast<double>(percent) / 100.0;

        g_object_set(
            G_OBJECT(m_pitch),
            "tempo",
            audioTempo,
            nullptr
        );
    }

    // Update video playback rate through GStreamer.
    if (m_rateControlledVideo) {
        // MP4: change audio and video together.
        m_cdgTempoTimer.stop();

        if (m_state == PlayingState ||
            m_state == PausedState) {
            m_videoTempoTimer.start();
        }
    } else {
        // MP3+G: preserve the existing debounced CDG behavior.
        m_videoTempoTimer.stop();

        if (m_cdgPipeline &&
            (m_state == PlayingState ||
             m_state == PausedState)) {
            m_cdgTempoTimer.start();
        }
    }

    // Change CDG playback rate at its current position,
    // not at the audio pipeline's reported position.
    if (haveCdgPosition &&
        GST_CLOCK_TIME_IS_VALID(cdgPosition)) {

        const gboolean success = gst_element_seek(
            m_cdgPipeline,
            percent / 100.0,
            GST_FORMAT_TIME,
            static_cast<GstSeekFlags>(
                GST_SEEK_FLAG_FLUSH |
                GST_SEEK_FLAG_ACCURATE
            ),
            GST_SEEK_TYPE_SET,
            cdgPosition,
            GST_SEEK_TYPE_NONE,
            GST_CLOCK_TIME_NONE
        );

        invalidateVideoFrames(false);

        m_logger->info(
            "{} CDG tempo changed to {}% at {} ms (success: {})",
            m_loggingPrefix,
            percent,
            cdgPosition / GST_MSECOND,
            success ? "yes" : "no"
        );
    }
}

void MediaBackend::setMplxMode(const int &mode) {
    m_mplxMode = mode;
    updateAudioFilters();
}

void MediaBackend::setEqBypass(const bool &bypass) {
    m_eqBypass = bypass;
    updateAudioFilters();
}

void MediaBackend::setEqLevel(const int &band, const int &level) {
    if (band >= 0 && band < 10) {
        m_eqLevels[band] = level;
        updateAudioFilters();
    }
}

void MediaBackend::setAudioNormalizationEnabled(bool enabled)
{
    if ((m_type != Karaoke && m_type != BackgroundMusic) || m_normalizeAudio == enabled)
        return;
    m_normalizeAudio = enabled;
    if (!enabled) {
        cancelAudioNormalization();
        rampAudioNormalization(1.0);
    } else if (m_state == PlayingState || m_state == PausedState || m_cdgStartPending) {
        startAudioNormalization();
    }
}

void MediaBackend::startAudioNormalization(bool beforePlayback)
{
    if (!m_normalizeAudio || !m_volumeElement || m_normalizationPath.isEmpty() ||
        m_normalizationCancelled || m_normalizationAnalyzed)
        return;

    const auto libraryPath = QSqlDatabase::contains()
        ? QSqlDatabase::database(QSqlDatabase::defaultConnection, false).databaseName() : QString{};
    if (const auto gain = okj::cachedTrackGain(libraryPath, m_normalizationKey)) {
        m_normalizationAnalyzed = true;
        if (beforePlayback) {
            m_normalizationRamp.stop();
            m_normalizationGain = *gain;
            applyOutputGain(m_fader->volume());
        } else {
            rampAudioNormalization(*gain);
        }
        return;
    }

    const auto cacheGeneration = okj::trackGainCacheGeneration();
    const auto cancelled = std::make_shared<std::atomic_bool>(false);
    m_normalizationCancelled = cancelled;
    auto *watcher = new QFutureWatcher<std::optional<double>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancelled, libraryPath, cacheGeneration] {
        const auto gain = watcher->result();
        watcher->deleteLater();
        if (m_normalizationCancelled != cancelled)
            return;
        m_normalizationCancelled.reset();
        m_normalizationAnalyzed = true;
        if (gain) {
            rampAudioNormalization(*gain);
            okj::cacheTrackGain(libraryPath, m_normalizationKey, *gain, cacheGeneration);
        }
    });
    watcher->setFuture(QtConcurrent::run(
        [path = m_normalizationPath, temporaryFiles = m_tempDir, cancelled] {
            // Keep any extracted audio alive until the analysis pipeline closes it.
            return okj::analyzeTrackGain(path, *cancelled);
        }));
}

void MediaBackend::cancelAudioNormalization()
{
    if (m_normalizationCancelled) {
        m_normalizationCancelled->store(true);
        m_normalizationCancelled.reset();
    }
    m_normalizationAnalyzed = false;
}

void MediaBackend::rampAudioNormalization(double gain)
{
    m_normalizationRamp.stop();
    m_normalizationRamp.setStartValue(m_normalizationGain);
    m_normalizationRamp.setEndValue(gain);
    m_normalizationRamp.start();
}

void MediaBackend::applyOutputGain(double fadeMultiplier)
{
    const double volume = m_muted ? 0.0 : m_volume / 100.0 * fadeMultiplier;
    if (m_volumeElement)
        g_object_set(m_volumeElement, "volume", volume * m_normalizationGain * m_crossfadeGain, nullptr);
    if (m_outgoingVolume)
        g_object_set(m_outgoingVolume, "volume", volume * m_outgoingNormalizationGain * (1.0 - m_crossfadeGain), nullptr);
}

void MediaBackend::updateVolume() {
    if (m_type == VideoPreview) {
        if (m_pipeline)
            g_object_set(m_pipeline, "volume", m_volume / 100.0, nullptr);
        emit volumeChanged(m_volume);
        return;
    }
    if (!m_volumeElement) return;
    applyOutputGain(m_fader ? m_fader->volume() : 1.0);
    emit volumeChanged(m_volume);
}

void MediaBackend::updateAudioFilters() {
    if (m_outgoingEq) {
        for (int i = 0; i < 10; ++i) {
            const auto name = QByteArray("band") + QByteArray::number(i);
            g_object_set(m_outgoingEq, name.constData(), m_eqBypass ? 0.0 : double(m_eqLevels[i]), nullptr);
        }
    }
    if (m_panorama) {
        if (m_mplxMode == Multiplex_LeftChannel) {
            g_object_set(G_OBJECT(m_panorama), "panorama", -1.0, nullptr);
        } else if (m_mplxMode == Multiplex_RightChannel) {
            g_object_set(G_OBJECT(m_panorama), "panorama", 1.0, nullptr);
        } else {
            g_object_set(G_OBJECT(m_panorama), "panorama", 0.0, nullptr);
        }
    }
    
    if (m_eq) {
        if (m_eqBypass) {
            for (int i=0; i<10; i++) {
                gchar name[16];
                g_snprintf(name, sizeof(name), "band%d", i);
                g_object_set(G_OBJECT(m_eq), name, 0.0, nullptr);
            }
        } else {
            for (int i=0; i<10; i++) {
                gchar name[16];
                g_snprintf(name, sizeof(name), "band%d", i);
                g_object_set(G_OBJECT(m_eq), name, (double)m_eqLevels[i], nullptr);
            }
        }
    }

    // Diagnostic: log the actual EQ band 5 gain to verify that the GStreamer element is receiving the correct values.
    if (m_eq) {
        double actualGain = 0.0;

        g_object_get(
            G_OBJECT(m_eq),
            "band5",
            &actualGain,
            nullptr
        );

        m_logger->info(
            "{} EQ diagnostic: bypass={} requestedBand5={} actualBand5={}",
            m_loggingPrefix,
            m_eqBypass,
            m_eqLevels[5],
            actualGain
        );
    }
}
