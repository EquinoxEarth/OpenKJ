#ifndef TRACKKEYANALYSIS_H
#define TRACKKEYANALYSIS_H

#include <QString>
#include <atomic>
#include <optional>

namespace okj {

enum class TrackKeyStatus {
    Estimated,
    NoKey,
    Unavailable,
    DecodeFailed,
    TimedOut,
    Cancelled,
    SourceChanged,
};

struct MusicalKey {
    int pitchClass; // C = 0, B = 11.
    bool minor;
};

struct TrackKeyResult {
    TrackKeyStatus status;
    std::optional<MusicalKey> key;
};

// Resolve loose CD+G to its audio companion. Keep ZIP paths so the cache can
// check the original archive, even though GStreamer decodes a temporary file.
QString resolveTrackKeySource(const QString &path);
TrackKeyResult analyzeTrackKeyAudio(const QString &sourcePath, const std::atomic_bool &cancelled);

} // namespace okj

#endif // TRACKKEYANALYSIS_H
