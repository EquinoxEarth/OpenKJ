#include "librarytrackhealth.h"

#include "mzarchive.h"
#include "okjutil.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace {

QString tr(const char *message)
{
    return QCoreApplication::translate("LibraryTrackHealth", message);
}

QString updateHealth(QSqlDatabase &database, int songId, const QString &path, const QString &assignment,
                     const QVariantList &values)
{
    QSqlQuery query(database);
    if (!query.prepare("UPDATE dbSongs SET " + assignment
                       + " WHERE songid = ? AND path = ? AND COALESCE(discid, '') <> '!!DROPPED!!'"))
        return query.lastError().text();
    for (const auto &value : values)
        query.addBindValue(value);
    query.addBindValue(songId);
    query.addBindValue(path);
    if (!query.exec())
        return query.lastError().text();
    if (query.numRowsAffected() != 1)
        return tr("The library entry changed. Refresh the library and try again.");
    return {};
}

okj::LibraryTrackIssue checkFile(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists())
        return okj::LibraryTrackIssue::FileMissing;
    if (!info.isFile())
        return okj::LibraryTrackIssue::FileUnreadable;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return okj::LibraryTrackIssue::FileUnreadable;
    if (file.size() == 0)
        return okj::LibraryTrackIssue::FileEmpty;
    return okj::LibraryTrackIssue::NoIssueFound;
}

} // namespace

QString okj::setLibraryTrackFlag(QSqlDatabase &database, int songId, const QString &path, bool flagged)
{
    return updateHealth(database, songId, path, "healthFlagged = ?", {flagged});
}

QString okj::setLibraryTrackExcluded(QSqlDatabase &database, int songId, const QString &path, bool excluded)
{
    return updateHealth(database, songId, path, "healthExcluded = ?", {excluded});
}

QString okj::markLibraryTrackBad(QSqlDatabase &database, int songId, const QString &path)
{
    return updateHealth(database, songId, path, "healthFlagged = 1, healthExcluded = 1", {});
}

QString okj::saveLibraryTrackCheck(QSqlDatabase &database, int songId, const QString &path, LibraryTrackIssue issue)
{
    if (issue == LibraryTrackIssue::Cancelled)
        return tr("The media check did not complete.");
    const auto value = static_cast<int>(issue);
    if (issue == LibraryTrackIssue::NotChecked)
        return updateHealth(database, songId, path, "healthIssue = ?, healthCheckedAt = NULL", {value});

    const auto checkedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    if (issue == LibraryTrackIssue::PlaybackFailed) {
        // Keep any more specific result of a prior media check.
        return updateHealth(database, songId, path,
                            "healthIssue = CASE WHEN healthIssue IN (0, 1) THEN ? ELSE healthIssue END, "
                            "healthCheckedAt = CASE WHEN healthIssue IN (0, 1) THEN ? ELSE healthCheckedAt END",
                            {value, checkedAt});
    }
    if (issue == LibraryTrackIssue::NoIssueFound) {
        // Structural checks cannot verify a prior decoder failure was resolved.
        return updateHealth(database, songId, path,
                            "healthIssue = CASE WHEN healthIssue = ? THEN healthIssue ELSE ? END, healthCheckedAt = ?",
                            {static_cast<int>(LibraryTrackIssue::PlaybackFailed), value, checkedAt});
    }
    return updateHealth(database, songId, path, "healthIssue = ?, healthCheckedAt = ?",
                        {value, checkedAt});
}

okj::LibraryTrackIssue okj::checkLibraryTrack(const QString &path, const QString &sourceRoot,
                                             const std::atomic_bool &cancelled)
{
    if (cancelled.load())
        return LibraryTrackIssue::Cancelled;

    auto issue = checkFile(path);
    if (issue == LibraryTrackIssue::NoIssueFound && !cancelled.load()) {
        if (path.endsWith(".zip", Qt::CaseInsensitive)) {
            MzArchive archive(path);
            if (!archive.isValidKaraokeFile(false, &cancelled))
                issue = LibraryTrackIssue::InvalidArchive;
        } else if (path.endsWith(".cdg", Qt::CaseInsensitive)) {
            const auto audio = findMatchingAudioFile(path);
            switch (checkFile(audio)) {
            case LibraryTrackIssue::FileMissing: issue = LibraryTrackIssue::MissingAudio; break;
            case LibraryTrackIssue::FileEmpty: issue = LibraryTrackIssue::EmptyAudio; break;
            case LibraryTrackIssue::FileUnreadable: issue = LibraryTrackIssue::UnreadableAudio; break;
            default: break;
            }
        }
    }

    // A volume can disconnect between the first file lookup and checking its contents or companion.
    if (issue != LibraryTrackIssue::NoIssueFound && !sourceRoot.isEmpty() && !cancelled.load()) {
        const QFileInfo source(sourceRoot);
        if (!source.isDir() || !source.isReadable())
            issue = LibraryTrackIssue::SourceUnavailable;
    }
    return cancelled.load() ? LibraryTrackIssue::Cancelled : issue;
}

QString okj::libraryTrackIssueLabel(LibraryTrackIssue issue)
{
    switch (issue) {
    case LibraryTrackIssue::NotChecked: return tr("Not checked");
    case LibraryTrackIssue::NoIssueFound: return tr("Quick check passed");
    case LibraryTrackIssue::SourceUnavailable: return tr("Source unavailable");
    case LibraryTrackIssue::FileMissing: return tr("File missing");
    case LibraryTrackIssue::FileUnreadable: return tr("File unreadable");
    case LibraryTrackIssue::FileEmpty: return tr("File is empty");
    case LibraryTrackIssue::MissingAudio: return tr("CD+G audio file missing");
    case LibraryTrackIssue::EmptyAudio: return tr("CD+G audio file is empty");
    case LibraryTrackIssue::UnreadableAudio: return tr("CD+G audio file unreadable");
    case LibraryTrackIssue::InvalidArchive: return tr("Invalid karaoke ZIP");
    case LibraryTrackIssue::PlaybackFailed: return tr("Playback failed");
    case LibraryTrackIssue::Cancelled: return tr("Check cancelled");
    }
    return tr("Unknown issue");
}
