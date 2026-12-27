#pragma once

#include <QByteArray>
#include <QString>
#include <gst/gst.h>
#include <memory>

namespace spdlog { class logger; }

namespace okj {

QByteArray audioSinkDeviceId(GstElement *sink);
void watchAudioOutputReopens(GstElement *pipeline);

// A guard belongs to one explicitly selected sink, including across normal
// stop/start cycles. A failed sink must be replaced before playback can resume.
class AudioOutputGuard {
public:
    virtual ~AudioOutputGuard() = default;
    virtual bool check() = 0;
    virtual QString failure() const = 0;
    virtual void block() = 0;
};

std::shared_ptr<AudioOutputGuard> guardAudioOutput(GstElement *sink, const QByteArray &id,
                                                  const QString &name, const QString &role,
                                                  std::shared_ptr<spdlog::logger> logger);

} // namespace okj
