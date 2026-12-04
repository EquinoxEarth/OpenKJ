#ifndef LIBRARYTRACKHEALTH_H
#define LIBRARYTRACKHEALTH_H

#include <QDateTime>
#include <QString>
#include <atomic>

class QSqlDatabase;

namespace okj {

// Values are stored in the karaoke database. Append new values before Cancelled.
enum class LibraryTrackIssue {
    NotChecked = 0,
    NoIssueFound = 1,
    SourceUnavailable = 2,
    FileMissing = 3,
    FileUnreadable = 4,
    FileEmpty = 5,
    MissingAudio = 6,
    EmptyAudio = 7,
    UnreadableAudio = 8,
    InvalidArchive = 9,
    PlaybackFailed = 10,
    Cancelled = -1,
};

struct LibraryTrackHealth {
    bool flagged{};
    bool excluded{};
    LibraryTrackIssue issue{LibraryTrackIssue::NotChecked};
    QDateTime checkedAt;
};

// Each change is scoped to the expected library row and path. An empty result means success.
QString setLibraryTrackFlag(QSqlDatabase &database, int songId, const QString &path, bool flagged);
QString setLibraryTrackExcluded(QSqlDatabase &database, int songId, const QString &path, bool excluded);
QString markLibraryTrackBad(QSqlDatabase &database, int songId, const QString &path);
// A playback failure remains open until a check finds a specific issue or the host clears it.
QString saveLibraryTrackCheck(QSqlDatabase &database, int songId, const QString &path, LibraryTrackIssue issue);

// A quick structural check. Run it off the GUI thread when accessing library media.
LibraryTrackIssue checkLibraryTrack(const QString &path, const QString &sourceRoot, const std::atomic_bool &cancelled);
QString libraryTrackIssueLabel(LibraryTrackIssue issue);

} // namespace okj

#endif // LIBRARYTRACKHEALTH_H
