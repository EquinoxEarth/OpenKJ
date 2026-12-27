#include "zipfilepath.h"
#include "mediabackend.h"
#include "audiofader.h"
#include "audionormalization.h"
#include "dlgvideopreview.h"
#include "mediapreparation.h"
#include "librarynormalizationscan.h"
#include "xbrz.h"
#include "recordingmix.h"
#include <QtEndian>
#include <cmath>
#include <numbers>
#include <QApplication>
#include <QDataStream>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QPainter>
#include <QSlider>
#include <QSignalSpy>
#include <QPointer>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QtConcurrent/QtConcurrentRun>
#include <QUuid>
#include <cstdio>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <spdlog/sinks/callback_sink.h>
#include <zip.h>

std::ostream &operator<<(std::ostream &stream, const QString &text)
{
    return stream << text.toStdString();
}

// Virtual devices exercise routing without opening the host's audio hardware.
struct TestAudioDevice { GstDevice parent; };
struct TestAudioDeviceClass { GstDeviceClass parent; };
G_DEFINE_TYPE(TestAudioDevice, test_audio_device, GST_TYPE_DEVICE)
static QStringList created;
static std::atomic_int silentPreviewBuffers{0};
static std::atomic_int audiblePreviewBuffers{0};
static std::atomic_int selectedOutputOpens{0};

struct StereoCapture {
    struct Peaks {
        int left{0};
        int right{0};
        int difference{0};
    };
    static constexpr gsize framesPerSecond = 48000;
    static constexpr gsize margin = framesPerSecond / 4;
    Peaks leftTone;
    Peaks rightTone;
    gsize frames{0};
    std::atomic_bool complete{false};
};
static StereoCapture *nextStereoCapture{nullptr};

// Match the CoreAudio sink lifecycle without needing a physical output.
struct TestAudioSink { GstBin parent; gchar *deviceId; };
struct TestAudioSinkClass { GstBinClass parent; };
G_DEFINE_TYPE(TestAudioSink, test_audio_sink, GST_TYPE_BIN)

static void test_audio_sink_class_init(TestAudioSinkClass *klass)
{
    auto *objectClass = G_OBJECT_CLASS(klass);
    objectClass->set_property = +[](GObject *object, guint, const GValue *value, GParamSpec *) {
        auto *sink = reinterpret_cast<TestAudioSink *>(object);
        g_free(sink->deviceId);
        sink->deviceId = g_value_dup_string(value);
    };
    objectClass->get_property = +[](GObject *object, guint, GValue *value, GParamSpec *) {
        g_value_set_string(value, reinterpret_cast<TestAudioSink *>(object)->deviceId);
    };
    objectClass->finalize = +[](GObject *object) {
        g_free(reinterpret_cast<TestAudioSink *>(object)->deviceId);
        G_OBJECT_CLASS(test_audio_sink_parent_class)->finalize(object);
    };
    g_object_class_install_property(objectClass, 1, g_param_spec_string("unique-id", "Device ID", "Selected output",
        nullptr, static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS)));
    GST_ELEMENT_CLASS(klass)->change_state = +[](GstElement *element, GstStateChange transition) {
        auto *sink = reinterpret_cast<TestAudioSink *>(element);
        if (transition == GST_STATE_CHANGE_READY_TO_NULL)
            g_clear_pointer(&sink->deviceId, g_free);
        if (transition == GST_STATE_CHANGE_NULL_TO_READY && sink->deviceId)
            ++selectedOutputOpens;
        return GST_ELEMENT_CLASS(test_audio_sink_parent_class)->change_state(element, transition);
    };
}

static void test_audio_sink_init(TestAudioSink *) {}

static void capturePreviewAudio(GstElement *, GstBuffer *buffer, GstPad *, gpointer)
{
    GstMapInfo data;
    if (!gst_buffer_map(buffer, &data, GST_MAP_READ))
        return;
    const bool silent = std::all_of(data.data, data.data + data.size, [](guint8 byte) { return byte == 0; });
    gst_buffer_unmap(buffer, &data);
    ++(silent ? silentPreviewBuffers : audiblePreviewBuffers);
}

static void captureStereoAudio(GstElement *, GstBuffer *buffer, GstPad *, gpointer userData)
{
    auto &capture = *static_cast<StereoCapture *>(userData);
    GstMapInfo data;
    if (!gst_buffer_map(buffer, &data, GST_MAP_READ))
        return;
    for (gsize offset = 0; offset + 4 <= data.size; offset += 4, ++capture.frames) {
        const gsize phase = capture.frames % StereoCapture::framesPerSecond;
        if (phase < StereoCapture::margin || phase >= StereoCapture::framesPerSecond - StereoCapture::margin)
            continue;
        auto &peaks = capture.frames < StereoCapture::framesPerSecond ? capture.leftTone : capture.rightTone;
        const int left = qFromLittleEndian<qint16>(data.data + offset);
        const int right = qFromLittleEndian<qint16>(data.data + offset + 2);
        peaks.left = std::max(peaks.left, std::abs(left));
        peaks.right = std::max(peaks.right, std::abs(right));
        peaks.difference = std::max(peaks.difference, std::abs(left - right));
    }
    gst_buffer_unmap(buffer, &data);
    capture.complete = capture.frames >= 2 * StereoCapture::framesPerSecond - StereoCapture::margin;
}

static GstElement *createOutput(GstDevice *device, const gchar *name)
{
    auto *displayName = gst_device_get_display_name(device);
    created.append(QString::fromUtf8(displayName));
    auto *props = gst_device_get_properties(device);
    auto *output = GST_ELEMENT(g_object_new(test_audio_sink_get_type(), "name", name,
                                           "unique-id", gst_structure_get_string(props, "unique-id"), nullptr));
    gst_structure_free(props);
    g_free(displayName);
    auto *sink = gst_element_factory_make("fakesink", name);
    g_object_set(sink, "sync", TRUE, nullptr);
    if (created.last() == "Test USB") {
        g_object_set(sink, "signal-handoffs", TRUE, nullptr);
        g_signal_connect(sink, "handoff", G_CALLBACK(capturePreviewAudio), nullptr);
    }
    gst_bin_add(GST_BIN(output), sink);
    auto *input = sink;
    if (auto *capture = std::exchange(nextStereoCapture, nullptr)) {
        auto *filter = gst_element_factory_make("capsfilter", nullptr);
        auto *caps = gst_caps_from_string("audio/x-raw,format=S16LE,rate=48000,channels=2");
        g_object_set(filter, "caps", caps, nullptr);
        gst_caps_unref(caps);
        gst_bin_add(GST_BIN(output), filter);
        gst_element_link(filter, sink);
        g_object_set(sink, "signal-handoffs", TRUE, "sync", FALSE, nullptr);
        g_signal_connect(sink, "handoff", G_CALLBACK(captureStereoAudio), capture);
        input = filter;
    }
    auto *pad = gst_element_get_static_pad(input, "sink");
    gst_element_add_pad(output, gst_ghost_pad_new("sink", pad));
    gst_object_unref(pad);
    return output;
}
static void test_audio_device_class_init(TestAudioDeviceClass *klass)
{
    GST_DEVICE_CLASS(klass)->create_element = createOutput;
}
static void test_audio_device_init(TestAudioDevice *) {}

struct TestAudioProvider { GstDeviceProvider parent; };
struct TestAudioProviderClass { GstDeviceProviderClass parent; };
G_DEFINE_TYPE(TestAudioProvider, test_audio_provider, GST_TYPE_DEVICE_PROVIDER)
static bool connected = true;
static bool duplicateUsb = false;
static GList *probeOutputs(GstDeviceProvider *)
{
    GList *devices = nullptr;
    auto *caps = gst_caps_from_string("audio/x-raw");
    if (connected) {
        for (const auto *id : {"speakers", "usb-one", "usb-two"}) {
            if (!duplicateUsb && qstrcmp(id, "usb-two") == 0)
                continue;
            const bool speakers = qstrcmp(id, "speakers") == 0;
            const auto *name = speakers ? "Test Speakers" : "Test USB";
            auto *properties = gst_structure_new("test-output", "unique-id", G_TYPE_STRING, id,
                                                 "is-default", G_TYPE_BOOLEAN, speakers, nullptr);
            auto *device = GST_DEVICE(g_object_new(test_audio_device_get_type(),
                "display-name", name, "device-class", "Audio/Sink", "caps", caps,
                "properties", properties, nullptr));
            gst_structure_free(properties);
            devices = g_list_append(devices, gst_object_ref_sink(device));
        }
    }
    auto *input = GST_DEVICE(g_object_new(test_audio_device_get_type(),
        "display-name", "Test Microphone", "device-class", "Audio/Source", "caps", caps, nullptr));
    gst_caps_unref(caps);
    return g_list_append(devices, gst_object_ref_sink(input));
}
static void test_audio_provider_class_init(TestAudioProviderClass *klass)
{
    auto *provider = GST_DEVICE_PROVIDER_CLASS(klass);
    provider->probe = probeOutputs;
    gst_device_provider_class_set_static_metadata(provider, "Test outputs", "Audio/Sink/Source",
                                                   "Isolated output routing test", "OpenKJ");
}
static void test_audio_provider_init(TestAudioProvider *) {}
static void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

template<typename Predicate>
static void waitFor(Predicate predicate, int timeout, const char *message)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeout)
        QTest::qWait(20);
    require(predicate(), message);
}

static void checkSettingsOwnershipAndPersistence()
{
    require(QStandardPaths::isTestModeEnabled(), "Settings checks require isolated test-mode paths");
    QPointer<QSettings> storage;
    QString path;
    QSettings::Format format = QSettings::IniFormat;
    const auto token = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto key = "tests/settingsOwnership/" + token;
    {
        Settings owner;
        storage = owner.findChild<QSettings *>(QString(), Qt::FindDirectChildrenOnly);
        require(storage && storage->parent() == &owner, "Settings must own its QSettings object");
        path = storage->fileName();
        format = storage->format();
        storage->setValue(key, token);
        storage->sync();
        require(storage->status() == QSettings::NoError, "Test settings must be writable");
    }
    require(storage.isNull(), "Destroying Settings must release its QSettings object");
    QSettings reloaded(path, format);
    const auto cleanup = qScopeGuard([&] { reloaded.remove(key); reloaded.sync(); });
    require(reloaded.value(key).toString() == token, "Settings must survive destruction and reopening");
    QFile saved(path);
    require(saved.open(QIODevice::ReadOnly) && saved.readAll().contains(token.toUtf8()),
            "Settings must actually be written to disk");
}

static void checkBreakMusicCrossfadeSettings()
{
    Settings settings;
    auto *storage = settings.findChild<QSettings *>();
    require(storage, "Crossfade settings must have owned storage");
    const QString key = "breakMusicCrossfadeSeconds";
    const bool existed = storage->contains(key);
    const auto original = storage->value(key);
    const auto restore = qScopeGuard([&] {
        if (existed)
            storage->setValue(key, original);
        else
            storage->remove(key);
        storage->sync();
    });
    storage->remove(key);
    require(settings.breakMusicCrossfadeSeconds() == 2.0, "Break Music crossfade must default to two seconds");
    settings.setBreakMusicCrossfadeSeconds(0.0);
    require(settings.breakMusicCrossfadeSeconds() == 0.0, "Zero must persist as disabled crossfade");
    settings.setBreakMusicCrossfadeSeconds(-2.0);
    require(settings.breakMusicCrossfadeSeconds() == 0.0, "Negative crossfade times must clamp to zero");
    settings.setBreakMusicCrossfadeSeconds(45.0);
    require(settings.breakMusicCrossfadeSeconds() == 30.0, "Crossfade settings must have a bounded maximum");
    settings.setBreakMusicCrossfadeSeconds(std::numeric_limits<double>::quiet_NaN());
    require(settings.breakMusicCrossfadeSeconds() == 2.0, "Invalid crossfade values must use the safe default");
    storage->setValue(key, -5.0);
    require(settings.breakMusicCrossfadeSeconds() == 0.0, "Invalid stored durations must also be bounded");
    settings.setBreakMusicCrossfadeSeconds(3.5);
    settings.sync();
    Settings reopened;
    require(reopened.breakMusicCrossfadeSeconds() == 3.5,
            "Fractional crossfade durations must survive reopening settings");
}

static void checkKaraokeIntroFadeSettings()
{
    Settings settings;
    auto *storage = settings.findChild<QSettings *>();
    require(storage, "Karaoke settings must have owned storage");
    const QString key = "karaokeIntroTimedFade";
    const auto original = storage->value(key);
    const QString crossfadeKey = "bmKCrossFade";
    const auto crossfade = storage->value(crossfadeKey);
    const QString silenceKey = "karaokeIntroSilenceSeconds";
    const auto silence = storage->value(silenceKey);
    const auto restore = qScopeGuard([&] {
        if (original.isValid())
            storage->setValue(key, original);
        else
            storage->remove(key);
        if (crossfade.isValid())
            storage->setValue(crossfadeKey, crossfade);
        else
            storage->remove(crossfadeKey);
        if (silence.isValid())
            storage->setValue(silenceKey, silence);
        else
            storage->remove(silenceKey);
        settings.sync();
    });
    storage->remove(key);
    storage->remove(silenceKey);
    require(!settings.karaokeIntroTimedFade(), "Timing to karaoke audio must start disabled");
    require(settings.karaokeIntroSilenceSeconds() == 3, "The intro must default to three seconds of silence");
    settings.setKaraokeIntroSilenceSeconds(0);
    require(settings.karaokeIntroSilenceSeconds() == 0, "Zero must remain valid for a timed fade");
    settings.setKaraokeIntroSilenceSeconds(1);
    settings.setKaraokeIntroTimedFade(true);
    settings.setBmKCrossfade(false);
    settings.sync();
    Settings reopened;
    require(reopened.karaokeIntroTimedFade() && !reopened.bmKCrossFade(),
            "The intro fade preference must survive reopening with the main crossfade disabled");
    require(reopened.karaokeIntroSilenceSeconds() == 1, "The silence setting must survive reopening");
}

static void checkVideoSettingsReuse()
{
    VideoDisplay view;
    view.resize(600, 432);
    auto *owner = view.findChild<Settings *>(QString(), Qt::FindDirectChildrenOnly);
    require(owner, "Each video view must retain one Settings instance");
    QPointer<QSettings> storage = owner->findChild<QSettings *>(QString(), Qt::FindDirectChildrenOnly);
    require(storage, "The video view's settings storage must be owned");
    Settings controls;
    const bool original = controls.cdgPrescalingEnabled();
    const auto restore = qScopeGuard([&] { controls.setCdgPrescalingEnabled(original); });
    QImage frame(300, 216, QImage::Format_RGB888);
    for (int y = 0; y < frame.height(); ++y)
        for (int x = 0; x < frame.width(); ++x)
            frame.setPixelColor(x, y, x < y ? Qt::white : Qt::black);
    view.updateFrame(frame);
    controls.setCdgPrescalingEnabled(false);
    const auto ordinary = view.grab().toImage();
    controls.setCdgPrescalingEnabled(true);
    const auto prescaled = view.grab().toImage();
    controls.setCdgPrescalingEnabled(false);
    require(ordinary == view.grab().toImage(), "Prescaling changes must remain reversible on an existing view");
    require(ordinary != prescaled, "An existing view must observe a changed CDG prescaling preference");
    for (int paint = 0; paint < 100; ++paint)
        view.grab();
    require(view.findChildren<Settings *>(QString(), Qt::FindDirectChildrenOnly).size() == 1 && storage,
            "Repainting must retain the same settings owner and storage");
}

static void checkSharedRendering()
{
    QImage image(300, 216, QImage::Format_RGB888);
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            image.setPixelColor(x, y, x < y ? Qt::white : Qt::blue);

    auto frame = std::make_shared<VideoDisplayFrame>(image);
    const auto source = image.convertToFormat(QImage::Format_ARGB32);
    QImage enlarged(600, 432, QImage::Format_ARGB32);
    xbrz::scale(2, reinterpret_cast<const uint32_t *>(source.constBits()),
                reinterpret_cast<uint32_t *>(enlarged.bits()), source.width(), source.height(),
                xbrz::ColorFormat::ARGB);
    const QSize bounds(640, 600);
    const auto expected = enlarged.scaled(image.size().scaled(bounds, Qt::KeepAspectRatio),
                                          Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const auto scaled = frame->scaled(bounds, true);
    require(scaled == expected, "Cached CDG prescaling must match the original pixels");
    QThreadPool pool;
    const auto prepared = VideoDisplayFrame::prepareCdg(pool, image, {bounds, QSize(300, 400)}, true,
                                                       Qt::KeepAspectRatio).result();
    require(prepared->scaled(bounds, true) == expected && prepared->scaled(QSize(300, 400), true) == image,
            "Worker-prepared frames must match the original xBRZ pixels and unscaled preview");
    require(frame->scaled(QSize(640, 700), true).cacheKey() == scaled.cacheKey(),
            "Equal fitted sizes must share the same scaled pixels");
    require(frame->scaled(bounds, false) == image.scaled(bounds, Qt::KeepAspectRatio, Qt::SmoothTransformation),
            "Toggling CDG prescaling must use a separate scaling result");
    require(frame->scaled(QSize(300, 400), true) == image,
            "A smaller view must use its own fitted size and skip xBRZ below 2x");

    Settings settings;
    auto *storage = settings.findChild<QSettings *>();
    require(storage, "Video settings must have owned storage");
    const QString aspectRatioKey = "enforceAspectRatio";
    const auto previousAspectRatio = storage->value(aspectRatioKey);
    const auto restore = qScopeGuard([&] {
        if (previousAspectRatio.isValid())
            storage->setValue(aspectRatioKey, previousAspectRatio);
        else
            storage->remove(aspectRatioKey);
    });
    storage->remove(aspectRatioKey);
    require(settings.enforceAspectRatio(), "Video must preserve its aspect ratio with no saved preference");
    VideoDisplay view;
    view.resize(bounds);
    view.updateSharedFrame(frame);
    const auto rendered = view.grab().toImage();
    require(rendered.pixelColor(0, 0) == QColor(Qt::black) &&
                rendered.pixelColor(rendered.width() * 3 / 4, rendered.height() / 2) == QColor(Qt::blue),
            "Rendering must preserve centered letterboxing and image colors");
    settings.setEnforceAspectRatio(false);
    require(!Settings().enforceAspectRatio(), "An explicit Off preference must override the default");
    const auto stretched = view.grab().toImage();
    require(stretched.pixelColor(stretched.width() * 3 / 4, 0) == QColor(Qt::blue),
            "Turning off aspect ratio preservation must fill the former letterbox on the current frame");
    settings.setEnforceAspectRatio(true);
    require(view.grab().toImage() == rendered, "Turning aspect ratio preservation back on must restore letterboxing");
    view.setBackground({});
    view.clearFrame();
    require(!view.hasActiveVideo() && view.grab().toImage() != rendered, "Clearing must release the rendered frame");
}

static void checkBackgroundRendering()
{
    QPixmap background(120, 60);
    background.fill(Qt::red);
    {
        QPainter painter(&background);
        painter.fillRect(20, 0, 80, 60, Qt::blue);
        painter.fillRect(55, 25, 10, 10, Qt::green);
    }

    VideoDisplay view;
    view.resize(100, 100);
    view.setBackground(background);
    const auto still = view.grab().toImage();
    require(still.pixelColor(0, 0) == QColor(Qt::blue) &&
                still.pixelColor(still.width() - 1, still.height() - 1) == QColor(Qt::blue) &&
                still.pixelColor(still.rect().center()) == QColor(Qt::green),
            "Still backgrounds must fill the display and crop the edges around the center");

    const auto prepared = VideoDisplay::prepareBackground(background.toImage(), still.size(),
                                                         still.devicePixelRatio());
    require(prepared.convertToFormat(still.format()) == still, "Worker must preserve the centered background crop");
    QSignalSpy activeChanges(&view, &VideoDisplay::activeVideoChanged);
    view.updateFrame(still);
    view.updateFrame(still);
    require(activeChanges.size() == 1, "Only the first frame should suspend the idle background");
    view.clearFrame();
    view.clearFrame();
    require(activeChanges.size() == 2 && view.grab().toImage() == still,
            "Clearing playback must restore the background exactly once");

    view.setIdleImage(background, Qt::KeepAspectRatioByExpanding);
    require(view.grab().toImage() == still, "Background video frames must use the same crop as still images");
    view.setIdleImage(background);
    const auto fitted = view.grab().toImage();
    require(fitted.pixelColor(0, 0) == QColor(Qt::black) &&
                fitted.pixelColor(fitted.rect().center()) == QColor(Qt::green),
            "Idle artwork in the Rotation Display lyrics pane must still fit without cropping");

    QPixmap logo(40, 20);
    logo.fill(Qt::transparent);
    {
        QPainter painter(&logo);
        painter.fillRect(10, 0, 20, 20, Qt::magenta);
    }

    view.setIdleImage({});
    view.setIdleLogo(logo);
    const auto branded = view.grab().toImage();
    const auto center = branded.rect().center();
    require(branded.pixelColor(center) == QColor(Qt::magenta) &&
                branded.pixelColor(center + QPoint(-20, 0)) == still.pixelColor(center + QPoint(-20, 0)) &&
                branded.pixelColor(center + QPoint(0, -18)) == still.pixelColor(center + QPoint(0, -18)),
            "The centered idle logo must preserve its proportions and show the background through transparency");

    view.setIdleImage(background, Qt::KeepAspectRatioByExpanding);
    require(view.grab().toImage() == branded, "The idle logo must also overlay a background video frame");

    view.setIdleLogoAppearance(25, false);
    const auto smaller = view.grab().toImage();
    require(smaller.pixelColor(center) == QColor(Qt::magenta) &&
                smaller.pixelColor(center + QPoint(0, 10)) == still.pixelColor(center + QPoint(0, 10)),
            "Reducing logo size must keep it centered and reveal more background");
    view.setIdleLogoAppearance(80, false);
    require(view.grab().toImage().pixelColor(center + QPoint(0, 16)) == QColor(Qt::magenta),
            "Increasing logo size must enlarge the visible artwork");

    view.setIdleLogoAppearance(50, true);
    const auto shadowed = view.grab().toImage();
    const auto belowLogo = center + QPoint(0, 16);
    const auto transparentCorner = center + QPoint(-24, -11);
    require(shadowed.pixelColor(center) == QColor(Qt::magenta) &&
                shadowed.pixelColor(belowLogo).blue() < branded.pixelColor(belowLogo).blue() &&
                shadowed.pixelColor(transparentCorner) == branded.pixelColor(transparentCorner),
            "The drop shadow must follow the visible artwork through transparent areas");
    view.setIdleLogoVisible(false);
    require(view.grab().toImage() == still, "Playing audio-only karaoke must reveal the unbranded background");
    view.setIdleLogoVisible(true);

    QImage song(100, 100, QImage::Format_RGB32);
    song.fill(Qt::yellow);
    view.updateFrame(song);
    require(view.grab().toImage().pixelColor(center) == QColor(Qt::yellow), "The logo must never cover lyrics or video");
    view.clearFrame();
    require(view.grab().toImage() == shadowed, "The idle logo and shadow must return after clearing playback");
    view.setIdleLogoAppearance(50, false);
    require(view.grab().toImage() == branded, "Turning off the shadow must restore the unshadowed logo");
    view.setIdleLogo({});
    require(view.grab().toImage() == still, "Clearing the logo must restore the unbranded background");
}

static void checkStopAndVolume(const QString &filename, MediaBackend::MediaType type)
{
    MediaBackend backend(nullptr, "Stop and volume test", type);
    backend.setAudioOutputDevice("Test Speakers");
    QSlider slider;
    slider.setRange(0, 100);
    // Use the same direct volume binding as the application sliders.
    QObject::connect(&slider, &QSlider::valueChanged, &backend, &MediaBackend::setVolume);
    slider.setValue(60);
    backend.setUseFader(false);
    backend.setMedia(filename);
    QSignalSpy states(&backend, &MediaBackend::stateChanged);
    backend.play();
    waitFor([&] { return backend.state() == MediaBackend::PlayingState; }, 3000, "Test audio must start");
    for (const auto &event : states)
        require(event.first().value<MediaBackend::State>() != MediaBackend::StoppedState,
                "Starting a track must not report a cached Stopped state during preroll");
    auto *fader = backend.findChild<AudioFader *>();
    require(fader && fader->state() == AudioFader::FadedIn, "Normal playback must be audible");
    slider.setValue(75);
    require(backend.getVolume() == 75 && fader->state() == AudioFader::FadedIn,
            "Normal volume changes must retain the current fade envelope");

    backend.setUseFader(true);
    backend.stop(false);
    require(fader->state() == AudioFader::FadingOut, "Stop must begin its fade-out");
    slider.setValue(85);
    require(fader->state() == AudioFader::FadingOut, "A slider change must not cancel the stop fade");
    QTimer changes;
    changes.setInterval(30);
    QObject::connect(&changes, &QTimer::timeout, &slider, [&] { slider.setValue((slider.value() + 17) % 101); });
    changes.start();
    waitFor([&] { return backend.state() == MediaBackend::StoppedState; }, 5000,
            "Repeated slider changes must still allow Stop to complete");
    changes.stop();
    slider.setValue(37);
    QTest::qWait(100);
    require(backend.state() == MediaBackend::StoppedState && fader->state() == AudioFader::FadedOut,
            "Changing the volume after Stop must leave playback stopped and silent");
    require(backend.getVolume() == 37, "The requested volume must be retained for the next Play");

    backend.play();
    slider.setValue(63);
    require(fader->state() == AudioFader::FadingIn, "A slider change must also preserve a normal fade-in");
    waitFor([&] { return backend.state() == MediaBackend::PlayingState; }, 3000,
            "An explicit Play must still restart playback");
    backend.rawStop();

    if (type == MediaBackend::BackgroundMusic) {
        backend.play(true);
        waitFor([&] { return backend.state() == MediaBackend::PlayingState; }, 3000,
                "Silent break music must start");
        slider.setValue(90);
        require(fader->state() == AudioFader::FadedOut,
                "A break-music slider change must preserve automatic ducking");
        backend.rawStop();
    }
}

static void checkDownmixToMono(const QString &stereoWave)
{
    Settings settings;
    const bool savedKaraoke = settings.audioDownmix();
    const bool savedBreakMusic = settings.audioDownmixBm();
    const auto restore = qScopeGuard([&] {
        settings.setAudioDownmix(savedKaraoke);
        settings.setAudioDownmixBm(savedBreakMusic);
        settings.sync();
    });

    for (auto type : {MediaBackend::Karaoke, MediaBackend::BackgroundMusic}) {
        StereoCapture capture;
        const auto clearCapture = qScopeGuard([] { nextStereoCapture = nullptr; });
        nextStereoCapture = &capture;
        MediaBackend backend(nullptr, "Mono downmix test", type);
        backend.setAudioOutputDevice("Test Speakers");
        require(!nextStereoCapture, "The mono test must use the fixed stereo output");
        backend.setUseFader(false);
        backend.setAudioNormalizationEnabled(false);
        backend.setVolume(100);
        for (bool expectedMono : {true, false}) {
            settings.setAudioDownmix(type == MediaBackend::Karaoke ? expectedMono : !expectedMono);
            settings.setAudioDownmixBm(type == MediaBackend::BackgroundMusic ? expectedMono : !expectedMono);
            settings.sync();
            capture.frames = 0;
            capture.leftTone = {};
            capture.rightTone = {};
            capture.complete = false;
            backend.setMedia(stereoWave);
            backend.pause();
            waitFor([&] { return backend.state() == MediaBackend::PausedState; }, 3000, "The test track must pause");
            if (type == MediaBackend::Karaoke)
                settings.setAudioDownmix(!expectedMono);
            else
                settings.setAudioDownmixBm(!expectedMono);
            settings.sync();
            backend.play();
            waitFor([&] { return capture.complete.load(); }, 3000, "Both test tones must reach the output");
            backend.rawStop();

            if (expectedMono) {
                require(capture.leftTone.difference <= 4 && capture.rightTone.difference <= 4,
                        "Downmixed channels must carry the same audio");
                require(capture.leftTone.left > 4500 && capture.rightTone.right > 4500,
                        "The mono mix must contain contributions from both source channels");
            } else {
                require(capture.leftTone.left > 10500 && capture.leftTone.right <= 4 &&
                        capture.rightTone.left <= 4 && capture.rightTone.right > 10500,
                        "With downmix off, each stereo output must retain its original channel");
            }
        }
    }
}

static void checkBreakMusicKaraokeHandoff(const QString &audio)
{
    MediaBackend breaks(nullptr, "Break Music handoff test", MediaBackend::BackgroundMusic);
    breaks.setAudioOutputDevice("Test USB");
    breaks.setUseFader(false);
    breaks.setVolume(80);
    breaks.setMedia(audio);
    breaks.play();
    waitFor([initial = audiblePreviewBuffers.load()] { return audiblePreviewBuffers > initial; },
            3000, "Break Music must be audible before the handoff");

    for (int i = 0; i < 3; ++i) {
        // Karaoke preparation has started, but its pipeline is not Playing.
        breaks.setSuppressedForKaraoke(true, i != 0);
        // A playlist advance replaces the media and restarts the backend.
        breaks.setMedia(audio);
        const auto audible = audiblePreviewBuffers.load();
        const auto silent = silentPreviewBuffers.load();
        breaks.play();
        waitFor([&] { return silentPreviewBuffers > silent; }, 3000,
                "The next break track must start silent during karaoke preparation");
        require(audiblePreviewBuffers == audible, "Playlist advance must not override karaoke suppression");

        breaks.pause();
        waitFor([&] { return breaks.state() == MediaBackend::PausedState; }, 3000, "Break Music must pause");
        const auto beforeResume = silentPreviewBuffers.load();
        breaks.play();
        waitFor([&] { return silentPreviewBuffers > beforeResume; }, 3000, "Break Music must resume silently");
        require(audiblePreviewBuffers == audible, "Manual resume must also honor karaoke suppression");

        breaks.setSuppressedForKaraoke(false, i != 0);
        waitFor([&] { return audiblePreviewBuffers > audible; }, 3000,
                "Break Music must become audible when karaoke releases the handoff");
    }

    breaks.setUseFader(true);
    breaks.stop();
    breaks.setSuppressedForKaraoke(true, true);
    breaks.setSuppressedForKaraoke(false, true);
    waitFor([&] { return breaks.isPlaybackStopped(); }, 5000,
            "Karaoke handoffs must not cancel a Break Music stop already in progress");
}

static void checkKaraokeIntroFadePlayback(const QString &audio, qint64 onset)
{
    MediaBackend karaoke(nullptr, "Karaoke intro test", MediaBackend::Karaoke);
    MediaBackend breaks(nullptr, "Karaoke intro Break Music test", MediaBackend::BackgroundMusic);
    for (auto *backend : {&karaoke, &breaks}) {
        backend->setAudioOutputDevice("Test USB");
        backend->setUseFader(false);
        backend->setAudioNormalizationEnabled(false);
    }
    const auto playing = [&] { return karaoke.state() == MediaBackend::PlayingState; };
    const auto paused = [&] { return karaoke.state() == MediaBackend::PausedState; };
    QSignalSpy fades(&karaoke, &MediaBackend::karaokeIntroFadeDue);
    qint64 fadePosition = -1;
    QObject::connect(&karaoke, &MediaBackend::karaokeIntroFadeDue, &breaks, [&] {
        fadePosition = karaoke.position();
        breaks.setSuppressedForKaraoke(true, true);
    });
    const auto *fader = breaks.findChild<AudioFader *>();
    require(fader, "Break Music must provide a fader");
    breaks.setMedia(audio);
    breaks.play();
    breaks.setUseFader(true);
    karaoke.setMedia(audio);
    karaoke.scheduleKaraokeIntroFade(onset, 3000, true);
    karaoke.play();
    waitFor(playing, 2000, "Karaoke must start at the beginning of a timed intro");
    require(karaoke.position() < 750 && fades.isEmpty() && fader->volume() == 1.0,
            "A long intro must start normally with Break Music at full gain");

    karaoke.pause();
    waitFor(paused, 2000, "Karaoke must pause during its lead-in");
    karaoke.setPosition(onset - 5200);
    QTest::qWait(300);
    require(fades.isEmpty() && fader->volume() == 1.0,
            "A paused lead-in must keep Break Music audible");
    karaoke.play();
    waitFor([&] { return fades.size() == 1; }, 2000, "The intro fade must fire after resuming");
    require(fadePosition >= onset - 5000 && fadePosition < onset - 4650,
            "The intro fade must be scheduled five seconds before audible karaoke");
    waitFor([&] { return fader->volume() == 0.0; }, 2600, "Break Music must fade to silence");
    require(karaoke.position() >= onset - 3400 && karaoke.position() <= onset - 2400 && fades.size() == 1,
            "The two-second fade must leave approximately three seconds before the karaoke audio");

    karaoke.stop(true);
    karaoke.setMedia(audio);
    karaoke.scheduleKaraokeIntroFade(onset, 1000, true);
    karaoke.play();
    waitFor(playing, 2000, "The next timed intro must start");
    karaoke.setTempo(125);
    karaoke.setPosition(onset - 4600);
    waitFor([&] { return fades.size() == 2; }, 2000, "The fade must trigger at the adjusted point after seeking");
    require(fadePosition >= onset - 3780 && fadePosition < onset - 3300,
            "A shorter silence setting must still allow for the fade and account for faster tempo");

    karaoke.stop(true);
    karaoke.setTempo(100);
    karaoke.setMedia(audio);
    karaoke.scheduleKaraokeIntroFade(onset, 0, true);
    karaoke.play();
    waitFor(playing, 2000, "A timed intro must be playing before it can be cancelled");
    karaoke.stop(true);
    karaoke.setMedia(audio);
    karaoke.play();
    waitFor(playing, 2000, "The replacement without a timed intro must start");
    karaoke.setPosition(onset);
    waitFor([&] { return karaoke.position() >= onset; }, 2000, "The replacement must reach the old onset");
    require(fades.size() == 2, "Stop and song replacement must clear the old fade");

    karaoke.stop(true);
    karaoke.setMedia(audio);
    karaoke.scheduleKaraokeIntroFade(0, 3000, true);
    karaoke.play();
    waitFor([&] { return fades.size() == 3; }, 2000, "An unknown onset must trigger at playback start");
    require(fadePosition < 750, "An unknown onset must fall back without delaying the fade");
}

static void checkKaraokeSilenceHandoff(const QString &audio, const QString &cdg, const QString &lateCdg,
                                      const QString &breakAudio, qint64 silenceStartsMs)
{
    const auto lastDrawMs = cdgLastDrawPositionMs(cdg);
    const auto lateDrawMs = cdgLastDrawPositionMs(lateCdg);
    const auto waitingStart = silenceStartsMs + 1000;
    require(lastDrawMs > 0 && lastDrawMs + 2000 < silenceStartsMs - 250,
            "The fixture must have an audible outro after the last CDG draw");
    require(lateDrawMs > waitingStart + 2000, "The late CDG fixture must be silent before its final draw");

    const std::atomic_bool cancelled{false};
    const auto verifiedTail = findQuietKaraokeTail(audio, cancelled);
    require(verifiedTail && qAbs(*verifiedTail - silenceStartsMs) <= 100,
            "The tail probe must locate a quiet ending independently of closing graphics");
    require(!findQuietKaraokeTail(breakAudio, cancelled), "An audible ending must not bypass CDG graphics");
    MediaBackend credits(nullptr, "Closing CDG graphics test", MediaBackend::Karaoke);
    MediaBackend karaoke(nullptr, "CDG silence handoff test", MediaBackend::Karaoke);
    MediaBackend disabled(nullptr, "Disabled CDG silence test", MediaBackend::Karaoke);
    MediaBackend waiting(nullptr, "CDG silence before final draw test", MediaBackend::Karaoke);
    MediaBackend breaks(nullptr, "CDG silence Break Music test", MediaBackend::BackgroundMusic);
    for (auto *backend : {&karaoke, &disabled, &waiting, &credits, &breaks}) {
        backend->setAudioOutputDevice(backend == &breaks ? "Test USB" : "Test Speakers");
        backend->setUseFader(backend == &breaks);
        backend->setAudioNormalizationEnabled(false);
        backend->setVolume(80);
    }
    karaoke.setUseSilenceDetection(true);
    karaoke.setMuted(true);
    disabled.setUseSilenceDetection(false);
    waiting.setUseSilenceDetection(true);
    credits.setUseSilenceDetection(true);
    QSignalSpy creditsDetections(&credits, &MediaBackend::silenceDetected);
    qint64 creditsPosition = -1;
    QObject::connect(&credits, &MediaBackend::silenceDetected, &credits, [&] {
        creditsPosition = credits.position();
    });
    QSignalSpy detections(&karaoke, &MediaBackend::silenceDetected);
    QSignalSpy disabledDetections(&disabled, &MediaBackend::silenceDetected);
    QSignalSpy waitingDetections(&waiting, &MediaBackend::silenceDetected);
    qint64 detectedPosition = 0;
    qint64 detectedRemaining = 0;
    int audibleAtHandoff = 0;
    QObject::connect(&karaoke, &MediaBackend::silenceDetected, &breaks, [&] {
        detectedPosition = karaoke.position();
        detectedRemaining = karaoke.duration() - detectedPosition;
        audibleAtHandoff = audiblePreviewBuffers.load();
        karaoke.rawStop();
        breaks.setSuppressedForKaraoke(false, true);
    });

    const auto startAt = [&](MediaBackend &backend, const QString &graphics, qint64 startMs,
                             std::optional<qint64> tail = std::nullopt) {
        backend.setMediaCdg(graphics, audio, {}, {}, std::nullopt, tail);
        backend.play();
        waitFor([&] { return backend.state() == MediaBackend::PlayingState; }, 3000,
                "The CDG silence fixture must start playback");
        backend.setPosition(startMs);
        waitFor([&] { return backend.state() == MediaBackend::PlayingState && backend.position() >= startMs; },
                3000, "The CDG silence fixture must reach its test position");
    };

    breaks.setSuppressedForKaraoke(true, false);
    breaks.setMedia(breakAudio);
    breaks.play();
    waitFor([&] { return breaks.state() == MediaBackend::PlayingState; }, 3000,
            "Break Music must be running while suppressed for karaoke");

    const auto disabledStart = silenceStartsMs + 2000;
    startAt(disabled, cdg, disabledStart);
    startAt(waiting, lateCdg, waitingStart);
    startAt(credits, lateCdg, silenceStartsMs - 750, verifiedTail);
    startAt(karaoke, cdg, silenceStartsMs - 750);
    waitFor([&] { return karaoke.position() >= silenceStartsMs - 250 || !detections.isEmpty(); }, 2000,
            "Karaoke must keep playing its musical outro while muted");
    require(detections.isEmpty(), "Muting the output must not make the musical outro count as silence");
    waitFor([&] { return waiting.position() >= lateDrawMs + 250 || !waitingDetections.isEmpty(); }, 3000,
            "Karaoke must continue through the final draw after a quiet passage");
    require(waitingDetections.isEmpty(), "Silence measured before the final draw must not count toward the handoff");
    waiting.rawStop();

    waitFor([&] { return !detections.isEmpty(); }, 4000,
            "A silent CDG tail must release Break Music before karaoke reaches end of stream");
    require(detectedPosition >= silenceStartsMs + 1900 && detectedPosition <= silenceStartsMs + 2500 &&
            detectedRemaining > 6000,
            "The handoff must wait for the audio to be silent and work with more than six seconds remaining");
    waitFor([&] { return audiblePreviewBuffers > audibleAtHandoff && karaoke.isPlaybackStopped(); }, 3000,
            "The handoff must stop karaoke and make Break Music audible on the selected output");
    waitFor([&] { return disabled.position() > disabledStart + 2500; }, 2000,
            "Karaoke with detection disabled must continue playing through the silent tail");
    require(detections.size() == 1 && disabledDetections.isEmpty(),
            "Only the enabled karaoke backend must emit a single handoff");
    require(creditsDetections.size() == 1 && creditsPosition >= silenceStartsMs + 1900 &&
            creditsPosition <= silenceStartsMs + 2500 && creditsPosition < lateDrawMs,
            "Verified ending silence must release Break Music after two seconds despite later graphics");
    credits.rawStop();
    disabled.rawStop();
    breaks.rawStop();
}

struct MediaBackendTestAccess {
    static GstElement *output(const MediaBackend &backend) { return backend.m_audioSink; }
    static GstElement *pipeline(const MediaBackend &backend, bool graphics)
    {
        return graphics ? backend.m_cdgPipeline : backend.m_pipeline;
    }
    static GstElement *outgoing(const MediaBackend &backend) { return backend.m_outgoingPipeline; }
    static GstElement *volume(const MediaBackend &backend, bool outgoing)
    {
        return outgoing ? backend.m_outgoingVolume : backend.m_volumeElement;
    }
    static GstElement *equalizer(const MediaBackend &backend, bool outgoing)
    {
        return outgoing ? backend.m_outgoingEq : backend.m_eq;
    }
    static QVariantAnimation &crossfadeRamp(MediaBackend &backend) { return backend.m_crossfadeRamp; }
    static double crossfadeGain(const MediaBackend &backend) { return backend.m_crossfadeGain; }
    static void setAnalyzedGain(MediaBackend &backend, double gain)
    {
        // Analysis and cache correctness have separate real-audio coverage.
        // Supply a completed analysis here to test each track's gain envelope.
        backend.m_normalizationRamp.stop();
        backend.m_normalizationGain = gain;
        backend.updateVolume();
    }
    static void poll(MediaBackend &backend) { backend.eventTimer_timeout(); }
};

static bool hasNativeState(GstElement *pipeline, GstState expected)
{
    if (!pipeline)
        return false;
    GstState state = GST_STATE_VOID_PENDING;
    gst_element_get_state(pipeline, &state, nullptr, 0);
    return state == expected;
}

static double elementGain(GstElement *element, const char *property = "volume")
{
    require(element, "The crossfade test requires both audio elements");
    double value = 0.0;
    g_object_get(element, property, &value, nullptr);
    return value;
}

static void checkBreakMusicCrossfadePlayback(const QString &audio, const QString &nextAudio)
{
    MediaBackend backend(nullptr, "Break Music crossfade test", MediaBackend::BackgroundMusic);
    backend.setAudioOutputDevice("Test Speakers");
    backend.setUseFader(false);
    backend.setAudioNormalizationEnabled(false);
    backend.setBreakMusicCrossfadeSeconds(0.0); // Exercise explicit overlaps independently of the EOS trigger.
    backend.setVolume(80);
    backend.setMedia(audio);
    backend.play();
    waitFor([&] { return backend.state() == MediaBackend::PlayingState; }, 3000, "Crossfade source must play");
    MediaBackendTestAccess::setAnalyzedGain(backend, 0.5);
    auto *original = MediaBackendTestAccess::pipeline(backend, false);
    require(original, "The crossfade source must have a native pipeline");
    require(!backend.crossfadeTo(audio + ".missing", 1800) &&
                MediaBackendTestAccess::pipeline(backend, false) == original &&
                !MediaBackendTestAccess::outgoing(backend) &&
                hasNativeState(original, GST_STATE_PLAYING),
            "An inaccessible next track must leave the original track playing");
    gst_object_ref(original);
    const auto releaseOriginal = qScopeGuard([&] { gst_object_unref(original); });
    require(backend.crossfadeTo(nextAudio, 1800), "A playing Break Music track must accept the next track");
    require(MediaBackendTestAccess::outgoing(backend) == original &&
                MediaBackendTestAccess::pipeline(backend, false) != original,
            "Crossfade must retain the original pipeline while loading a separate incoming track");
    auto &ramp = MediaBackendTestAccess::crossfadeRamp(backend);
    const auto bothPlaying = [&] {
        return hasNativeState(MediaBackendTestAccess::pipeline(backend, false), GST_STATE_PLAYING) &&
               hasNativeState(MediaBackendTestAccess::outgoing(backend), GST_STATE_PLAYING);
    };
    waitFor([&] { return bothPlaying() && ramp.state() == QAbstractAnimation::Running; }, 3000,
            "Both crossfade tracks must really play before their overlap ramp runs");
    require(!backend.crossfadeTo(audio, 1800), "An active overlap must reject another overlapping track");
    ramp.setCurrentTime(ramp.duration() / 2);
    MediaBackendTestAccess::setAnalyzedGain(backend, 0.75);
    const auto incomingGain = [&] { return elementGain(MediaBackendTestAccess::volume(backend, false)); };
    const auto outgoingGain = [&] { return elementGain(MediaBackendTestAccess::volume(backend, true)); };
    require(bothPlaying() && incomingGain() > 0.0 && outgoingGain() > 0.0,
            "An intermediate crossfade must mix positive audio from both playing tracks");
    const double overlap = MediaBackendTestAccess::crossfadeGain(backend);
    require(overlap > 0.25 && overlap < 0.75 &&
                std::abs(incomingGain() - 0.8 * 0.75 * overlap) < 0.005 &&
                std::abs(outgoingGain() - 0.8 * 0.5 * (1.0 - overlap)) < 0.005,
            "Incoming and outgoing tracks must retain their independent normalization gains");

    backend.pause();
    waitFor([&] {
        return hasNativeState(MediaBackendTestAccess::pipeline(backend, false), GST_STATE_PAUSED) &&
               hasNativeState(MediaBackendTestAccess::outgoing(backend), GST_STATE_PAUSED);
    }, 3000, "Pause must pause both crossfade pipelines");
    require(ramp.state() == QAbstractAnimation::Paused, "Pause must pause the overlap envelope");
    const auto pausedTime = ramp.currentTime();
    QTest::qWait(100);
    require(ramp.currentTime() == pausedTime, "A paused crossfade must retain its progress");
    const auto verifyGain = [&](double userVolume) {
        const auto progress = MediaBackendTestAccess::crossfadeGain(backend);
        require(std::abs(incomingGain() - userVolume * 0.75 * progress) < 0.005 &&
                    std::abs(outgoingGain() - userVolume * 0.5 * (1.0 - progress)) < 0.005,
                "Volume controls must apply to both overlap tracks without changing normalization");
    };
    backend.setVolume(40);
    verifyGain(0.4);
    auto *fader = backend.findChild<AudioFader *>();
    require(fader, "Crossfade must retain the existing playback fader");
    fader->setVolume(0.6);
    verifyGain(0.4 * 0.6);
    fader->immediateIn();
    verifyGain(0.4);
    backend.setMuted(true);
    require(incomingGain() == 0.0 && outgoingGain() == 0.0, "Mute must silence both crossfade tracks");
    backend.setMuted(false);
    verifyGain(0.4);
    backend.setEqBypass(false);
    backend.setEqLevel(3, 7);
    require(elementGain(MediaBackendTestAccess::equalizer(backend, false), "band3") == 7.0 &&
                elementGain(MediaBackendTestAccess::equalizer(backend, true), "band3") == 7.0,
            "EQ adjustments must update both tracks during their overlap");
    backend.setEqBypass(true);
    require(elementGain(MediaBackendTestAccess::equalizer(backend, false), "band3") == 0.0 &&
                elementGain(MediaBackendTestAccess::equalizer(backend, true), "band3") == 0.0,
            "EQ bypass must clear both overlap equalizers");
    backend.setSuppressedForKaraoke(true, false);
    require(incomingGain() == 0.0 && outgoingGain() == 0.0,
            "Karaoke suppression must silence both tracks during an overlap");
    backend.setSuppressedForKaraoke(false, false);
    verifyGain(0.4);
    backend.play();
    waitFor([&] { return bothPlaying() && ramp.state() == QAbstractAnimation::Running; }, 3000,
            "Resume must resume both pipelines and the same overlap envelope");
    require(ramp.currentTime() >= pausedTime, "Resume must retain prior crossfade progress");
    ramp.setCurrentTime(ramp.duration() * 3 / 4);
    waitFor([&] { return !MediaBackendTestAccess::outgoing(backend); }, 2000,
            "Finishing the overlap must release the outgoing pipeline");
    require(hasNativeState(original, GST_STATE_NULL) &&
                !MediaBackendTestAccess::volume(backend, true) &&
                !MediaBackendTestAccess::equalizer(backend, true) &&
                MediaBackendTestAccess::crossfadeGain(backend) == 1.0,
            "Crossfade completion must stop outgoing audio and clear all outgoing element references");
    require(backend.state() == MediaBackend::PlayingState && std::abs(incomingGain() - 0.4 * 0.75) < 0.005,
            "The incoming track must continue at full normalized gain after the overlap");

    backend.setBreakMusicCrossfadeSeconds(2.0);
    require(backend.crossfadeTo(audio, 1800), "A new overlap must accept an immediate pause");
    // Pause before the incoming pipeline's queued PLAYING message is drained.
    backend.pause();
    const auto startupGain = MediaBackendTestAccess::crossfadeGain(backend);
    const auto startupTime = ramp.currentTime();
    QTest::qWait(140);
    require(hasNativeState(MediaBackendTestAccess::pipeline(backend, false), GST_STATE_PAUSED) &&
                hasNativeState(MediaBackendTestAccess::outgoing(backend), GST_STATE_PAUSED) &&
                ramp.state() != QAbstractAnimation::Running && ramp.currentTime() == startupTime &&
                MediaBackendTestAccess::crossfadeGain(backend) == startupGain,
            "Pausing during incoming startup must prevent stale PLAYING messages from advancing the overlap");
    backend.play();
    waitFor([&] { return bothPlaying() && ramp.state() == QAbstractAnimation::Running; }, 3000,
            "A crossfade paused during startup must start its ramp on resume");
    auto *beforeDisable = MediaBackendTestAccess::outgoing(backend);
    gst_object_ref(beforeDisable);
    const auto releaseBeforeDisable = qScopeGuard([&] { gst_object_unref(beforeDisable); });
    backend.setBreakMusicCrossfadeSeconds(0.0);
    require(!MediaBackendTestAccess::outgoing(backend) && hasNativeState(beforeDisable, GST_STATE_NULL) &&
                ramp.state() == QAbstractAnimation::Stopped &&
                MediaBackendTestAccess::crossfadeGain(backend) == 1.0,
            "Changing crossfade to zero during an overlap must release outgoing audio immediately");

    require(backend.crossfadeTo(nextAudio, 1800), "A new overlap must work after crossfade was disabled");
    waitFor([&] { return bothPlaying() && ramp.state() == QAbstractAnimation::Running; }, 3000,
            "An overlap must start before simulating outgoing end-of-stream");
    auto *incomingAtEos = MediaBackendTestAccess::pipeline(backend, false);
    auto *ending = MediaBackendTestAccess::outgoing(backend);
    QSignalSpy eosStates(&backend, &MediaBackend::stateChanged);
    require(gst_element_post_message(ending, gst_message_new_eos(GST_OBJECT(ending))),
            "The outgoing EOS fixture must post to its own bus");
    MediaBackendTestAccess::poll(backend);
    require(!MediaBackendTestAccess::outgoing(backend) &&
                MediaBackendTestAccess::pipeline(backend, false) == incomingAtEos &&
                hasNativeState(incomingAtEos, GST_STATE_PLAYING) && backend.state() == MediaBackend::PlayingState,
            "Outgoing end-of-stream must release only the old track and leave incoming audio playing");
    for (const auto &event : eosStates)
        require(event.first().value<MediaBackend::State>() != MediaBackend::EndOfMediaState,
                "Outgoing end-of-stream must never announce end-of-media for the incoming track");

    require(backend.crossfadeTo(audio, 1800), "Another crossfade must work after completion");
    waitFor([&] { return bothPlaying() && ramp.state() == QAbstractAnimation::Running; }, 3000,
            "The next overlap must start before testing seeking");
    auto *beforeSeek = MediaBackendTestAccess::outgoing(backend);
    gst_object_ref(beforeSeek);
    const auto releaseBeforeSeek = qScopeGuard([&] { gst_object_unref(beforeSeek); });
    backend.setPosition(5000);
    require(!MediaBackendTestAccess::outgoing(backend) && hasNativeState(beforeSeek, GST_STATE_NULL) &&
                ramp.state() == QAbstractAnimation::Stopped &&
                MediaBackendTestAccess::crossfadeGain(backend) == 1.0,
            "Seeking must cancel the overlap and stop its outgoing track");
    waitFor([&] { return backend.position() >= 4900 && backend.state() == MediaBackend::PlayingState; }, 3000,
            "Seeking must leave the current track playing at the requested position");
    require(backend.crossfadeTo(nextAudio, 1800), "Crossfade must remain usable after seeking");
    waitFor([&] { return bothPlaying() && ramp.state() == QAbstractAnimation::Running; }, 3000,
            "An overlap must start before testing Stop");
    backend.stop(true);
    require(backend.isPlaybackStopped() && !MediaBackendTestAccess::outgoing(backend) &&
                ramp.state() == QAbstractAnimation::Stopped,
            "Stop must stop the current track and cancel all outgoing audio and animation");
    require(!backend.crossfadeTo(audio, 1800), "Stopped playback must reject crossfade requests");
}

static void checkBreakMusicCrossfadeTrigger(const QString &audio, const QString &shortAudio)
{
    MediaBackend backend(nullptr, "Break Music crossfade trigger test", MediaBackend::BackgroundMusic);
    backend.setAudioOutputDevice("Test Speakers");
    backend.setUseFader(false);
    backend.setAudioNormalizationEnabled(false);
    QSignalSpy requests(&backend, &MediaBackend::crossfadeRequested);
    const auto start = [&](const QString &filename, double seconds) {
        backend.rawStop();
        backend.setBreakMusicCrossfadeSeconds(seconds);
        backend.setMedia(filename);
        requests.clear();
        backend.play();
        waitFor([&] { return backend.state() == MediaBackend::PlayingState && backend.duration() > 0; }, 3000,
                "The crossfade trigger fixture must start and have a duration");
    };
    const auto seekRemaining = [&](qint64 milliseconds) {
        const auto target = backend.duration() - milliseconds;
        backend.setPosition(target);
        waitFor([&] { return backend.position() >= target - 5 && backend.position() < target + 300; }, 3000,
                "The trigger test must reach its requested position");
        MediaBackendTestAccess::poll(backend);
    };
    start(audio, 3.5);
    seekRemaining(4500);
    require(requests.isEmpty(), "A crossfade must not start before its configured interval");
    seekRemaining(3200);
    waitFor([&] { return requests.size() == 1; }, 1000, "A longer configured crossfade must trigger before two seconds");
    require(requests.first().first().toLongLong() > 2500 && requests.first().first().toLongLong() <= 3500,
            "Crossfade requests must carry the actual remaining configurable overlap");
    QTest::qWait(120);
    require(requests.size() == 1, "A track must request its next crossfade only once");

    start(audio, 0.5);
    seekRemaining(900);
    require(requests.isEmpty(), "A sub-second setting must not retain the old two-second trigger");
    seekRemaining(350);
    waitFor([&] { return requests.size() == 1; }, 1000, "A shorter crossfade must trigger inside its configured interval");
    require(requests.first().first().toLongLong() > 0 && requests.first().first().toLongLong() <= 500,
            "A short crossfade request must use the remaining sub-second duration");

    start(audio, 0.0);
    seekRemaining(450);
    QTest::qWait(120);
    require(requests.isEmpty(), "Zero seconds must disable automatic crossfade requests");

    start(shortAudio, 30.0);
    require(requests.isEmpty(), "A large setting must leave the first half of a short track uncrossfaded");
    seekRemaining(1500);
    waitFor([&] { return requests.size() == 1; }, 1000, "A short track must crossfade during its final half");
    require(requests.first().first().toLongLong() > 0 &&
                requests.first().first().toLongLong() <= backend.duration() / 2,
            "Short-track overlap must be bounded by half the track duration");

    start(audio, 3.5);
    backend.pause();
    waitFor([&] { return backend.state() == MediaBackend::PausedState; }, 3000, "The trigger fixture must pause");
    seekRemaining(2500);
    require(requests.isEmpty(), "Paused tracks must not request a crossfade");
    backend.play();
    waitFor([&] { return requests.size() == 1; }, 1000, "Resuming inside the interval must allow the crossfade request");

    start(audio, 3.5);
    backend.setUseFader(true);
    backend.stop(false);
    seekRemaining(2500);
    require(requests.isEmpty(), "A Stop fade already in progress must prevent automatic crossfades");
    backend.rawStop();

    backend.setUseFader(false);
    start(audio, 0.5);
    bool automaticAccepted = false;
    const auto connection = QObject::connect(&backend, &MediaBackend::crossfadeRequested, &backend,
        [&](qint64 overlapMs) { automaticAccepted = backend.crossfadeTo(audio, overlapMs); });
    const auto disconnect = qScopeGuard([&] { QObject::disconnect(connection); });
    auto *firstLoop = MediaBackendTestAccess::pipeline(backend, false);
    backend.setPosition(backend.duration() - 400);
    waitFor([&] { return automaticAccepted && requests.size() == 1; }, 2000,
            "An automatic request must crossfade even when the single-track playlist repeats the same path");
    require(MediaBackendTestAccess::outgoing(backend) == firstLoop &&
                MediaBackendTestAccess::pipeline(backend, false) != firstLoop,
            "A same-path automatic loop must create a new source while retaining its outgoing track");
    waitFor([&] { return !MediaBackendTestAccess::outgoing(backend); }, 2000,
            "A single-track automatic loop must complete its overlap");
    QTest::qWait(120);
    require(requests.size() == 1 && backend.position() < 2000 && backend.state() == MediaBackend::PlayingState,
            "The repeated track must continue without another request until its own ending");
    auto *secondLoop = MediaBackendTestAccess::pipeline(backend, false);
    automaticAccepted = false;
    backend.setPosition(backend.duration() - 400);
    waitFor([&] { return automaticAccepted && requests.size() == 2; }, 2000,
            "The repeated track must request its own next crossfade at its ending");
    require(MediaBackendTestAccess::outgoing(backend) == secondLoop &&
                MediaBackendTestAccess::pipeline(backend, false) != secondLoop,
            "Each single-track playlist loop must advance the current pipeline exactly once");
    backend.rawStop();
}

static void checkPlaybackErrorRecovery(const QString &audio, const QString &cdg, const QString &corrupt)
{
    const bool graphics = !cdg.isEmpty();
    MediaBackend backend(nullptr, "Playback recovery test",
                         graphics ? MediaBackend::Karaoke : MediaBackend::BackgroundMusic);
    backend.setAudioOutputDevice("Test Speakers");
    QSignalSpy errors(&backend, &MediaBackend::audioError);
    QSignalSpy stops(&backend, &MediaBackend::stopCompleted);
    const auto verifyStopped = [&] {
        waitFor([&] { return errors.size() == 1 && stops.size() == 1 && backend.isPlaybackStopped(); },
                3000, "Playback failure must report one error and complete cleanup");
        for (bool video : {false, true}) {
            if (auto *pipeline = MediaBackendTestAccess::pipeline(backend, video)) {
                GstState state = GST_STATE_VOID_PENDING;
                gst_element_get_state(pipeline, &state, nullptr, 0);
                require(state == GST_STATE_NULL, "Native playback pipelines must be stopped on error");
            }
        }
    };
    if (!graphics) {
        backend.setMedia(corrupt);
        stops.clear();
        backend.play();
        verifyStopped();
    }

    if (graphics)
        backend.setMediaCdg(cdg, audio);
    else
        backend.setMedia(audio);
    backend.play();
    waitFor([&] { return backend.state() == MediaBackend::PlayingState; }, 3000,
            "Valid audio must play before injecting a runtime error");
    errors.clear();
    stops.clear();
    auto *pipeline = MediaBackendTestAccess::pipeline(backend, graphics);
    require(pipeline, "Error test needs a pipeline");
    for (int i = 0; i < 2; ++i) {
        auto *error = g_error_new_literal(GST_RESOURCE_ERROR, GST_RESOURCE_ERROR_FAILED, "Simulated media failure");
        const bool posted = gst_element_post_message(pipeline,
            gst_message_new_error(GST_OBJECT(pipeline), error, nullptr));
        g_error_free(error);
        require(posted, "Could not inject pipeline error");
    }
    verifyStopped();
    backend.setMedia(audio);
    backend.play();
    waitFor([&] { return backend.state() == MediaBackend::PlayingState; }, 3000,
            "The next valid track must play after a runtime error");
    require(errors.size() == 1, "Duplicate messages from failed playback must be discarded");
    backend.rawStop();
}

static void checkStrictOutputSelection(const QString &audio)
{
    Settings settings;
    settings.setAudioOutputBmFollowsKaraoke(false);
    settings.setAudioOutputDevice("0");
    settings.setAudioOutputDeviceBm({});
    settings.setAudioOutputDeviceSfx({});
    require(settings.audioOutputDevice().isEmpty() && settings.audioOutputDeviceBm().isEmpty() &&
            settings.audioOutputDeviceSfx().isEmpty(), "Unset routes must never imply Default");
    MediaBackend player(nullptr, "Unconfigured", MediaBackend::Karaoke);
    player.setMedia(audio);
    QSignalSpy lost(&player, &MediaBackend::audioOutputLost);
    player.play();
    require(lost.size() == 1 && player.outputRecoveryPending() && player.activeAudioOutputDevice().isEmpty() &&
            hasNativeState(MediaBackendTestAccess::pipeline(player, false), GST_STATE_NULL),
            "An unset preference must hold playback with no automatic sink");
    player.stop(true);
    require(!player.outputRecoveryPending(), "Stop must cancel pending output recovery");
    player.setAudioOutputDevice("Default");
    require(player.activeAudioOutputDevice() == "Default" && player.activeAudioOutputDeviceId().isEmpty(),
            "Explicit Default must remain selectable");
    player.setAudioOutputDevice(MediaBackend::AudioOutputDevice{"missing-id", "Test USB"});
    player.play();
    require(player.outputRecoveryPending() && lost.size() == 2 &&
            hasNativeState(MediaBackendTestAccess::pipeline(player, false), GST_STATE_NULL),
            "A stale ID must not use a same-name device or a previously attached default");
    player.setAudioOutputDevice("Test Speakers");
    player.retryAudioOutput();
    waitFor([&] { return player.state() == MediaBackend::PlayingState && !player.outputRecoveryPending(); },
            3000, "An explicit replacement should recover a blocked start");
    player.stop(true);

    settings.setAudioOutputDevice("Test USB");
    duplicateUsb = true;
    MediaBackend ambiguous(nullptr, "Duplicate names", MediaBackend::Karaoke);
    ambiguous.setMedia(audio);
    ambiguous.play();
    require(ambiguous.outputRecoveryPending() && settings.audioOutputDeviceId().isEmpty(),
            "An ambiguous legacy name must require an explicit choice");
    settings.setAudioOutputDevice("Test USB", "usb-two");
    ambiguous.setAudioOutputDevice(MediaBackend::AudioOutputDevice{"usb-two", "Test USB"});
    ambiguous.retryAudioOutput();
    waitFor([&] { return ambiguous.state() == MediaBackend::PlayingState; }, 3000,
            "A unique ID must disambiguate duplicate display names");
    require(ambiguous.activeAudioOutputDeviceId() == "usb-two", "Selected the wrong duplicate device");
    ambiguous.stop(true);
    duplicateUsb = false;

    settings.setAudioOutputDevice("Test USB");
    settings.setAudioOutputBmFollowsKaraoke(true);
    MediaBackend migrated(nullptr, "Legacy route", MediaBackend::Karaoke);
    Settings reloaded;
    require(reloaded.audioOutputDeviceId() == "usb-one" && reloaded.effectiveAudioOutputDeviceBmId() == "usb-one",
            "An unambiguous legacy name and Follow Karaoke must retain the UID");
    settings.setAudioOutputDevice("Default");
    require(settings.audioOutputDeviceId().isEmpty(), "Selecting Default must clear a former explicit UID");
    settings.setAudioOutputDeviceSfx("Test USB", "missing-id");
    MediaBackend sfx(nullptr, "Blocked Sounds", MediaBackend::SFX);
    QSignalSpy errors(&sfx, &MediaBackend::audioError);
    sfx.setMedia(audio);
    sfx.play();
    require(errors.size() == 1 && sfx.isPlaybackStopped() && sfx.activeAudioOutputDevice().isEmpty(),
            "Sounds must stop instead of substituting an automatic output");
    settings.setAudioOutputDeviceSfx({});
    settings.setAudioOutputDevice("Test USB", "usb-one");
}

static void checkLiveOutputLoss(const QString &audio, const QString &cdg)
{
    MediaBackend player(nullptr, "Device loss", cdg.isEmpty() ? MediaBackend::BackgroundMusic : MediaBackend::Karaoke);
    player.setAudioOutputDevice("Test USB");
    player.setUseFader(false);
    if (cdg.isEmpty())
        player.setMedia(audio);
    else
        player.setMediaCdg(cdg, audio);
    QSignalSpy lost(&player, &MediaBackend::audioOutputLost);
    QSignalSpy restored(&player, &MediaBackend::audioOutputRestored);
    QSignalSpy stopped(&player, &MediaBackend::stopCompleted);
    QSignalSpy errors(&player, &MediaBackend::audioError);
    player.play();
    waitFor([&] { return player.state() == MediaBackend::PlayingState && player.position() >= 650; },
            3000, "The device-loss fixture must be playing");
    auto *sink = MediaBackendTestAccess::output(player);
    // Inject both faults between buffers. A synchronized fakesink may
    // otherwise deliver a handoff for an already accepted, correctly routed
    // buffer after we change the ID.
    auto *input = gst_element_get_static_pad(sink, "sink");
    auto *upstream = gst_pad_get_peer(input);
    QSemaphore blocked;
    const auto probe = gst_pad_add_probe(upstream, GST_PAD_PROBE_TYPE_IDLE,
        +[](GstPad *, GstPadProbeInfo *, gpointer data) {
            static_cast<QSemaphore *>(data)->release();
            return GST_PAD_PROBE_OK;
        }, &blocked, nullptr);
    require(blocked.tryAcquire(1, 2000), "Could not isolate the child sink");
    const auto buffers = audiblePreviewBuffers.load();
    if (!cdg.isEmpty()) {
        // Force the child-only reopen that bypasses the parent's normal stop/start.
        const auto opens = selectedOutputOpens.load();
        require(gst_element_set_state(sink, GST_STATE_NULL) != GST_STATE_CHANGE_FAILURE &&
                gst_element_sync_state_with_parent(sink), "Could not force an internal output reopen");
        require(selectedOutputOpens > opens, "An internal reopen must have its UID before the device opens");
    } else {
        g_object_set(sink, "unique-id", "unwanted-speakers", nullptr);
    }
    gst_pad_remove_probe(upstream, probe);
    gst_object_unref(upstream);
    gst_object_unref(input);
    waitFor([&] { return player.outputRecoveryPending(); }, 2000, "Live device drift must hold playback");
    const auto position = player.position();
    require(position >= 400 && player.state() == MediaBackend::PausedState &&
            lost.size() == 1 && stopped.isEmpty() && errors.isEmpty(),
            "A route failure must retain the playback position without a normal Stop");
    require(audiblePreviewBuffers == buffers, "No additional audio may reach the mismatched device");
    connected = false;
    player.retryAudioOutput();
    require(lost.size() == 2 && player.outputRecoveryPending() && player.position() == position,
            "An unavailable output must preserve the recovery point on retry");
    connected = true;
    player.audioOutputsChanged();
    require(player.outputRecoveryPending(), "Reconnection must not automatically start the song");
    player.retryAudioOutput();
    waitFor([&] { return !player.outputRecoveryPending() && player.state() == MediaBackend::PlayingState &&
                           audiblePreviewBuffers > buffers; }, 4000, "Explicit retry must restore the chosen output");
    require(restored.size() == 1 && stopped.isEmpty() && errors.isEmpty() &&
            player.activeAudioOutputDeviceId() == "usb-one" && std::abs(player.position() - position) < 500,
            "Retry must resume near the held position on the original device");
    if (!cdg.isEmpty()) {
        gint64 graphics = 0;
        require(gst_element_query_position(MediaBackendTestAccess::pipeline(player, true), GST_FORMAT_TIME, &graphics) &&
                    std::abs(player.position() - graphics / qint64(GST_MSECOND)) < 150,
                "CD+G and audio must resume together");
    } else {
        connected = false;
        require(player.crossfadeTo(audio, 500) && player.outputRecoveryPending() &&
                !MediaBackendTestAccess::outgoing(player) && player.activeAudioOutputDevice() != "Default",
                "Failed discovery during crossfade must silence both tracks without using Default");
        connected = true;
    }
    player.stop(true);
    require(!player.outputRecoveryPending(), "Stopping recovery must discard the saved position");
}

static void checkPausedOutputRecovery(const QString &audio)
{
    MediaBackend player(nullptr, "Paused recovery", MediaBackend::Karaoke);
    player.setAudioOutputDevice("Test USB");
    player.setMedia(audio);
    player.play();
    waitFor([&] { return player.state() == MediaBackend::PlayingState && player.position() > 300; },
            3000, "Expected playback before Pause");
    g_object_set(MediaBackendTestAccess::output(player), "unique-id", "unwanted-speakers", nullptr);
    player.pause(); // Before the next bus poll.
    require(player.outputRecoveryPending(), "Pause during a device change must still offer recovery");
    const auto at = player.position();
    player.retryAudioOutput();
    player.setAudioOutputDevice("Test Speakers"); // Before the asynchronous seek finishes.
    QSignalSpy lost(&player, &MediaBackend::audioOutputLost);
    waitFor([&] { return !lost.isEmpty(); }, 3000, "Retry must reject a superseded output");
    require(player.outputRecoveryPending() && player.position() == at, "A changed route must keep the recovery point");
    player.retryAudioOutput();
    waitFor([&] { return !player.outputRecoveryPending(); }, 3000, "Unable to recover the paused song");
    require(player.state() == MediaBackend::PausedState && player.activeAudioOutputDeviceId() == "speakers" &&
            hasNativeState(MediaBackendTestAccess::pipeline(player, false), GST_STATE_PAUSED),
            "Retry must preserve a user pause on the new device");

    auto *sink = MediaBackendTestAccess::output(player);
    auto *error = g_error_new_literal(GST_RESOURCE_ERROR, GST_RESOURCE_ERROR_WRITE, "Output disconnected");
    gst_element_post_message(sink, gst_message_new_error(GST_OBJECT(sink), error, "test disconnect"));
    g_error_free(error);
    waitFor([&] { return player.outputRecoveryPending(); }, 2000, "A sink error must also hold the paused song");
    player.stop(true);
}

static void checkOutputReopen(const QString &filename, const QString &cdg, MediaBackend::MediaType type)
{
    MediaBackend backend(nullptr, "Output reopen test", type);
    backend.setAudioOutputDevice("Test USB");
    const auto sinkCount = created.size();
    for (int play = 0; play < 2; ++play) {
        const auto opens = selectedOutputOpens.load();
        const auto buffers = audiblePreviewBuffers.load();
        if (cdg.isEmpty())
            backend.setMedia(filename);
        else
            backend.setMediaCdg(cdg, filename);
        backend.setMuted(false);
        backend.play();
        waitFor([&] { return audiblePreviewBuffers > buffers; }, 3000,
                "The selected output must receive samples on each play");
        require(selectedOutputOpens > opens, "The selected device ID must be restored when reopening the sink");
        backend.stop(true);
        waitFor([&] { return backend.isPlaybackStopped(); }, 3000, "The output must close before the next play");
    }
    require(created.size() == sinkCount, "Reopening a device must reuse the existing sink");
}

static void checkSharedVideoFrames(const QString &audioFilename, const QString &cdgFilename)
{
    VideoDisplay singer, preview, rotation;
    for (auto *view : {&singer, &preview, &rotation})
        view->resize(300, 216);
    MediaBackend backend(nullptr, "Shared karaoke video test", MediaBackend::Karaoke);
    backend.setAudioOutputDevice("Test Speakers");
    backend.setUseFader(false);
    backend.setUseSilenceDetection(false);
    backend.setVideoOutputWidgets({&singer, &preview, &rotation});
    QSignalSpy frames(&backend, &MediaBackend::frameReady);
    backend.setMediaCdg(cdgFilename, audioFilename);
    backend.play();
    waitFor([&] {
        return frames.size() >= 3 && singer.hasActiveVideo() && preview.hasActiveVideo() && rotation.hasActiveVideo();
    }, 5000, "All three outputs must receive decoded CDG frames, including hidden views");
    const auto matchingFrames = [&] {
        const auto image = singer.grab().toImage();
        return image == preview.grab().toImage() && image == rotation.grab().toImage();
    };
    const auto frameColor = [&] {
        const auto image = frames.last().at(0).value<QImage>();
        return image.pixelColor(image.width() / 2, image.height() / 2);
    };
    waitFor([&] { return backend.state() == MediaBackend::PlayingState; }, 2000, "CDG playback must be running");
    const auto beforeStall = frames.size();
    QElapsedTimer stall;
    stall.start();
    // Sleep without pumping GUI events while the streaming thread crosses a color change.
    while (backend.position() < 900 && stall.elapsed() < 2000)
        QTest::qSleep(10);
    require(backend.position() >= 900 && frames.size() == beforeStall,
            "Playback must advance without delivering frames during a GUI stall");
    QCoreApplication::sendPostedEvents(&backend, QEvent::MetaCall);
    require(frames.size() == beforeStall + 1 && frameColor() == QColor(Qt::green),
            "The first GUI dispatch after a stall must deliver only the latest CDG frame");
    require(matchingFrames(), "All outputs must receive the same frame after a stall");

    backend.pause();
    waitFor([&] { return backend.state() == MediaBackend::PausedState; }, 2000, "CDG playback must pause");
    QTest::qWait(100);
    require(matchingFrames(), "Paused CDG frames must match on all outputs");
    const auto pausedImage = rotation.grab().toImage();
    rotation.show();
    QTest::qWait(40);
    require(rotation.grab().toImage() == pausedImage, "Enabling a hidden view while paused must retain the current frame");

    backend.play();
    waitFor([&] { return backend.state() == MediaBackend::PlayingState; }, 2000, "CDG playback must resume");
    QTest::qWait(150); // Allow the coordinated PLAYING request to finish.
    const auto beforeSeek = frames.size();
    const auto priorGeneration = frames.last().at(1).toULongLong();
    QTest::qSleep(100); // Leave a pre-seek frame pending in the mailbox.
    backend.setPosition(2100);
    QCoreApplication::sendPostedEvents(&backend, QEvent::MetaCall);
    require(frames.size() == beforeSeek, "A frame pending before a seek must be discarded");
    waitFor([&] {
        return frames.size() > beforeSeek && backend.position() >= 2000 && frameColor() == QColor(Qt::blue);
    }, 5000, "Playback must resume with frames from the new position after seeking");
    require(frames.last().at(1).toULongLong() != priorGeneration, "A seek must invalidate the previous frame generation");
    require(matchingFrames(), "CDG outputs must still match after a seek");

    QTest::qSleep(100); // Stop with a real decoded frame pending.
    const auto beforeStop = frames.size();
    // The visible rotation view causes dispatch to start asynchronous scaling.
    QCoreApplication::sendPostedEvents(&backend, QEvent::MetaCall);
    backend.rawStop();
    QTest::qWait(60);
    require(frames.size() == beforeStop && !singer.hasActiveVideo() && !preview.hasActiveVideo() &&
                !rotation.hasActiveVideo(), "Stop must clear all outputs and reject pending frames");

    backend.play();
    waitFor([&] { return frames.size() > beforeStop && singer.hasActiveVideo(); }, 5000, "CDG must restart after Stop");
    waitFor([&] { return backend.state() == MediaBackend::PlayingState; }, 2000, "Restarted CDG must be playing");
    QTest::qSleep(100);
    const auto beforeTrackChange = frames.size();
    backend.setMedia(audioFilename);
    backend.play();
    waitFor([&] { return backend.state() == MediaBackend::PlayingState; }, 3000, "Replacement audio track must start");
    QTest::qWait(100);
    require(frames.size() == beforeTrackChange && !singer.hasActiveVideo() && !preview.hasActiveVideo() &&
                !rotation.hasActiveVideo(), "A track change must discard pending frames from the previous track");

    // Stop before the CDG preroll worker finishes. The state notification can
    // arrive early, but another track must wait for native cleanup.
    backend.setMediaCdg(cdgFilename, audioFilename);
    QSignalSpy stops(&backend, &MediaBackend::stopCompleted);
    QSignalSpy startupStates(&backend, &MediaBackend::stateChanged);
    backend.play();
    backend.rawStop();
    require(stops.isEmpty() && !backend.isPlaybackStopped(), "Stop completion must wait for native CDG cleanup");
    waitFor([&] { return stops.size() == 1 && backend.isPlaybackStopped(); }, 3000,
            "CDG cancellation must emit exactly one completion when the backend is ready");
    for (const auto &event : startupStates)
        require(event.first().value<MediaBackend::State>() != MediaBackend::PlayingState,
                "Cancelling CDG preroll must not deliver a Playing state");

}

static void checkPreviewDialogs(const QString &audioFilename, const QString &cdgFilename, const QString &zipFilename)
{
    const auto looseAudio = QFileInfo(cdgFilename).absoluteDir().filePath(QFileInfo(cdgFilename).completeBaseName() + ".wav");
    require(QFile::copy(audioFilename, looseAudio), "Cannot create a loose CDG pair");
    auto *zip = zip_open(okj::zipFilePath(zipFilename).constData(), ZIP_CREATE, nullptr);
    require(zip, "Cannot create preview ZIP");
    auto discard = qScopeGuard([zip] { zip_discard(zip); });
    for (const auto &[name, path] : {std::pair{"song.wav", audioFilename}, std::pair{"song.cdg", cdgFilename}}) {
        auto *source = zip_source_file(zip, okj::zipFilePath(path).constData(), 0, 0);
        require(source, "Cannot read preview ZIP fixture");
        if (zip_file_add(zip, name, source, ZIP_FL_ENC_UTF_8) < 0) {
            zip_source_free(source);
            require(false, "Cannot add preview ZIP fixture");
        }
    }
    require(zip_close(zip) == 0, "Cannot save preview ZIP");
    discard.dismiss();

    struct Extraction {
        QSemaphore started;
        QSemaphore resume;
        std::atomic_bool pauseNext{true};
        std::mutex mutex;
        QString directory;
    };
    const auto extraction = std::make_shared<Extraction>();
    // This sink only reads a log message and protects its own state. It must not
    // hold a logger lock while the test closes or opens another preview.
    spdlog::callback_logger_st("logger", [extraction](const spdlog::details::log_msg &entry) {
        const auto text = QString::fromUtf8(entry.payload.data(), entry.payload.size());
        const QString marker = " audio file to: ";
        const auto offset = text.indexOf(marker);
        if (offset < 0)
            return;
        {
            const std::lock_guard lock(extraction->mutex);
            extraction->directory = QFileInfo(text.mid(offset + marker.size())).absolutePath();
        }
        extraction->started.release();
        if (extraction->pauseNext.exchange(false))
            extraction->resume.acquire();
    });
    const auto releaseLogger = qScopeGuard([extraction] {
        extraction->resume.release();
        spdlog::drop("logger");
    });
    const auto extractedDirectory = [extraction] {
        const std::lock_guard lock(extraction->mutex);
        return extraction->directory;
    };
    const auto openPreview = [](const QString &filename) {
        auto *dialog = new DlgVideoPreview(filename);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        auto *backend = dialog->findChild<MediaBackend *>();
        require(backend && backend->isMuted(), "Preview must start muted");
        dialog->show();
        return QPointer<DlgVideoPreview>(dialog);
    };

    auto cancelled = openPreview(zipFilename);
    require(extraction->started.tryAcquire(1, 3000), "ZIP extraction must run on a worker");
    const auto cancelledDirectory = extractedDirectory();
    require(QFileInfo(cancelledDirectory).isDir(), "ZIP preparation must own a temporary directory");
    cancelled->close();
    waitFor([&] { return cancelled.isNull(); }, 1000, "Close must not wait for an extracting preview");

    auto reopened = openPreview(cdgFilename);
    extraction->resume.release();
    waitFor([&] { return !QFileInfo::exists(cancelledDirectory); }, 3000, "Cancelled extraction must release its files");
    auto *looseBackend = reopened->findChild<MediaBackend *>();
    waitFor([&] { return looseBackend->state() == MediaBackend::PlayingState; }, 3000,
            "A loose CDG pair must play after reopening");
    require(looseBackend->isMuted(), "Playing a loose pair must preserve preview mute");
    QTest::keyClick(reopened, Qt::Key_Escape);
    waitFor([&] { return reopened.isNull(); }, 3000, "Escape must close a playing preview");

    auto broken = openPreview(zipFilename + ".missing");
    broken->setPlaybackTimeLimit(1);
    waitFor([&] { return broken->findChild<QMessageBox *>() != nullptr; }, 3000, "Missing preview must report an error");
    broken->close();
    waitFor([&] { return broken.isNull(); }, 1000, "A preview error must allow an immediate close");

    auto playing = openPreview(zipFilename);
    auto *zipBackend = playing->findChild<MediaBackend *>();
    QSignalSpy frames(zipBackend, &MediaBackend::frameReady);
    waitFor([&] { return zipBackend->state() == MediaBackend::PlayingState && !frames.isEmpty(); }, 3000,
            "A ZIP preview must decode and play");
    const auto playingDirectory = extractedDirectory();
    require(QFileInfo(playingDirectory).isDir() && zipBackend->isMuted(), "Playing ZIP must retain its extracted files and mute");
    QTest::qWait(1100);
    require(playing && playing->isVisible(), "A closed preview's timer must not affect the reopened preview");
    playing->close();
    require(playing && QFileInfo(playingDirectory).isDir(), "Closing a ZIP preview must retain files until stop completion");
    waitFor([&] { return playing.isNull(); }, 3000, "A playing ZIP preview must close after backend cleanup");
    require(!QFileInfo::exists(playingDirectory), "A closed preview must release extracted files");
}

static void checkPreviewAudio(const QString &cdgFilename)
{
    Settings settings;
    auto *storage = settings.findChild<QSettings *>();
    storage->remove("previewAudioOutputDevice");
    storage->remove("previewStartsMuted");
    const auto restore = qScopeGuard([&] {
        storage->remove("previewAudioOutputDevice");
        storage->remove("previewStartsMuted");
        storage->sync();
    });
    require(settings.previewAudioOutputDevice().isEmpty() && settings.previewStartsMuted(),
            "Preview must default to None and Start previews muted");
    settings.setAudioOutputBmFollowsKaraoke(false);
    settings.setAudioOutputDevice("Default");
    settings.setAudioOutputDeviceBm("Test Speakers");
    require(MediaBackend::getPreviewOutputDevices({}) == QStringList{"Test USB"},
            "The system default and assigned Break Music output must be excluded");
    require(MediaBackend::getPreviewOutputDevices({"Test USB"}).isEmpty(),
            "An output still in use during a pending change must be excluded");
    settings.setAudioOutputDeviceBm("Test USB");
    require(MediaBackend::getPreviewOutputDevices({}).isEmpty(),
            "An independent Break Music output must also be excluded");
    settings.setAudioOutputBmFollowsKaraoke(true);
    require(MediaBackend::getPreviewOutputDevices({}) == QStringList{"Test USB"},
            "Follow Karaoke must reserve the effective Break Music device");

    const auto play = [&](bool usable, bool startsMuted, bool disconnect = false) {
        DlgVideoPreview dialog(cdgFilename);
        auto *backend = dialog.findChild<MediaBackend *>();
        auto *button = dialog.findChild<QToolButton *>("toolButtonMute");
        auto *volume = dialog.findChild<QSlider *>("sliderVolume");
        require(backend && button && button->isEnabled() == usable && backend->isMuted() == startsMuted,
                "The preview controls must reflect the available output and saved mute default");
        require(volume && volume->isEnabled() == usable && volume->value() == 100,
                "The preview volume slider must reflect output availability and start at full volume");
        if (disconnect)
            connected = true;
        dialog.show();
        waitFor([&] { return backend->state() == MediaBackend::PlayingState; }, 3000,
                "Preview video must play even without an audio device");
        if (!usable) {
            button->click();
            require(backend->isMuted(), "A disabled mute button must leave the preview silent");
            return;
        }
        if (startsMuted) {
            waitFor([] { return silentPreviewBuffers > 0; }, 3000, "The preview sink must receive muted audio");
            require(audiblePreviewBuffers == 0, "Start muted must prevent any audible samples at startup");
            button->click();
        }
        waitFor([] { return audiblePreviewBuffers > 0; }, 3000, "Unmuted preview must reach the chosen output");
        const int beforeZero = silentPreviewBuffers;
        volume->setValue(0);
        waitFor([&] { return silentPreviewBuffers > beforeZero; }, 3000, "Zero preview volume must silence the sink");
        require(!backend->isMuted(), "Moving the preview volume slider must not toggle mute");
        const int beforeRestore = audiblePreviewBuffers;
        volume->setValue(100);
        waitFor([&] { return audiblePreviewBuffers > beforeRestore; }, 3000, "Raising preview volume must restore audio");
        const int beforeMute = silentPreviewBuffers;
        button->click();
        waitFor([&] { return silentPreviewBuffers > beforeMute; }, 3000, "Muting must silence the chosen output");
        settings.setPreviewAudioOutputDevice({});
        dialog.validateAudioOutput({});
        require(!button->isEnabled() && !volume->isEnabled() && backend->isMuted(),
                "Changing routes must disable audio in an open preview");
        waitFor([&] { return !dialog.isVisible() && backend->isPlaybackStopped(); }, 3000,
                "The preview must release its audio sink when the route changes");
        settings.setPreviewAudioOutputDevice("Test USB");
    };

    play(false, true);
    settings.setPreviewAudioOutputDevice("Test Speakers");
    settings.setPreviewStartsMuted(false);
    play(false, true);
    settings.setPreviewAudioOutputDevice("Test USB");
    connected = false;
    play(false, true, true);
    settings.setPreviewStartsMuted(true);
    silentPreviewBuffers = audiblePreviewBuffers = 0;
    play(true, true);
    settings.setPreviewStartsMuted(false);
    settings.sync();
    Settings reloaded;
    require(reloaded.previewAudioOutputDevice() == "Test USB" && !reloaded.previewStartsMuted(),
            "The selected device and start-muted preference must survive reopening settings");
    silentPreviewBuffers = audiblePreviewBuffers = 0;
    play(true, false);
}

#ifdef Q_OS_MACOS
static void checkKaraokeMixUsesPreVolumeAudio(const QString &filename, const QString &output)
{
    MediaBackend backend(nullptr, "Recording music tap test", MediaBackend::Karaoke);
    backend.setAudioOutputDevice("Test Speakers");
    backend.setVolume(0);
    backend.setMedia(filename);
    backend.play();
    waitFor([&] { return backend.state() == MediaBackend::PlayingState; }, 3000, "Mix test track must start");

    auto *pad = backend.recordingMusicPad();
    require(pad, "Karaoke must expose a pad before the live volume control");
    const auto releasePad = qScopeGuard([&] { gst_object_unref(pad); });
    auto *mic = gst_element_factory_make("audiotestsrc", nullptr);
    require(mic, "Cannot create the test microphone");
    g_object_set(mic, "is-live", TRUE, "wave", 4, nullptr); // Silence.
    RecordingMix recording;
    QSignalSpy errors(&recording, &RecordingMix::error);
    QSignalSpy finished(&recording, &RecordingMix::finished);
    require(recording.start(mic, pad, output, RecordingMix::Format::Wav, 0, 80), "Mix recording must start");
    QTest::qWait(600);
    backend.rawStop();
    recording.finish();
    waitFor([&] { return finished.size() == 1; }, 4000, "Mix recording must finalize after playback stops");
    require(errors.isEmpty(), "Mix recording must finish without an error");
    QFile wave(output);
    require(wave.open(QIODevice::ReadOnly), "Mix recording must produce a WAV file");
    const auto data = wave.readAll();
    bool hasMusic = false;
    for (qsizetype i = 4096; i + 1 < data.size(); i += 2) {
        if (std::abs(qFromLittleEndian<qint16>(data.constData() + i)) > 1500) {
            hasMusic = true;
            break;
        }
    }
    require(hasMusic, "Muted live playback must still supply backing audio to the recording");
}
#endif

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    gst_init(nullptr, nullptr);
    if (app.arguments().contains("--list-native")) {
        MediaBackend backend(nullptr, "Output probe", MediaBackend::SFX);
        for (const auto &name : backend.getOutputDevices()) {
            std::puts(name.toUtf8().constData());
            std::fflush(stdout);
        }
        return 0;
    }
    // Disable native providers; only the virtual devices should be probed.
    auto *providers = gst_device_provider_factory_list_get_device_providers(GST_RANK_NONE);
    for (auto *entry = providers; entry; entry = entry->next)
        gst_plugin_feature_set_rank(GST_PLUGIN_FEATURE(entry->data), GST_RANK_NONE);
    gst_plugin_feature_list_free(providers);
    gst_device_provider_register(nullptr, "testaudio", GST_RANK_PRIMARY,
                                 test_audio_provider_get_type());
    try {
        checkSettingsOwnershipAndPersistence();
        checkBreakMusicCrossfadeSettings();
        checkKaraokeIntroFadeSettings();
        checkVideoSettingsReuse();
        checkSharedRendering();
        checkBackgroundRendering();
        QTemporaryDir temporary;
        require(temporary.isValid(), "Cannot create temporary audio directory");
        const auto libraryPath = temporary.filePath("openkj.sqlite");
        const auto removeDatabase = qScopeGuard([] { QSqlDatabase::removeDatabase(QSqlDatabase::defaultConnection); });
        auto library = QSqlDatabase::addDatabase("QSQLITE");
        library.setDatabaseName(libraryPath);
        require(library.open(), "Cannot create temporary library database");
        const auto makeTestWave = [](const QString &path, int amplitude, quint32 samples = 240000,
                                     int rightAmplitude = 0,
                                     quint32 silenceStartsAtSample = std::numeric_limits<quint32>::max(),
                                     quint32 toneStartsAtSample = 0, int introAmplitude = 0, int tailAmplitude = 0) {
            QFile file(path);
            require(file.open(QIODevice::WriteOnly), "Cannot create test audio");
            QDataStream wave(&file);
            wave.setByteOrder(QDataStream::LittleEndian);
            const quint16 channels = rightAmplitude ? 2 : 1;
            const quint16 frameBytes = channels * sizeof(qint16);
            wave.writeRawData("RIFF", 4);
            wave << quint32(samples * frameBytes + 36);
            wave.writeRawData("WAVEfmt ", 8);
            wave << quint32(16) << quint16(1) << channels << quint32(8000) << quint32(8000 * frameBytes)
                 << frameBytes << quint16(16);
            wave.writeRawData("data", 4);
            wave << quint32(samples * frameBytes);
            for (quint32 sample = 0; sample < samples; ++sample) {
                const auto tone = std::sin(2.0 * std::numbers::pi * 400.0 * sample / 8000);
                if (channels == 2) {
                    const bool leftTone = sample < samples / 2;
                    wave << qint16(leftTone ? amplitude * tone : 0)
                         << qint16(leftTone ? 0 : rightAmplitude * tone);
                } else {
                    const int level = sample < toneStartsAtSample ? introAmplitude : amplitude;
                    wave << qint16((sample < silenceStartsAtSample ? level : tailAmplitude) * tone);
                }
            }
        };
        const auto filename = temporary.filePath("stop-volume.wav");
        const auto loud = temporary.filePath("loud café #1.wav");
        const auto quiet = temporary.filePath("quiet.wav");
        const auto shortCrossfade = temporary.filePath("short-crossfade.wav");
        makeTestWave(filename, 12000);
        Settings settings;
        settings.setAudioOutputDevice("Default");
        settings.setAudioOutputDeviceBm("Default");
        settings.setAudioOutputBmFollowsKaraoke(false);
        MediaBackend karaoke(nullptr, "Test karaoke", MediaBackend::Karaoke);
        MediaBackend breaks(nullptr, "Test breaks", MediaBackend::BackgroundMusic);
        require(karaoke.getOutputDevices() == QStringList{"Default", "Test Speakers", "Test USB"},
                "Outputs must include real choices and exclude inputs");
        karaoke.setAudioOutputDevice("Test Speakers");
        breaks.setAudioOutputDevice("Test USB");
        require(created == QStringList{"Test Speakers", "Test USB"},
                "Each backend must create its own selected device sink");
        karaoke.setMedia(filename);
        karaoke.play();
        waitFor([&] { return karaoke.state() == MediaBackend::PlayingState; }, 3000, "Expected karaoke to play");
        karaoke.setAudioOutputDevice("Test USB");
        require(created.size() == 2, "Selection must not replace a running sink");
        karaoke.rawStop();
        karaoke.play();
        require(created.size() == 3 && created.last() == "Test USB",
                "Pending selection must apply on restart");
        karaoke.rawStop();
        karaoke.setAudioOutputDevice("Default");
        karaoke.setAudioOutputDevice("Test Speakers");
        require(created.size() == 4, "Returning from Default must allow explicit selection");
        connected = false;
        require(karaoke.getOutputDevices() == QStringList{"Default"},
                "Reopening Settings must refresh disconnected devices");
        karaoke.setAudioOutputDevice("Unavailable output");
        require(created.size() == 4 && karaoke.activeAudioOutputDevice() != "Default",
                "Missing outputs must never switch to Default");
        connected = true;
        settings.setAudioOutputDevice("Test USB");
        MediaBackend restored(nullptr, "Test restored", MediaBackend::Karaoke);
        require(created.size() == 5 && created.last() == "Test USB",
                "Startup must apply the saved output choice");
        settings.setAudioOutputDeviceBm("Test Speakers");
        settings.setAudioOutputBmFollowsKaraoke(true);
        Settings savedSettings;
        require(savedSettings.audioOutputBmFollowsKaraoke(), "Follow preference must persist");
        MediaBackend following(nullptr, "Test following", MediaBackend::BackgroundMusic);
        require(created.size() == 6 && created.last() == "Test USB",
                "Break Music must start on the karaoke output when following");
        settings.setAudioOutputDevice("Default");
        require(settings.effectiveAudioOutputDeviceBm() == "Default",
                "Follow mode must reflect changes to the karaoke output");
        following.setAudioOutputDevice(settings.effectiveAudioOutputDeviceBm());
        require(settings.audioOutputDeviceBm() == "Test Speakers",
                "Following must preserve the independent Break Music choice");
        settings.setAudioOutputBmFollowsKaraoke(false);
        following.setAudioOutputDevice(settings.effectiveAudioOutputDeviceBm());
        require(created.size() == 7 && created.last() == "Test Speakers",
                "Disabling follow must restore the independent output");
        makeTestWave(loud, 28000);
        makeTestWave(quiet, 500);
        makeTestWave(shortCrossfade, 12000, 32000);
        const std::atomic_bool cancelled{false};
        const auto intro = temporary.filePath("karaoke-quiet-intro.wav");
        const auto shortIntro = temporary.filePath("karaoke-short-intro.wav");
        const auto silent = temporary.filePath("karaoke-silent.wav");
        makeTestWave(intro, 12000, 128000, 0, 128000, 96000, 20);
        makeTestWave(shortIntro, 12000, 24000, 0, 24000, 16000);
        makeTestWave(silent, 12000, 256000, 0, 256000, 248000);
        const auto onset = findKaraokeAudioOnset(intro, cancelled);
        require(onset && std::abs(*onset - 12000) <= 50, "A quiet intro must not obscure the first audible music");
        require(findKaraokeAudioOnset(filename, cancelled) == 0, "Immediate audio must be detected at zero");
        require(findKaraokeAudioOnset(shortIntro, cancelled) == 2000, "A short silent intro must be detected");
        require(!findKaraokeAudioOnset(silent, cancelled), "Onsets beyond the intro scan limit must be unknown");
        require(!findKaraokeAudioOnset(temporary.filePath("missing.wav"), cancelled),
                "A file that cannot be decoded must have no onset");
        require(!findKaraokeAudioOnset(intro, std::atomic_bool{true}), "Onset analysis must honor cancellation");
        const auto loudGain = okj::analyzeTrackGain(loud, cancelled);
        const auto quietGain = okj::analyzeTrackGain(quiet, cancelled);
        require(loudGain && *loudGain > 0.0 && *loudGain < 0.7,
                "ReplayGain must attenuate a loud untagged track");
        require(quietGain && *quietGain == 1.0, "Normalization must never boost quiet tracks");

        karaoke.setAudioOutputDevice("Test Speakers");
        karaoke.setAudioNormalizationEnabled(true);
        karaoke.setVolume(80);
        karaoke.setMedia(loud);
        karaoke.play();
        auto *music = karaoke.recordingMusicPad();
        require(music, "Karaoke must expose its live volume input");
        auto *peer = gst_pad_get_peer(music);
        gst_object_unref(music);
        require(peer, "Karaoke music must feed the live volume element");
        auto *volume = gst_pad_get_parent_element(peer);
        gst_object_unref(peer);
        require(volume, "Karaoke must have a live volume element");
        const auto releaseVolume = qScopeGuard([volume] { gst_object_unref(volume); });
        const auto liveGain = [volume] {
            double gain = 0;
            g_object_get(volume, "volume", &gain, nullptr);
            return gain;
        };
        waitFor([&] { return std::abs(liveGain() - 0.8 * *loudGain) < 0.005; }, 3000,
                "Normalization must multiply the existing playback volume");
        require(QFileInfo::exists(temporary.filePath("audio-normalization.sqlite")),
                "Successful analysis must create a cache beside the library database");
        karaoke.setMedia(loud);
        karaoke.play();
        require(std::abs(liveGain() - 0.8 * *loudGain) < 0.005,
                "A repeat play must apply the cached gain before starting playback");
        karaoke.setMedia(quiet);
        karaoke.play();
        require(std::abs(liveGain() - 0.8) < 0.005, "A new track must not inherit the previous gain");
        waitFor([&] {
            return okj::cachedTrackGain(libraryPath, okj::TrackGainKey::fromFile(quiet)) == 1.0;
        }, 3000, "A successful analysis with no attenuation must still be cached");
        karaoke.rawStop();
        makeTestWave(loud, 500, 200000);
        karaoke.setMedia(loud);
        karaoke.play();
        require(std::abs(liveGain() - 0.8) < 0.005,
                "A replaced track must start without the old file's cached gain");
        karaoke.rawStop();
        settings.setAudioOutputDevice("Test Speakers");
        settings.setAudioOutputDeviceBm("Test Speakers");
        const auto stereoWave = temporary.filePath("stereo.wav");
        makeTestWave(stereoWave, 12000, 16000, 12000);
        checkDownmixToMono(stereoWave);
        checkStopAndVolume(filename, MediaBackend::Karaoke);
        checkStopAndVolume(filename, MediaBackend::BackgroundMusic);
        checkBreakMusicKaraokeHandoff(filename);
        checkKaraokeIntroFadePlayback(intro, *onset);
        checkBreakMusicCrossfadePlayback(filename, quiet);
        checkBreakMusicCrossfadeTrigger(filename, shortCrossfade);
#ifdef Q_OS_MACOS
        checkKaraokeMixUsesPreVolumeAudio(filename, temporary.filePath("muted live playback.wav"));
#endif
        const auto cdgFilename = temporary.filePath("shared-video.cdg");
        {
            QFile cdg(cdgFilename);
            require(cdg.open(QIODevice::WriteOnly), "Cannot create test CDG");
            QByteArray packets(24 * 300 * 30, '\0');
            for (int i = 0; i < 300 * 30; ++i) {
                packets[i * 24] = 9;
                if (i % 30 == 0) {
                    packets[i * 24 + 1] = 30; // Load the low palette.
                    packets[i * 24 + 6] = 0x3c; // Color 1: red.
                    packets[i * 24 + 8] = 0x03; // Color 2: green.
                    packets[i * 24 + 9] = 0x30;
                    packets[i * 24 + 11] = 0x0f; // Color 3: blue.
                } else {
                    packets[i * 24 + 1] = 1; // Memory preset.
                    packets[i * 24 + 4] = i < 150 ? 1 : (i < 450 ? 2 : 3);
                }
            }
            const auto lastPacket = packets.size() - 24;
            packets[lastPacket + 1] = 6; // Draw a blue tile over the existing blue screen.
            packets[lastPacket + 4] = 3;
            packets[lastPacket + 5] = 3;
            packets[lastPacket + 6] = 1;
            packets[lastPacket + 7] = 1;
            require(cdg.write(packets) == packets.size(), "Cannot write test CDG");
        }
        const auto corrupt = temporary.filePath("corrupt.wav");
        {
            QFile file(corrupt);
            require(file.open(QIODevice::WriteOnly) && file.write("invalid wave") == 12,
                    "Cannot create corrupt audio fixture");
        }
        const auto silenceAudio = temporary.filePath("karaoke-silent-tail.wav");
        const auto silenceCdg = temporary.filePath("karaoke-silent-tail.cdg");
        const auto lateCdg = temporary.filePath("karaoke-silent-tail-late-draw.cdg");
        constexpr qint64 silenceStartsMs = 19500;
        // A quiet fade tail (-47 dB RMS, -44 dB peak) is not digital zero.
        makeTestWave(silenceAudio, 12000, 240000, 0, silenceStartsMs * 8, 0, 0, 210);
        const auto makeSilentTailCdg = [](const QString &path, int lastDrawSeconds) {
            QFile cdg(path);
            require(cdg.open(QIODevice::WriteOnly), "Cannot create silent-tail CDG");
            QByteArray packets(24 * 300 * 30, '\0');
            packets[0] = 9;
            packets[1] = 1; // Memory preset.
            const auto lastDrawOffset = 24 * 300 * lastDrawSeconds;
            packets[lastDrawOffset] = 9;
            packets[lastDrawOffset + 1] = 6; // Final tile draw, before the closing screen clear.
            const auto clearOffset = packets.size() - 24 * 75;
            for (int repeat = 0; repeat < 16; ++repeat) {
                const auto offset = clearOffset + 24 * repeat;
                packets[offset] = 9;
                packets[offset + 1] = 1; // Black memory preset near end of track.
                packets[offset + 5] = repeat;
            }
            require(cdg.write(packets) == packets.size(), "Cannot write silent-tail CDG");
        };
        makeSilentTailCdg(silenceCdg, 17);
        makeSilentTailCdg(lateCdg, 23);
        require(!findQuietKaraokeTail(intro, cancelled),
                "A long quiet section followed by music must not count as an ending");
        checkKaraokeSilenceHandoff(silenceAudio, silenceCdg, lateCdg, filename, silenceStartsMs);
        checkPlaybackErrorRecovery(filename, {}, corrupt);
        checkPlaybackErrorRecovery(filename, cdgFilename, {});
        checkSharedVideoFrames(filename, cdgFilename);
        makeTestWave(loud, 28000);
        checkStrictOutputSelection(filename);
        checkLiveOutputLoss(filename, {});
        checkLiveOutputLoss(filename, cdgFilename);
        checkPausedOutputRecovery(filename);
        checkOutputReopen(filename, {}, MediaBackend::Karaoke);
        checkOutputReopen(filename, {}, MediaBackend::BackgroundMusic);
        checkOutputReopen(filename, cdgFilename, MediaBackend::VideoPreview);
        const auto archivePath = temporary.filePath(QStringLiteral("歌手 café/演奏 🎤.zip"));
        require(QDir().mkpath(QFileInfo(archivePath).absolutePath()), "Cannot create Unicode archive folder");
        checkPreviewDialogs(loud, cdgFilename, archivePath);
        checkPreviewAudio(cdgFilename);
        spdlog::register_logger(spdlog::default_logger()->clone("logger"));
        const auto releaseArchiveLogger = qScopeGuard([] { spdlog::drop("logger"); });
        const auto notCancelled = std::make_shared<std::atomic_bool>(false);
        const auto detachedDir = temporary.filePath("detached-source");
        require(QDir().mkpath(detachedDir), "Cannot create source folder");
        const auto looseCdg = QDir(detachedDir).filePath("song.cdg");
        const auto looseAudio = QDir(detachedDir).filePath("song.wav");
        require(QFile::copy(cdgFilename, looseCdg) && QFile::copy(loud, looseAudio),
                "Cannot create loose CD+G fixture");
        const auto cancelledPair = std::make_shared<std::atomic_bool>(true);
        const auto cancelledPreparation = prepareKaraokePair(looseCdg, cancelledPair);
        require(!cancelledPreparation.directory && cancelledPreparation.audioFile.isEmpty(), "Cancelled preparation must not stage media");
        QString stagedDir;
        {
            const auto prepared = prepareKaraokePair(looseCdg, notCancelled);
            require(prepared.error.isEmpty() && prepared.directory && prepared.cdgLastDrawMs.value_or(0) > 0 &&
                    prepared.sourceGainKey == okj::TrackGainKey::fromFile(looseAudio),
                    "Loose CD+G preparation must stage both files and retain the original cache key");
            stagedDir = prepared.directory->path();
            require(QDir(detachedDir).removeRecursively(), "Cannot simulate a detached source");
            karaoke.setMediaCdg(prepared.cdgFile, prepared.audioFile, prepared.sourceGainKey,
                                prepared.directory, prepared.cdgLastDrawMs);
        }
        require(QFileInfo(stagedDir).isDir(), "Backend must own the staged CD+G directory");
        karaoke.play();
        waitFor([&] { return karaoke.state() == MediaBackend::PlayingState; }, 3000,
                "Staged CD+G must play after detaching the source");
        karaoke.rawStop();
        karaoke.setMedia(filename);
        waitFor([&] { return !QFileInfo::exists(stagedDir); }, 3000,
                "Replacing the track must release its staged directory");

        const auto playArchive = [&] {
            const auto prepared = prepareKaraokeZip(archivePath, notCancelled);
            require(prepared.error.isEmpty() && prepared.sourceGainKey && prepared.directory,
                    "Cannot prepare the ZIP for karaoke playback");
            karaoke.setMediaCdg(prepared.cdgFile, prepared.audioFile, prepared.sourceGainKey,
                                prepared.directory, prepared.cdgLastDrawMs);
            karaoke.play();
            return prepared.directory->path();
        };
        const auto archiveKey = okj::TrackGainKey::fromFile(archivePath);
        const auto extractedDir = playArchive();
        require(QFileInfo(extractedDir).isDir(), "ZIP playback must use the original extraction directory");
        waitFor([&] { return okj::cachedTrackGain(libraryPath, archiveKey).has_value(); }, 3000,
                "ZIP playback must cache analysis against the archive path");
        waitFor([&] { return karaoke.state() == MediaBackend::PlayingState; }, 3000,
                "Prepared ZIP must start karaoke playback");
        karaoke.rawStop();
        playArchive();
        require(std::abs(liveGain() - 0.8 * *loudGain) < 0.005,
                "A newly extracted copy must start at the cached archive gain");
        karaoke.rawStop();
        const auto scanArchive = temporary.filePath("library.zip");
        require(QFile::copy(archivePath, scanArchive), "Cannot create library ZIP fixture");
        const auto missing = temporary.filePath("disconnected.mp4");
        const auto unavailable = temporary.filePath("unavailable.zip");
        QSqlQuery query(library);
        require(query.exec("CREATE TABLE dbSongs (path TEXT NOT NULL)"), "Cannot create a test karaoke library");
        require(query.prepare("INSERT INTO dbSongs VALUES (?)"), "Cannot prepare a test karaoke library entry");
        for (const auto &path : {scanArchive, cdgFilename, missing, unavailable}) {
            query.bindValue(0, path);
            require(query.exec(), "Cannot insert a test karaoke library entry");
        }
        query.finish();
        const auto scanControl = std::make_shared<okj::LibraryNormalizationControl>();
        const auto scan = [&] {
            auto future = QtConcurrent::run(okj::scanLibraryTrackGains, libraryPath, scanControl,
                                            okj::trackGainCacheGeneration());
            future.waitForFinished();
            require(future.resultCount() == 1 && future.result().error.isEmpty(),
                    "Background normalization must finish without a database error");
            require(future.progressMaximum() == 4 && future.progressValue() == 4,
                    "Scan progress must include every library row");
            return future.result();
        };
        const auto initialScan = scan();
        require(initialScan.saved == 2 && initialScan.cached == 0 && initialScan.unavailable == 2,
                "Scan must save new gains and report unavailable tracks separately");
        require(okj::cachedTrackGain(libraryPath, okj::TrackGainKey::fromFile(scanArchive)).has_value(),
                "Library ZIP analysis must be saved against the archive");
        const auto companion = QFileInfo(cdgFilename).absoluteDir().filePath(QFileInfo(cdgFilename).completeBaseName() + ".wav");
        require(okj::cachedTrackGain(libraryPath, okj::TrackGainKey::fromFile(companion)).has_value(),
                "Loose CDG analysis must be saved against its companion audio");
        const auto subsequentScan = scan();
        require(subsequentScan.saved == 0 && subsequentScan.cached == 2 && subsequentScan.unavailable == 2,
                "A subsequent scan must count cached tracks separately from unavailable tracks");
        require(QFile::copy(loud, missing), "Cannot restore the disconnected track");
        const auto reconnectedScan = scan();
        require(reconnectedScan.saved == 1 && reconnectedScan.cached == 2 && reconnectedScan.unavailable == 1,
                "A later scan must analyze a track that was previously disconnected");
        require(okj::cachedTrackGain(libraryPath, okj::TrackGainKey::fromFile(missing)).has_value(),
                "Scan must cache directly playable library files");

        const auto cache = temporary.filePath("audio-normalization.sqlite");
        const auto oldCache = temporary.filePath("previous-normalization.sqlite");
        require(QFile::rename(cache, oldCache), "Cannot move the old normalization cache aside");
        const auto rebuiltScan = scan();
        require(rebuiltScan.saved == 3 && rebuiltScan.cached == 0 && rebuiltScan.unavailable == 1 &&
                rebuiltScan.changed == 0 && rebuiltScan.failed == 0 && rebuiltScan.cacheFailures == 0,
                "A fresh cache must rebuild using the existing library");
        require(QFileInfo::exists(oldCache) && QFileInfo::exists(cache),
                "Rebuilding must create a cache beside the library and preserve the moved cache");
        for (const auto &path : {scanArchive, companion, missing}) {
            require(okj::cachedTrackGain(libraryPath, okj::TrackGainKey::fromFile(path)).has_value(),
                    "Rebuilt cache must contain the gains for every available track");
        }

        require(query.prepare("INSERT INTO dbSongs VALUES (?)"), "Cannot prepare corrupt-track fixture");
        query.addBindValue(corrupt);
        require(query.exec(), "Cannot insert corrupt-track fixture");
        query.finish();
        const auto interruptedTrack = scanControl->beginTrack();
        scanControl->setPaused(true);
        require(interruptedTrack && interruptedTrack->load() && !scanControl->beginTrack(),
                "Starting karaoke must cancel active analysis and block new tracks");
        auto pausedScan = QtConcurrent::run(okj::scanLibraryTrackGains, libraryPath, scanControl,
                                            okj::trackGainCacheGeneration());
        QTest::qWait(150);
        require(!pausedScan.isFinished(), "Background scanning must wait during karaoke");
        scanControl->setPaused(false);
        pausedScan.waitForFinished();
        require(pausedScan.resultCount() == 1 && pausedScan.progressMaximum() == 5 &&
                pausedScan.progressValue() == 5, "Resuming a scan must check the full library");
        const auto resumedScan = pausedScan.result();
        require(resumedScan.failed == 1 && resumedScan.saved == 0 && resumedScan.cached == 3 &&
                resumedScan.unavailable == 1, "A failed decode must be reported separately from other results");

        const auto generation = okj::trackGainCacheGeneration();
        require(okj::clearTrackGainCache(libraryPath).isEmpty(), "Could not clear the normalization cache");
        require(okj::cacheTrackGain(libraryPath, archiveKey, 0.5, generation) == okj::GainCacheWrite::Stale,
                "Old analysis must not refill a cleared cache");
        require(QDir().mkdir(cache), "Cannot simulate an unwritable cache path");
        auto blockedScan = QtConcurrent::run(okj::scanLibraryTrackGains, libraryPath, scanControl,
                                             okj::trackGainCacheGeneration());
        blockedScan.waitForFinished();
        require(!blockedScan.result().error.isEmpty(), "An unwritable cache must fail before analysis");
        std::puts("Settings ownership/persistence, live video preferences, audio routing, fades, and preview checks passed");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
