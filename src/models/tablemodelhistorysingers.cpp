#include "tablemodelhistorysingers.h"
#include "regularvenuetags.h"

#include <QApplication>
#include <QPainter>
#include <QScopeGuard>
#include <QSet>
#include <QSize>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStyle>
#include <QSvgRenderer>
#include <stdexcept>


TableModelHistorySingers::TableModelHistorySingers(QObject *parent)
    : QAbstractTableModel(parent)
{
    m_logger = spdlog::get("logger");
}

QVariant TableModelHistorySingers::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role == Qt::FontRole) {
        auto font = m_settings.applicationFont();
        font.setBold(true);
        return font;
    }
    if (orientation == Qt::Horizontal && role == Qt::DisplayRole)
    {
        switch (section) {
        case 0:
            return "id";
        case 1:
            return "Name";
        case 2:
            return "Songs";
        default:
            return {};
        }
    }
    return {};
}

int TableModelHistorySingers::rowCount([[maybe_unused]]const QModelIndex &parent) const
{
    return static_cast<int>(m_singers.size());
}

int TableModelHistorySingers::columnCount([[maybe_unused]]const QModelIndex &parent) const
{
    return 5;
}

QVariant TableModelHistorySingers::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= rowCount({}))
        return {};
    if (role == Qt::FontRole) {
        return m_settings.applicationFont();
    }
    if (index.column() == 1 && (role == VenueTagSuffixRole || role == Qt::AccessibleTextRole || role == Qt::ToolTipRole)) {
        const auto &singer = m_singers.at(index.row());
        const auto suffix = m_venueTags.value(singer.historySingerId);
        if (role == VenueTagSuffixRole)
            return suffix;
        if (!suffix.isEmpty())
            return singer.name + ' ' + suffix;
    }
    if (role == Qt::TextAlignmentRole)
    {
        switch (index.column()) {
        case 2:
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        case 3:
        case 4:
            return static_cast<int>(Qt::AlignHCenter | Qt::AlignVCenter);
        }
    }
    if (role == Qt::DisplayRole)
    {
        switch (index.column()) {
        case 0:
            return m_singers.at(index.row()).historySingerId;
        case 1:
            return m_singers.at(index.row()).name;
        case 2:
            return m_singers.at(index.row()).songCount;
        }
    }
    return {};
}

namespace {
void execute(QSqlQuery &query, const QString &statement, const QVariantList &parameters = {})
{
    if (!query.prepare(statement))
        throw std::runtime_error(query.lastError().text().toStdString());
    for (const auto &parameter : parameters)
        query.addBindValue(parameter);
    if (!query.exec())
        throw std::runtime_error(query.lastError().text().toStdString());
}

bool nameInUse(QSqlQuery &query, const char *statement, int excludedId, const QString &name)
{
    execute(query, statement, {excludedId});
    bool used = false;
    // SQLite's NOCASE covers ASCII only. Use Qt's comparison for singer names.
    while (query.next()) {
        if (query.value(0).toString().compare(name, Qt::CaseInsensitive) == 0) {
            used = true;
            break;
        }
    }
    if (query.lastError().isValid())
        throw std::runtime_error(query.lastError().text().toStdString());
    query.finish();
    return used;
}
}

void TableModelHistorySingers::loadSingers()
{
    auto statement = QStringLiteral(
        "SELECT h.id, h.name, (SELECT count(*) FROM historySongs WHERE historySinger = h.id) "
        "FROM historySingers h WHERE h.name LIKE ?");
    QVariantList parameters{m_filterString.isEmpty() ? QStringLiteral("%") : m_filterString};
    if (m_venueFilter > 0) {
        statement += QStringLiteral(" AND EXISTS (SELECT 1 FROM regularVenueSingers "
                                    "WHERE singerId = h.id AND venueId = ?)");
        parameters.append(m_venueFilter);
    } else if (m_venueFilter == -1) {
        statement += QStringLiteral(" AND NOT EXISTS (SELECT 1 FROM regularVenueSingers WHERE singerId = h.id)");
    }
    statement += QStringLiteral(" ORDER BY h.name");

    std::vector<okj::HistorySinger> singers;
    try {
        QSqlQuery query;
        execute(query, statement, parameters);
        while (query.next())
            singers.push_back({query.value(0).toInt(), query.value(1).toString(), query.value(2).toInt()});
        if (query.lastError().isValid())
            throw std::runtime_error(query.lastError().text().toStdString());
    } catch (const std::runtime_error &error) {
        m_logger->error("{} Unable to load regular singers: {}", m_loggingPrefix, error.what());
    }

    auto venueTags = okj::regularVenueTagsBySingerId();
    beginResetModel();
    m_singers = std::move(singers);
    m_venueTags = std::move(venueTags);
    endResetModel();
}

void TableModelHistorySingers::reloadVenueTags()
{
    auto venueTags = okj::regularVenueTagsBySingerId();
    if (m_venueTags == venueTags)
        return;
    m_venueTags = std::move(venueTags);
    if (!m_singers.empty())
        emit dataChanged(index(0, 1), index(rowCount({}) - 1, 1),
                         {VenueTagSuffixRole, Qt::AccessibleTextRole, Qt::ToolTipRole});
}

QString TableModelHistorySingers::writeRegularData(const std::function<QString(QSqlQuery &)> &write)
{
    auto database = QSqlDatabase::database();
    try {
        QSqlQuery begin(database);
        // Another connection records history. Reserve the writer before checking identity or names.
        if (!begin.exec("BEGIN IMMEDIATE"))
            throw std::runtime_error(begin.lastError().text().toStdString());
        auto rollback = qScopeGuard([&] {
            if (!database.rollback())
                qWarning() << "Regular singer edit rollback failed:" << database.lastError().text();
        });

        QSqlQuery query(database);
        const auto error = write(query);
        if (!error.isEmpty())
            return error;
        query.finish();
        if (!database.commit())
            throw std::runtime_error(database.lastError().text().toStdString());
        rollback.dismiss();
    } catch (const std::runtime_error &error) {
        m_logger->error("{} Edit failed: {}", m_loggingPrefix, error.what());
        return tr("The database could not save the change. %1").arg(QString::fromUtf8(error.what()));
    }
    return {};
}

QString TableModelHistorySingers::editHistory(const okj::HistorySinger &singer,
                                             const std::function<QString(QSqlQuery &)> &edit,
                                             bool historyChanged)
{
    if (singer.historySingerId <= 0)
        return tr("This singer is no longer available. Refresh the list and try again.");

    const auto error = writeRegularData([&](QSqlQuery &query) {
        execute(query, "SELECT name FROM historySingers WHERE id = ?", {singer.historySingerId});
        const bool found = query.next();
        if (query.lastError().isValid())
            throw std::runtime_error(query.lastError().text().toStdString());
        if (!found || query.value(0).toString() != singer.name)
            return tr("This singer changed while the edit was open. Refresh the list and try again.");
        query.finish();
        return edit(query);
    });
    if (!error.isEmpty())
        return error;

    loadSingers();
    if (historyChanged)
        emit historySingersModified();
    return {};
}

QString TableModelHistorySingers::deleteHistory(const okj::HistorySinger &singer)
{
    return editHistory(singer, [&](QSqlQuery &query) {
        execute(query, "DELETE FROM regularVenueSingers WHERE singerId = ?", {singer.historySingerId});
        execute(query, "DELETE FROM historySongs WHERE historySinger = ?", {singer.historySingerId});
        execute(query, "DELETE FROM historySingers WHERE id = ?", {singer.historySingerId});
        if (query.numRowsAffected() != 1)
            return tr("The singer could not be deleted.");
        return QString{};
    });
}

QList<TableModelHistorySingers::Venue> TableModelHistorySingers::venues(QString *error) const
{
    if (error)
        error->clear();
    QList<Venue> result;
    try {
        QSqlQuery query;
        execute(query, "SELECT id, name, tag FROM regularVenues ORDER BY name COLLATE NOCASE, id");
        while (query.next())
            result.append(Venue{query.value(0).toInt(), query.value(1).toString(), query.value(2).toString()});
        if (query.lastError().isValid())
            throw std::runtime_error(query.lastError().text().toStdString());
    } catch (const std::runtime_error &failure) {
        if (error)
            *error = tr("The venues could not be loaded. %1").arg(QString::fromUtf8(failure.what()));
        return {};
    }
    return result;
}

QList<int> TableModelHistorySingers::singerVenueIds(int singerId, QString *error) const
{
    if (error)
        error->clear();
    QList<int> result;
    try {
        QSqlQuery query;
        execute(query, "SELECT venueId FROM regularVenueSingers WHERE singerId = ? ORDER BY venueId", {singerId});
        while (query.next())
            result.append(query.value(0).toInt());
        if (query.lastError().isValid())
            throw std::runtime_error(query.lastError().text().toStdString());
    } catch (const std::runtime_error &failure) {
        if (error)
            *error = tr("The singer's venues could not be loaded. %1").arg(QString::fromUtf8(failure.what()));
        return {};
    }
    return result;
}

QString TableModelHistorySingers::saveVenue(const QString &name, int venueId, const QString &tag)
{
    const auto trimmedName = name.trimmed();
    auto trimmedTag = tag.trimmed();
    if (trimmedTag.isNull())
        trimmedTag = QStringLiteral("");
    if (trimmedName.isEmpty())
        return tr("Enter a name for the venue.");
    if (venueId < 0)
        return tr("This venue is no longer available.");
    if (trimmedTag.contains('[') || trimmedTag.contains(']') || trimmedTag.contains(','))
        return tr("Venue tags cannot contain square brackets or commas.");

    const auto error = writeRegularData([&](QSqlQuery &query) {
        if (nameInUse(query, "SELECT name FROM regularVenues WHERE id <> ?", venueId, trimmedName))
            return tr("A venue named %1 already exists. Choose a unique name.").arg(trimmedName);
        if (!trimmedTag.isEmpty() &&
            nameInUse(query, "SELECT tag FROM regularVenues WHERE id <> ?", venueId, trimmedTag))
            return tr("The tag %1 is already used by another venue. Choose a unique tag.").arg(trimmedTag);
        if (venueId == 0) {
            execute(query, "INSERT INTO regularVenues (name, tag) VALUES (?, ?)", {trimmedName, trimmedTag});
        } else {
            execute(query, "UPDATE regularVenues SET name = ?, tag = ? WHERE id = ?", {trimmedName, trimmedTag, venueId});
            if (query.numRowsAffected() != 1)
                return tr("This venue is no longer available.");
        }
        return QString{};
    });
    if (error.isEmpty()) {
        reloadVenueTags();
        emit venuesChanged();
        emit venueTagsChanged();
    }
    return error;
}

QString TableModelHistorySingers::deleteVenue(int venueId)
{
    if (venueId <= 0)
        return tr("This venue is no longer available.");
    const auto error = writeRegularData([&](QSqlQuery &query) {
        execute(query, "DELETE FROM regularVenueSingers WHERE venueId = ?", {venueId});
        execute(query, "DELETE FROM regularVenues WHERE id = ?", {venueId});
        if (query.numRowsAffected() != 1)
            return tr("This venue is no longer available.");
        return QString{};
    });
    if (error.isEmpty()) {
        if (m_venueFilter == venueId)
            m_venueFilter = 0;
        loadSingers();
        emit venuesChanged();
        emit venueTagsChanged();
    }
    return error;
}

QString TableModelHistorySingers::setSingerVenues(const okj::HistorySinger &singer, const QList<int> &venueIds)
{
    const auto error = editHistory(singer, [&](QSqlQuery &query) {
        QSet<int> toAdd(venueIds.begin(), venueIds.end());
        QList<int> toRemove;
        execute(query, "SELECT venueId FROM regularVenueSingers WHERE singerId = ?", {singer.historySingerId});
        while (query.next()) {
            const auto currentId = query.value(0).toInt();
            if (!toAdd.remove(currentId))
                toRemove.append(currentId);
        }
        if (query.lastError().isValid())
            throw std::runtime_error(query.lastError().text().toStdString());
        query.finish();
        for (const auto venueId : toRemove)
            execute(query, "DELETE FROM regularVenueSingers WHERE singerId = ? AND venueId = ?",
                    {singer.historySingerId, venueId});
        for (const auto venueId : toAdd) {
            execute(query, "INSERT INTO regularVenueSingers (venueId, singerId) "
                           "SELECT id, ? FROM regularVenues WHERE id = ?", {singer.historySingerId, venueId});
            if (query.numRowsAffected() != 1)
                return tr("A selected venue is no longer available. Refresh the venues and try again.");
        }
        return QString{};
    }, false);
    if (error.isEmpty())
        emit venueTagsChanged();
    return error;
}

void TableModelHistorySingers::setVenueFilter(int venueId)
{
    if (m_venueFilter == venueId)
        return;
    m_venueFilter = venueId;
    loadSingers();
}

QString TableModelHistorySingers::rename(const okj::HistorySinger &singer, const QString &newName,
                                         int rotationSingerId)
{
    if (newName.trimmed().isEmpty())
        return tr("Enter a name for this singer.");
    if (singer.name == newName)
        return {};

    return editHistory(singer, [&](QSqlQuery &query) {
        if (nameInUse(query, "SELECT name FROM historySingers WHERE id <> ?", singer.historySingerId, newName))
            return tr("A history singer named %1 already exists. Choose a unique name.").arg(newName);
        if (rotationSingerId > 0) {
            if (nameInUse(query, "SELECT name FROM rotationSingers WHERE singerid <> ?", rotationSingerId, newName))
                return tr("A rotation singer named %1 already exists. You can rename the history only.").arg(newName);
            execute(query, "UPDATE rotationSingers SET name = ? WHERE singerid = ? AND name = ? COLLATE BINARY",
                    {newName, rotationSingerId, singer.name});
            if (query.numRowsAffected() != 1)
                return tr("The matching rotation singer changed. Try again or rename the history only.");
        }
        execute(query, "UPDATE historySingers SET name = ? WHERE id = ?", {newName, singer.historySingerId});
        if (query.numRowsAffected() != 1)
            return tr("The history singer could not be renamed.");
        return QString{};
    });
}

void TableModelHistorySingers::filter(const QString &filterString)
{
    m_filterString = filterString;
    m_filterString.replace(" ", "%");
    m_filterString = "%" + m_filterString + "%";
    loadSingers();
}

std::vector<okj::HistorySinger> &TableModelHistorySingers::singers()
{
    return m_singers;
}

okj::HistorySinger TableModelHistorySingers::getSinger(const int historySingerId) const
{
    auto result = std::find_if(m_singers.begin(), m_singers.end(), [&historySingerId] (const okj::HistorySinger& singer) {
       return (singer.historySingerId == historySingerId);
    });
    if (result != m_singers.end())
        return *result;
    return {};
}

void ItemDelegateHistorySingers::resizeIconsForFont(const QFont& font)
{
    QString thm = (m_settings.theme() == 1) ? ":/theme/Icons/okjbreeze-dark/" : ":/theme/Icons/okjbreeze/";
    m_curFontHeight = QFontMetrics(font).height();
    m_iconDelete = QImage(m_curFontHeight, m_curFontHeight, QImage::Format_ARGB32);
    m_iconLoadReg = QImage(m_curFontHeight, m_curFontHeight, QImage::Format_ARGB32);
    m_iconDelete.fill(Qt::transparent);
    m_iconLoadReg.fill(Qt::transparent);
    QPainter painterDelete(&m_iconDelete);
    QPainter painterLoad(&m_iconLoadReg);
    QSvgRenderer svgrndrDelete(thm + "actions/16/edit-delete.svg");
    QSvgRenderer svgrndrLoad(thm + "actions/16/list-add-user.svg");
    svgrndrDelete.render(&painterDelete);
    svgrndrLoad.render(&painterLoad);
}

ItemDelegateHistorySingers::ItemDelegateHistorySingers(QObject *parent) :
    QItemDelegate(parent)
{
    resizeIconsForFont(m_settings.applicationFont());
}

void ItemDelegateHistorySingers::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    if (!index.isValid())
        return;
    switch (index.column()) {
    case 1:
    {
        const auto suffix = index.data(TableModelHistorySingers::VenueTagSuffixRole).toString();
        if (suffix.isEmpty())
            return QItemDelegate::paint(painter, option, index);
        auto nameOption = setOptions(index, option);
        const auto name = index.data(Qt::DisplayRole).toString();
        nameOption.text = name + ' ' + suffix;
        nameOption.features |= QStyleOptionViewItem::HasDisplay;
        const auto *style = nameOption.widget ? nameOption.widget->style() : QApplication::style();
        const auto textRect = style->subElementRect(QStyle::SE_ItemViewItemText, &nameOption, nameOption.widget);
        nameOption.text.clear();
        style->drawControl(QStyle::CE_ItemViewItem, &nameOption, painter, nameOption.widget);
        okj::drawVenueTaggedName(painter, nameOption, textRect, name, suffix);
        return;
    }
    case 3:
    {
        int topPad = (option.rect.height() - m_curFontHeight) / 2;
        int leftPad = (option.rect.width() - m_curFontHeight) / 2;
        painter->drawImage(QRect(option.rect.x() + leftPad,option.rect.y() + topPad, m_curFontHeight, m_curFontHeight),m_iconLoadReg);
        return;
    }
    case 4:
    {
        int topPad = (option.rect.height() - m_curFontHeight) / 2;
        int leftPad = (option.rect.width() - m_curFontHeight) / 2;
        painter->drawImage(QRect(option.rect.x() + leftPad,option.rect.y() + topPad, m_curFontHeight, m_curFontHeight),m_iconDelete);
        return;
    }
    default:
        return QItemDelegate::paint(painter, option, index);
    }
}
