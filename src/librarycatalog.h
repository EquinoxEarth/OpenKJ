#ifndef LIBRARYCATALOG_H
#define LIBRARYCATALOG_H

#include <QHash>
#include <QList>
#include <QString>
#include <atomic>

namespace okj {

struct LibraryVersion {
    int songId{};
    QString songIdText;
    QString company;
    QString path;
};

struct LibraryVersionGroup {
    QString artist;
    QString title;
    QList<LibraryVersion> versions;
    bool hasSameCompanyRepeat{};
};

struct LibraryCatalogResult {
    qsizetype totalTracks{};
    qsizetype excludedTracks{};
    qsizetype extraEntries{};
    QHash<QString, qsizetype> companyCounts;
    qsizetype unknownCompanyTracks{};
    QList<LibraryVersionGroup> groups;
    QString error;
    bool cancelled{};
};

struct LibraryCopyResult {
    QList<QList<int>> copyGroups;
    QList<int> unavailableSongIds;
    bool cancelled{};
};

// Run on a worker. The catalog owns its SQLite read connection on that thread.
LibraryCatalogResult scanLibraryCatalog(const QString &databasePath, const std::atomic_bool &cancelled);
LibraryCopyResult verifyLibraryCopies(const QList<LibraryVersion> &versions, const std::atomic_bool &cancelled);

}

#endif // LIBRARYCATALOG_H
