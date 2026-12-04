#ifndef LIBRARYCOMPANYPRIORITY_H
#define LIBRARYCOMPANYPRIORITY_H

#include <QStringList>
#include <QStringView>

namespace okj {

// Rows are in priority order. A folder's prefixes are also in priority order.
using CompanyPriority = QList<QStringList>;

inline QString karaokeCompanyPrefix(QStringView songId)
{
    songId = songId.trimmed();
    qsizetype length = 0;
    while (length < songId.size() && (songId[length].isLetter() || (length > 0 && songId[length].isMark())))
        ++length;
    // Match the displayed SongID and the model's lowercase sort key alike.
    return songId.first(length).toString().toLower().toUpper().normalized(QString::NormalizationForm_C);
}

}

#endif // LIBRARYCOMPANYPRIORITY_H
