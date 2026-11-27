#ifndef OPENKJ_HISTORYSINGERLOOKUP_H
#define OPENKJ_HISTORYSINGERLOOKUP_H

#include <QSqlError>
#include <QSqlQuery>
#include <stdexcept>

namespace okj {

// Keep legacy histories with distinct exact names separate. Only use a
// case-insensitive match when there is a single possible saved singer.
inline int findHistorySingerId(QSqlQuery &query, const QString &name, bool requireUniqueMatch = true)
{
    if (!query.prepare("SELECT id FROM historySingers WHERE name = ? COLLATE BINARY"))
        throw std::runtime_error(query.lastError().text().toStdString());
    query.addBindValue(name);
    if (!query.exec())
        throw std::runtime_error(query.lastError().text().toStdString());
    if (query.next()) {
        const int id = query.value(0).toInt();
        query.finish();
        return id;
    }
    if (query.lastError().isValid())
        throw std::runtime_error(query.lastError().text().toStdString());
    query.finish();

    if (!query.exec("SELECT id, name FROM historySingers"))
        throw std::runtime_error(query.lastError().text().toStdString());
    int matchingId = -1;
    while (query.next()) {
        if (query.value(1).toString().compare(name, Qt::CaseInsensitive) != 0)
            continue;
        if (matchingId >= 0) {
            if (requireUniqueMatch)
                throw std::runtime_error("More than one saved regular singer matches this name. Choose the exact saved name.");
            query.finish();
            return -1;
        }
        matchingId = query.value(0).toInt();
    }
    if (query.lastError().isValid())
        throw std::runtime_error(query.lastError().text().toStdString());
    query.finish();
    return matchingId;
}

} // namespace okj

#endif
