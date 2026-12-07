#ifndef TRACKKEYESTIMATOR_H
#define TRACKKEYESTIMATOR_H

#include "trackkeyanalysis.h"

namespace okj {
TrackKeyResult estimateTrackKey(const QString &libraryPath, const QString &trackPath,
                                const std::atomic_bool &cancelled);
}

#endif
