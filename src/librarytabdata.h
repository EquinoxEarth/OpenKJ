#ifndef OPENKJ_LIBRARYTABDATA_H
#define OPENKJ_LIBRARYTABDATA_H

#include "librarytrackhealth.h"
#include <QList>
#include <QString>
#include <atomic>

namespace okj {

struct LibraryProblemTrack {
    int id{};
    QString artist;
    QString title;
    QString songId;
    QString path;
    LibraryTrackHealth health;
};

struct LibraryProblems {
    QList<LibraryProblemTrack> tracks;
    qsizetype checked{};
    qsizetype checkedOfflineSources{};
    QString error;
    bool cancelled{};
};

LibraryProblems readLibraryProblems(const QString &databasePath, const std::atomic_bool &cancelled);
LibraryProblems checkLibraryTracks(const QString &databasePath, int id, const QString &path,
                                  const std::atomic_bool &cancelled);

}

#endif
