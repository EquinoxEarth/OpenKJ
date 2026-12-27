#include "audiooutputguard.h"

#include <QCoreApplication>
#include <atomic>
#include <spdlog/logger.h>
#include <utility>

#ifdef Q_OS_MACOS
#include <Block.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#endif

namespace okj {

#ifdef Q_OS_MACOS
static bool isCoreAudioSink(GstElement *sink)
{
    auto *factory = gst_element_get_factory(sink);
    return factory && g_str_equal(gst_plugin_feature_get_name(factory), "osxaudiosink");
}
#endif

QByteArray audioSinkDeviceId(GstElement *sink)
{
    if (!sink)
        return {};
    const auto *property = g_object_class_find_property(G_OBJECT_GET_CLASS(sink), "unique-id");
    if (!property || G_PARAM_SPEC_VALUE_TYPE(property) != G_TYPE_STRING ||
        !(property->flags & G_PARAM_READABLE) || !(property->flags & G_PARAM_WRITABLE))
        return {};
    gchar *id = nullptr;
#ifdef Q_OS_MACOS
    // osxaudiosink's getter itself doesn't lock. Protect the string copy
    // against its READY -> NULL cleanup and NULL -> READY ID replacement.
    const bool lock = isCoreAudioSink(sink);
    if (lock)
        GST_OBJECT_LOCK(sink);
#endif
    g_object_get(sink, "unique-id", &id, nullptr);
#ifdef Q_OS_MACOS
    if (lock)
        GST_OBJECT_UNLOCK(sink);
#endif
    const QByteArray result(id);
    g_free(id);
    return result;
}

// A child can be reset while playbin stays PLAYING. Its next open can happen
// before the GUI drains the bus. Restore the ID on the synchronous close
// notification, when the sink is still serialized by its state-change lock.
static constexpr auto pinnedUidKey = "openkj-pinned-output-uid";

void watchAudioOutputReopens(GstElement *pipeline)
{
    auto *bus = gst_element_get_bus(pipeline);
    if (!bus)
        return;
    gst_bus_set_sync_handler(bus, +[](GstBus *, GstMessage *message, gpointer) {
        if (GST_MESSAGE_TYPE(message) != GST_MESSAGE_STATE_CHANGED || !GST_MESSAGE_SRC(message))
            return GST_BUS_PASS;
        GstState state;
        gst_message_parse_state_changed(message, nullptr, &state, nullptr);
        if (state == GST_STATE_NULL) {
            auto *source = G_OBJECT(GST_MESSAGE_SRC(message));
            const auto *id = static_cast<const char *>(g_object_get_data(source, pinnedUidKey));
            if (id && audioSinkDeviceId(GST_ELEMENT(source)).isEmpty())
                g_object_set(source, "unique-id", id, nullptr);
        }
        return GST_BUS_PASS;
    }, nullptr, nullptr);
    gst_object_unref(bus);
}

namespace {

#ifdef Q_OS_MACOS
constexpr AudioObjectPropertyAddress address(AudioObjectPropertySelector selector)
{
    return {selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
}

template<class T>
bool readProperty(AudioObjectID object, AudioObjectPropertySelector selector, T &value)
{
    const auto property = address(selector);
    UInt32 size = sizeof(value);
    return AudioObjectGetPropertyData(object, &property, 0, nullptr, &size, &value) == noErr &&
           size == sizeof(value);
}

QByteArray liveDeviceUid(AudioDeviceID device)
{
    UInt32 alive = 0;
    CFStringRef uid = nullptr;
    if (!device || !readProperty(device, kAudioDevicePropertyDeviceIsAlive, alive) || !alive ||
        !readProperty(device, kAudioDevicePropertyDeviceUID, uid) || !uid)
        return {};
    const auto result = QString::fromCFString(uid).toUtf8();
    CFRelease(uid);
    return result;
}

// CoreAudio dispatches these property changes outside the audio I/O callback.
// Keep the exact copied block for removal. A queued block only holds a weak
// reference to the guard and cannot keep a discarded pipeline alive.
class DeviceWatch {
public:
    DeviceWatch(AudioDeviceID device, AudioObjectPropertyListenerBlock listener)
        : callback(Block_copy(listener))
    {
        properties[0].object = device;
        for (const auto &property : properties) {
            error = AudioObjectAddPropertyListenerBlock(property.object, &property.address, queue, callback);
            if (error != noErr)
                break;
            ++registered;
        }
    }

    ~DeviceWatch()
    {
        while (registered) {
            const auto &property = properties[--registered];
            AudioObjectRemovePropertyListenerBlock(property.object, &property.address, queue, callback);
        }
        Block_release(callback);
    }

    OSStatus status() const { return error; }

    DeviceWatch(const DeviceWatch &) = delete;
    DeviceWatch &operator=(const DeviceWatch &) = delete;

private:
    struct Property {
        AudioObjectID object;
        AudioObjectPropertyAddress address;
    };
    Property properties[4] = {
        {kAudioObjectUnknown, address(kAudioDevicePropertyDeviceIsAlive)},
        {kAudioObjectSystemObject, address(kAudioHardwarePropertyDevices)},
        {kAudioObjectSystemObject, address(kAudioHardwarePropertyDefaultOutputDevice)},
        {kAudioObjectSystemObject, address(kAudioHardwarePropertyServiceRestarted)}
    };
    size_t registered = 0;
    OSStatus error = noErr;
    dispatch_queue_t queue = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
    AudioObjectPropertyListenerBlock callback;
};
#endif

class OutputGuard final : public AudioOutputGuard, public std::enable_shared_from_this<OutputGuard> {
public:
    OutputGuard(GstElement *output, QByteArray id, QString name, QString role,
                std::shared_ptr<spdlog::logger> logger)
        : expected(std::move(id)), name(std::move(name)), role(std::move(role)), logger(std::move(logger))
    {
        g_weak_ref_init(&sink, output);
    }

    ~OutputGuard() override { g_weak_ref_clear(&sink); }

    void attach(GstElement *output)
    {
        if (expected.isEmpty() || !output) {
            reject("missing sink or required UID");
            return;
        }
        verifySink(output);
        if (blocked)
            return;
        g_object_set_data_full(G_OBJECT(output), pinnedUidKey, g_strdup(expected.constData()), g_free);

        using Reference = std::shared_ptr<OutputGuard>;
        const auto release = +[](gpointer data, GClosure *) { delete static_cast<Reference *>(data); };
        g_signal_connect_data(output, "notify::unique-id",
            G_CALLBACK(+[](GstElement *element, GParamSpec *, gpointer data) {
                auto &guard = **static_cast<Reference *>(data);
                if (isOpen(element))
                    guard.verifySink(element);
            }), new Reference(shared_from_this()), release, G_CONNECT_DEFAULT);
#ifdef Q_OS_MACOS
        native = isCoreAudioSink(output);
        if (native) {
            // osxaudiosink commits the resolved ID and emits notify::device
            // synchronously on NULL -> READY, even for a child-only reopen.
            g_signal_connect_data(output, "notify::device",
                G_CALLBACK(+[](GstElement *element, GParamSpec *, gpointer data) {
                    (*static_cast<Reference *>(data))->opened(element);
                }), new Reference(shared_from_this()), release, G_CONNECT_DEFAULT);
        }
#endif
        auto *pad = gst_element_get_static_pad(output, "sink");
        if (!pad) {
            reject("no sink pad");
            return;
        }
        const auto flags = GstPadProbeType(GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_BUFFER_LIST |
                                           GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM);
        auto *reference = new Reference(shared_from_this());
        if (!gst_pad_add_probe(pad, flags, +[](GstPad *, GstPadProbeInfo *info, gpointer data) {
            auto &guard = **static_cast<Reference *>(data);
            if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM) {
                if (GST_EVENT_TYPE(gst_pad_probe_info_get_event(info)) == GST_EVENT_STREAM_START)
                    guard.firstBuffer = true;
                return GST_PAD_PROBE_OK;
            }
            // Never enumerate hardware, wait for a state transition, or touch
            // the UI on the streaming path. Verify the first buffer after
            // each stream start, including a reset internal to playbin.
            if (std::exchange(guard.firstBuffer, false))
                guard.verifyFirstBuffer();
            return guard.blocked.load() ? GST_PAD_PROBE_DROP : GST_PAD_PROBE_OK;
        }, reference, +[](gpointer data) { delete static_cast<Reference *>(data); })) {
            delete reference;
            reject("could not protect the sink pad");
        }
        gst_object_unref(pad);
    }

    bool check() override
    {
        if (blocked)
            return false;
        auto *output = GST_ELEMENT(g_weak_ref_get(&sink));
        if (!output) {
            reject("sink was released");
            return false;
        }
        // Poll cached sink properties only. In particular, do not wait on a
        // CD+G worker opening or closing a device while the GUI is polling.
        if (GST_STATE_TRYLOCK(output)) {
            if (isOpen(output))
                verifySink(output);
            GST_STATE_UNLOCK(output);
        }
        gst_object_unref(output);
        return !blocked;
    }

    QString failure() const override
    {
        return QCoreApplication::translate("AudioOutputGuard",
            "The selected audio output could not be verified. Reconnect it or choose another output.");
    }

    void block() override { blocked = true; }

private:
    static bool isOpen(GstElement *output)
    {
        GST_OBJECT_LOCK(output);
        const bool active = GST_STATE_TARGET(output) >= GST_STATE_READY && GST_STATE(output) >= GST_STATE_READY;
        GST_OBJECT_UNLOCK(output);
        return active;
    }

    void reject(const char *reason)
    {
        if (!blocked.exchange(true) && logger)
            logger->error("{} Output '{}' blocked, required UID '{}', reason: {}",
                          role.toStdString(), name.toStdString(), expected.toStdString(), reason);
    }

    void verifySink(GstElement *output)
    {
        const auto actual = audioSinkDeviceId(output);
        if (actual != expected && !blocked.exchange(true) && logger)
            logger->error("{} Output '{}' changed, required UID '{}', sink UID '{}'",
                          role.toStdString(), name.toStdString(), expected.toStdString(), actual.toStdString());
    }

    void verifyFirstBuffer()
    {
        auto *output = GST_ELEMENT(g_weak_ref_get(&sink));
        if (!output) {
            reject("sink disappeared before first buffer");
            return;
        }
        verifySink(output);
#ifdef Q_OS_MACOS
        if (native && !verified)
            reject("no verified CoreAudio device before first buffer");
#endif
        gst_object_unref(output);
    }

    GWeakRef sink;
    const QByteArray expected;
    const QString name;
    const QString role;
    const std::shared_ptr<spdlog::logger> logger;
    std::atomic_bool blocked{false};
    bool firstBuffer = true; // Serialized data on the sink pad only.

#ifdef Q_OS_MACOS
    bool native = false;
    std::atomic_int verified{0};
    std::atomic_uint64_t generation{0};
    std::unique_ptr<DeviceWatch> watch;

    void opened(GstElement *output)
    {
        // GStreamer emits notify::device after dropping the sink's object
        // lock and before committing READY. Don't wait for that transition.
        gint device = 0;
        GST_OBJECT_LOCK(output);
        const bool opening = GST_STATE(output) == GST_STATE_NULL && GST_STATE_TARGET(output) >= GST_STATE_READY;
        g_object_get(output, "device", &device, nullptr);
        GST_OBJECT_UNLOCK(output);
        if (!opening) {
            if (isOpen(output) && device != verified)
                reject("CoreAudio device ID changed during playback");
            return;
        }

        verified = 0;
        const auto current = ++generation;
        verifySink(output);
        if (device <= 0)
            reject("no CoreAudio device ID on open");
        if (blocked)
            return;

        const auto weak = weak_from_this();
        watch = std::make_unique<DeviceWatch>(device, ^(UInt32 count, const AudioObjectPropertyAddress *changes) {
            if (auto guard = weak.lock()) {
                if (guard->generation != current)
                    return;
                bool reset = false;
                for (UInt32 i = 0; i < count; ++i)
                    reset |= changes[i].mSelector == kAudioHardwarePropertyServiceRestarted;
                guard->hardwareChanged(device, current, reset);
            }
        });
        const auto actual = liveDeviceUid(device);
        if (watch->status() != noErr || actual != expected)
            block();
        else
            verified = device;
        if (logger)
            logger->log(blocked ? spdlog::level::err : spdlog::level::info,
                        "{} Output '{}' opened CoreAudio device {}, required UID '{}', live UID '{}', "
                        "listener status={}, blocked={}",
                        role.toStdString(), name.toStdString(), device, expected.toStdString(),
                        actual.toStdString(), watch->status(), blocked.load());
    }

    void hardwareChanged(AudioDeviceID device, uint64_t current, bool reset)
    {
        auto *output = GST_ELEMENT(g_weak_ref_get(&sink));
        if (!output)
            return;
        if (isOpen(output)) {
            const auto actual = liveDeviceUid(device);
            // A prior listener may still have work queued after a normal
            // stop and reopen. Its observation belongs to that opening only.
            GST_OBJECT_LOCK(output);
            const bool relevant = generation == current && GST_STATE_TARGET(output) >= GST_STATE_READY &&
                                  GST_STATE(output) >= GST_STATE_READY;
            if (relevant && (reset || actual != expected))
                block();
            GST_OBJECT_UNLOCK(output);
            if (relevant && logger) {
                AudioDeviceID systemDefault = kAudioObjectUnknown;
                readProperty(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, systemDefault);
                logger->log(blocked ? spdlog::level::err : spdlog::level::info,
                            "{} CoreAudio change, device {}, required UID '{}', live UID '{}', "
                            "default device {}, reset={}, blocked={}",
                            role.toStdString(), device, expected.toStdString(), actual.toStdString(),
                            systemDefault, reset, blocked.load());
            }
        }
        gst_object_unref(output);
    }
#endif
};

} // namespace

std::shared_ptr<AudioOutputGuard> guardAudioOutput(GstElement *sink, const QByteArray &id,
                                                  const QString &name, const QString &role,
                                                  std::shared_ptr<spdlog::logger> logger)
{
    auto guard = std::make_shared<OutputGuard>(sink, id, name, role, std::move(logger));
    guard->attach(sink);
    return guard;
}

} // namespace okj
