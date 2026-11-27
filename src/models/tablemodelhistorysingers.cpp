#include "tablemodelhistorysingers.h"

#include <QSize>
#include <QSqlQuery>
#include <QSqlDatabase>
#include <QScopeGuard>
#include <stdexcept>
#include <QSqlError>
#include <QPainter>
#include <QSvgRenderer>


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

int TableModelHistorySingers::getSongCount(const int historySingerId)
{
    QSqlQuery query;
    query.prepare("SELECT COUNT(id) FROM historySongs WHERE historySinger = :historySinger");
    query.bindValue(":historySinger", historySingerId);
    query.exec();
    if (query.next())
        return query.value(0).toInt();
    return 0;
}

void TableModelHistorySingers::loadSingers()
{
    beginResetModel();
    m_singers.clear();
    QSqlQuery query;
    if (m_filterString == QString())
        query.exec("SELECT id,name FROM historySingers ORDER BY name");
    else
    {
        query.prepare("SELECT id,name FROM historySingers WHERE name LIKE :likestr ORDER BY name");
        query.bindValue(":likestr", m_filterString);
        query.exec();
    }
    while (query.next())
    {
        m_singers.emplace_back(okj::HistorySinger{query.value("id").toInt(),query.value("name").toString(),getSongCount(query.value("id").toInt())});
    }
    endResetModel();
}

namespace {
void execute(QSqlQuery &query, const char *statement, const QVariantList &parameters = {})
{
    if (!query.prepare(QLatin1String(statement)))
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

QString TableModelHistorySingers::editHistory(const okj::HistorySinger &singer,
                                              const std::function<QString(QSqlQuery &)> &edit)
{
    if (singer.historySingerId <= 0)
        return tr("This singer is no longer available. Refresh the list and try again.");

    auto database = QSqlDatabase::database();
    try {
        QSqlQuery begin(database);
        // Another connection records history. Reserve the writer before checking identity or names.
        if (!begin.exec("BEGIN IMMEDIATE"))
            throw std::runtime_error(begin.lastError().text().toStdString());
        auto rollback = qScopeGuard([&] {
            if (!database.rollback())
                qWarning() << "History edit rollback failed:" << database.lastError().text();
        });

        QSqlQuery query(database);
        execute(query, "SELECT name FROM historySingers WHERE id = ?", {singer.historySingerId});
        const bool found = query.next();
        if (query.lastError().isValid())
            throw std::runtime_error(query.lastError().text().toStdString());
        if (!found || query.value(0).toString() != singer.name)
            return tr("This singer changed while the edit was open. Refresh the list and try again.");
        query.finish();

        const auto error = edit(query);
        if (!error.isEmpty())
            return error;
        if (!database.commit())
            throw std::runtime_error(database.lastError().text().toStdString());
        rollback.dismiss();
    } catch (const std::runtime_error &error) {
        m_logger->error("{} History edit failed: {}", m_loggingPrefix, error.what());
        return tr("The database could not save the history edit. %1").arg(QString::fromUtf8(error.what()));
    }

    loadSingers();
    emit historySingersModified();
    return {};
}

QString TableModelHistorySingers::deleteHistory(const okj::HistorySinger &singer)
{
    return editHistory(singer, [&](QSqlQuery &query) {
        execute(query, "DELETE FROM historySongs WHERE historySinger = ?", {singer.historySingerId});
        execute(query, "DELETE FROM historySingers WHERE id = ?", {singer.historySingerId});
        if (query.numRowsAffected() != 1)
            return tr("The singer could not be deleted.");
        return QString{};
    });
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

okj::HistorySinger TableModelHistorySingers::getSinger(const int historySingerId)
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
