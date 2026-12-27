#include "mediabackend.h"
#include "audiooutputguard.h"

#include <QScopeGuard>
#include <algorithm>
#include <utility>

namespace {
using Output = MediaBackend::AudioOutputDevice;

// Keep the provider's device alive until its element has been created. A
// second probe could have different ordering after a USB reconnection.
struct Outputs {
    GstDeviceMonitor *monitor = gst_device_monitor_new();
    GList *devices = gst_device_monitor_add_filter(monitor, "Audio/Sink", nullptr)
        ? gst_device_monitor_get_devices(monitor) : nullptr;

    ~Outputs()
    {
        g_list_free_full(devices, gst_object_unref);
        gst_object_unref(monitor);
    }

    static Output describe(GstDevice *device)
    {
        auto *name = gst_device_get_display_name(device);
        Output result{{}, QString::fromUtf8(name)};
        g_free(name);
        if (auto *properties = gst_device_get_properties(device)) {
            result.id = QString::fromUtf8(gst_structure_get_string(properties, "unique-id"));
            gboolean isDefault = FALSE;
            gst_structure_get_boolean(properties, "is-default", &isDefault);
            result.isDefault = isDefault;
            gst_structure_free(properties);
        }
        return result;
    }

    GstElement *create(const Output &request, Output &resolved, QString &error) const
    {
        GstDevice *match = nullptr;
        for (auto *entry = devices; entry; entry = entry->next) {
            auto *device = GST_DEVICE(entry->data);
            const auto output = describe(device);
            if (request.id.isEmpty() ? output.name != request.name : output.id != request.id)
                continue;
            if (match) {
                error = MediaBackend::tr("Multiple outputs match. Select the intended device in Settings.");
                return nullptr;
            }
            resolved = output;
            match = device;
        }
        if (!match) {
            error = MediaBackend::tr("The selected audio device is unavailable.");
            return nullptr;
        }
        auto *sink = gst_device_create_element(match, nullptr);
        if (!sink) {
            error = MediaBackend::tr("Could not create the selected audio output.");
            return nullptr;
        }
        const auto id = QString::fromUtf8(okj::audioSinkDeviceId(sink));
        if (resolved.id.isEmpty())
            resolved.id = id;
        bool mismatch = id != resolved.id;
#ifdef Q_OS_MACOS
        // Never let an unbound osxaudiosink choose the default on open.
        mismatch |= id.isEmpty();
#endif
        if (mismatch) {
            gst_object_unref(sink);
            error = MediaBackend::tr("Could not verify the selected audio device ID.");
            return nullptr;
        }
        return sink;
    }
};
}

QList<MediaBackend::AudioOutputDevice> MediaBackend::outputDevices()
{
    QList<AudioOutputDevice> list;
    Outputs outputs;
    for (auto *entry = outputs.devices; entry; entry = entry->next) {
        auto device = Outputs::describe(GST_DEVICE(entry->data));
        if (!device.name.isEmpty() && device.name != "Default")
            list.append(device);
    }
    return list;
}

QStringList MediaBackend::getOutputDevices(QStringList *defaultOutputs)
{
    QStringList names{"Default"};
    for (const auto &device : outputDevices()) {
        names.append(device.name);
        if (defaultOutputs && device.isDefault)
            defaultOutputs->append(device.name);
    }
    return names;
}

QList<MediaBackend::AudioOutputDevice> MediaBackend::previewOutputDevices(const QStringList &activeOutputs)
{
    Settings settings;
    auto choices = outputDevices();
    const QList<AudioOutputDevice> saved{
        {settings.audioOutputDeviceId(), settings.audioOutputDevice()},
        {settings.effectiveAudioOutputDeviceBmId(), settings.effectiveAudioOutputDeviceBm()}};
    const bool reserveDefault = activeOutputs.contains("Default") ||
        std::any_of(saved.begin(), saved.end(), [](const Output &device) { return device.name == "Default"; });
    if (reserveDefault && std::none_of(choices.begin(), choices.end(), [](const Output &device) { return device.isDefault; }))
        return {};
    choices.removeIf([&](const Output &device) {
        if ((reserveDefault && device.isDefault) || activeOutputs.contains(device.name))
            return true;
        return std::any_of(saved.begin(), saved.end(), [&](const Output &reserved) {
            return reserved.id.isEmpty() ? reserved.name == device.name : reserved.id == device.id;
        });
    });
    return choices;
}

QStringList MediaBackend::getPreviewOutputDevices(const QStringList &activeOutputs)
{
    QStringList names;
    for (const auto &output : previewOutputDevices(activeOutputs))
        names.append(output.name);
    return names;
}

void MediaBackend::setAudioOutputDevice(const QString &deviceName, bool applyImmediately)
{
    const auto id = m_requestedOutput.name == deviceName ? m_requestedOutput.id : QString{};
    setAudioOutputDevice(AudioOutputDevice{id, deviceName}, applyImmediately);
}

void MediaBackend::setAudioOutputDevice(const AudioOutputDevice &device, bool applyImmediately)
{
    m_requestedOutput = device;
    m_logger->info("{} Requested audio output '{}' uid='{}'", m_loggingPrefix,
                   device.name.toStdString(), device.id.toStdString());
    if (applyImmediately && !m_recovery)
        applyAudioOutputDevice();
}

void MediaBackend::saveResolvedOutput()
{
    // Only migrate the saved selection that produced this request. Do not
    // overwrite a pending settings change or the independent Break Music route.
    const auto &name = m_requestedOutput.name;
    const auto &id = m_requestedOutput.id;
    if (id.isEmpty())
        return;
    if (m_type == Karaoke || (m_type == BackgroundMusic && m_settings.audioOutputBmFollowsKaraoke())) {
        if (m_settings.audioOutputDevice() == name && m_settings.audioOutputDeviceId().isEmpty())
            m_settings.setAudioOutputDevice(name, id);
    } else if (m_type == BackgroundMusic) {
        if (m_settings.audioOutputDeviceBm() == name && m_settings.audioOutputDeviceBmId().isEmpty())
            m_settings.setAudioOutputDeviceBm(name, id);
    } else if (m_type == SFX) {
        if (m_settings.audioOutputDeviceSfx() == name && m_settings.audioOutputDeviceSfxId().isEmpty())
            m_settings.setAudioOutputDeviceSfx(name, id);
    } else if (m_settings.previewAudioOutputDevice() == name && m_settings.previewAudioOutputDeviceId().isEmpty()) {
        m_settings.setPreviewAudioOutputDevice(name, id);
    }
}

bool MediaBackend::hasPreviewAudioOutput() const
{
    return m_type == VideoPreview && !m_activeOutputDevice.isEmpty();
}

bool MediaBackend::applyAudioOutputDevice()
{
    m_routeError.clear();
    if (!m_pipeline || !m_audioBinReady) {
        m_routeError = tr("The audio playback components could not be initialized.");
        return false;
    }

    // A change in Settings takes effect on the next open, never by unlinking
    // the live sink. The guard continues to protect the current route.
    if (m_cdgStateBusy)
        return true;
    GstState current, pending;
    gst_element_get_state(m_pipeline, &current, &pending, 0);
    if (current != GST_STATE_NULL || pending > GST_STATE_NULL) {
        if (m_recovery || (m_state == StoppedState && !m_cdgStartPending &&
            (m_activeOutputDevice != m_requestedOutput.name || m_outputDeviceId != m_requestedOutput.id))) {
            m_routeError = tr("The previous audio output has not closed. Retry or stop playback.");
            return false;
        }
        return true;
    }

    const bool preview = m_type == VideoPreview;
    const bool useDefault = !preview && m_requestedOutput.name == "Default" && m_requestedOutput.id.isEmpty();
    const bool noSelection = m_requestedOutput.name.isEmpty() || m_requestedOutput.name == "0";
    // Either player may have pinned a previously unavailable legacy name
    // since startup when Break Music follows Karaoke.
    if (!noSelection && !useDefault && m_requestedOutput.id.isEmpty() &&
        (m_type == Karaoke || (m_type == BackgroundMusic && m_settings.audioOutputBmFollowsKaraoke())) &&
        m_settings.audioOutputDevice() == m_requestedOutput.name)
        m_requestedOutput.id = m_settings.audioOutputDeviceId();
    if (preview && noSelection && m_activeOutputDevice.isEmpty() && !m_outputGuard)
        return true; // setupPipeline installed a synchronized fakesink.

    if (!noSelection && m_activeOutputDevice == m_requestedOutput.name &&
        m_outputDeviceId == m_requestedOutput.id && (!m_outputGuard || m_outputGuard->check())) {
        if (m_outputDeviceId.isEmpty())
            return true;

        // osxaudiosink clears both device properties on READY -> NULL.
        const auto id = m_outputDeviceId.toUtf8();
        if (okj::audioSinkDeviceId(m_audioSink) != id)
            g_object_set(m_audioSink, "unique-id", id.constData(), nullptr);
        if (okj::audioSinkDeviceId(m_audioSink) == id)
            return true;
    }

    AudioOutputDevice resolved = m_requestedOutput;
    GstElement *replacement = nullptr;
    if (useDefault) {
        replacement = gst_element_factory_make("autoaudiosink", nullptr);
    } else if (noSelection || m_requestedOutput.name == "Default") {
        m_routeError = tr("Choose an audio output before starting playback.");
    } else {
        replacement = Outputs{}.create(m_requestedOutput, resolved, m_routeError);
    }

    if (!replacement && preview) {
        resolved = {};
        replacement = gst_element_factory_make("fakesink", nullptr);
        if (replacement)
            g_object_set(replacement, "sync", TRUE, nullptr);
        setMuted(true);
    }
    if (!replacement) {
        if (m_routeError.isEmpty())
            m_routeError = tr("Could not create the audio output.");
        return false;
    }

    gst_object_ref_sink(replacement);
    const auto cleanup = qScopeGuard([&] { gst_object_unref(replacement); });
    std::shared_ptr<okj::AudioOutputGuard> guard;
    if (!resolved.id.isEmpty()) {
        guard = okj::guardAudioOutput(replacement, resolved.id.toUtf8(), resolved.name, m_objName, m_logger);
        if (!guard || !guard->check()) {
            m_routeError = guard ? guard->failure() : tr("Could not protect the selected audio output.");
            return false;
        }
    }
    if (preview) {
        g_object_set(m_pipeline, "audio-sink", replacement, nullptr);
    } else {
        auto *upstream = gst_bin_get_by_name(GST_BIN(m_audioBin), "output_resample");
        if (!upstream || !gst_bin_add(GST_BIN(m_audioBin), replacement)) {
            gst_clear_object(&upstream);
            m_routeError = tr("Could not attach the selected audio output.");
            return false;
        }
        gst_element_unlink(upstream, m_audioSink);
        const bool linked = gst_element_link(upstream, replacement);
        if (linked) {
            gst_bin_remove(GST_BIN(m_audioBin), m_audioSink);
        } else {
            gst_bin_remove(GST_BIN(m_audioBin), replacement);
            m_audioBinReady = gst_element_link(upstream, m_audioSink);
        }
        gst_object_unref(upstream);
        if (!linked) {
            m_routeError = tr("Could not link the selected audio output.");
            return false;
        }
    }
    m_audioSink = replacement;
    m_outputGuard = std::move(guard);
    m_outputDeviceId = resolved.id;
    m_activeOutputDevice = resolved.name;
    m_requestedOutput.id = resolved.id;
    saveResolvedOutput();
    m_requestedOutput.name = resolved.name;
    m_logger->info("{} Audio output: {} uid='{}' (linked)", m_loggingPrefix,
                   resolved.name.toStdString(), resolved.id.toStdString());
    return true;
}

bool MediaBackend::ensureAudioOutput()
{
    if (!applyAudioOutputDevice()) {
        holdForAudioOutput(m_routeError);
        return false;
    }
    return checkAudioOutputs(true);
}

bool MediaBackend::checkAudioOutputs(bool opening)
{
    if (m_cdgStateBusy || (m_recovery && !m_recovery->retrying))
        return true;
    for (const auto &guard : {m_outputGuard, m_outgoingGuard}) {
        if (guard && !guard->check()) {
            if (opening || m_playRequested || m_state == PlayingState || m_state == PausedState ||
                m_seekPhase != SeekPhase::Idle)
                holdForAudioOutput(guard->failure());
            return false;
        }
    }
    return true;
}

void MediaBackend::audioOutputsChanged()
{
    m_logger->info("{} System audio outputs changed, active '{}' uid='{}', requested '{}' uid='{}'",
                   m_loggingPrefix, m_activeOutputDevice.toStdString(), m_outputDeviceId.toStdString(),
                   m_requestedOutput.name.toStdString(), m_requestedOutput.id.toStdString());
    // Device discovery opens every Core Audio device. The per-sink listener
    // tracks the selected device independently, even for short disconnects.
    checkAudioOutputs();
}

void MediaBackend::logAudioWarning(GstMessage *message, bool outgoing)
{
    GError *error = nullptr;
    gchar *debug = nullptr;
    if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR)
        gst_message_parse_error(message, &error, &debug);
    else
        gst_message_parse_warning(message, &error, &debug);
    m_logger->warn("{} {}{} from {}: {} ({})", m_loggingPrefix, outgoing ? "Outgoing " : "",
                   GST_MESSAGE_TYPE_NAME(message), GST_OBJECT_NAME(message->src),
                   error ? error->message : "unknown", debug ? debug : "no details");
    g_clear_error(&error);
    g_free(debug);
}

void MediaBackend::holdForAudioOutput(const QString &reason)
{
    if (m_outputGuard)
        m_outputGuard->block();
    if (m_outgoingGuard)
        m_outgoingGuard->block();
    if (m_type == SFX || m_type == VideoPreview || m_stopAfterFade) {
        m_logger->error("{} Output '{}' blocked: {}", m_loggingPrefix,
                        m_requestedOutput.name.toStdString(), reason.toStdString());
        failPlayback(reason);
        return;
    }

    // Keep the media, prepared ZIP directory, DSP, queue and recording session.
    // Only close the native outputs. Emitting Stopped here would advance rotation
    // and release Break Music before the host can recover the track.
    if (!m_recovery) {
        const auto saved = m_seekPhase == SeekPhase::Idle ? std::max(position(), m_lastPositionMs) : m_seekTargetMs;
        m_recovery = OutputRecovery{saved, std::max(duration(), m_lastDuration), m_playRequested, reason};
    }
    m_recovery->reason = reason;
    m_recovery->retrying = false;
    m_logger->error("{} Holding at {}ms, active '{}' uid='{}', requested '{}' uid='{}': {}",
                    m_loggingPrefix, m_recovery->position, m_activeOutputDevice.toStdString(),
                    m_outputDeviceId.toStdString(), m_requestedOutput.name.toStdString(),
                    m_requestedOutput.id.toStdString(), reason.toStdString());
    ++*m_cdgStateRevision;
    m_deferredControls.clear();
    m_cdgStartPending = false;
    m_resumeAfterSeek = false;
    m_seekPhase = SeekPhase::Idle;
    m_cdgRunningTime = 0;
    m_cdgGraphicsFinished = false;
    m_videoTempoTimer.stop();
    m_cdgTempoTimer.stop();
    resetSilenceDetection();
    invalidateVideoFrames(true);
    m_fader->immediateOut();
    finishCrossfade();
    for (auto *pipeline : {m_pipeline, m_cdgPipeline}) {
        if (pipeline) {
            gst_element_set_state(pipeline, GST_STATE_NULL);
            gst_element_set_start_time(pipeline, 0);
        }
    }
    m_activeOutputDevice.clear();
    m_outputDeviceId.clear();
    m_state = PausedState;
    emit stateChanged(m_state);
    if (m_recovery)
        emit audioOutputLost(m_requestedOutput.name, reason);
}

void MediaBackend::retryAudioOutput()
{
    if (!m_recovery || m_recovery->retrying || m_cdgStateBusy)
        return;
    m_logger->info("{} Retrying output '{}' uid='{}' at {}ms", m_loggingPrefix,
                   m_requestedOutput.name.toStdString(), m_requestedOutput.id.toStdString(),
                   m_recovery->position);
    m_recovery->retrying = true;
    if (!ensureAudioOutput())
        return;
    startAudioNormalization(true);
    // A new output has no segment. Preroll silently and seek before allowing
    // Playing, including for single-pipeline video and Break Music.
    if (!(m_frameGeneration.load() & 1))
        ++m_frameGeneration;
    m_seekTargetMs = m_recovery->position;
    m_seekPhase = SeekPhase::WaitingForPause;
    m_seekTimer.start();
    if (m_cdgPipeline)
        requestCdgState(GST_STATE_PAUSED);
    else if (gst_element_set_state(m_pipeline, GST_STATE_PAUSED) == GST_STATE_CHANGE_FAILURE)
        holdForAudioOutput(tr("Could not reopen the selected audio output."));
}
