#include "tablemodelplaylistsongs.h"

#include <QDataStream>
#include <QPainter>
#include <QSqlQuery>
#include <QSqlDatabase>
#include <QSet>
#include <QScopeGuard>
#include <functional>
#include <iterator>
#include <numeric>
#include <stdexcept>
#include <QSqlError>
#include <random>
#include <algorithm>
#include <QMimeData>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSvgRenderer>


namespace {
void executeChange(QSqlQuery &query)
{
    if (!query.exec())
        throw std::runtime_error(query.lastError().text().toStdString());
    if (query.numRowsAffected() != 1)
        throw std::runtime_error("A playlist entry or library song is no longer available.");
}

void writePlaylist(const std::function<void(QSqlDatabase &)> &write)
{
    auto database = QSqlDatabase::database();
    QSqlQuery begin(database);
    // Reserve the writer before calculating positions. Background imports also write this table.
    if (!begin.exec("BEGIN IMMEDIATE"))
        throw std::runtime_error(begin.lastError().text().toStdString());
    auto rollback = qScopeGuard([&] {
        if (!database.rollback())
            qWarning() << "Playlist rollback failed:" << database.lastError().text();
    });
    write(database);
    if (!database.commit())
        throw std::runtime_error(database.lastError().text().toStdString());
    rollback.dismiss();
}
}

TableModelPlaylistSongs::TableModelPlaylistSongs(TableModelBreakSongs &breakSongsModel, QObject *parent)
        : QAbstractTableModel(parent), m_breakSongsModel(breakSongsModel) {
    m_logger = spdlog::get("logger");
}

QVariant TableModelPlaylistSongs::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role == Qt::FontRole) {
        auto font = m_settings.applicationFont();
        font.setBold(true);
        return font;
    }
    if (role == Qt::DisplayRole && orientation == Qt::Horizontal) {
        switch (section) {
            case COL_POSITION:
                return "Position";
            case COL_ARTIST:
                return "Artist";
            case COL_TITLE:
                return "Title";
            case COL_FILENAME:
                return "Filename";
            case COL_DURATION:
                return "Duration";
            default:
                return {};
        }
    }
    return {};
}

int TableModelPlaylistSongs::rowCount([[maybe_unused]]const QModelIndex &parent) const {
    return static_cast<int>(m_songs.size());
}

int TableModelPlaylistSongs::columnCount([[maybe_unused]]const QModelIndex &parent) const {
    return 7;
}

QVariant TableModelPlaylistSongs::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= rowCount())
        return {};
    if (role == Qt::FontRole)
        return m_settings.applicationFont();
    if (role == Qt::UserRole)
        return m_songs.at(index.row()).id;
    if (role == Qt::ForegroundRole) {
        if (m_songs.at(index.row()).id == m_playingPlSongId && m_playingPlaylist == m_curPlaylistId)
            return QColor("black");
        return {};
    }
    if (role == Qt::BackgroundRole) {
        if (m_songs.at(index.row()).id == m_playingPlSongId && m_playingPlaylist == m_curPlaylistId)
            return (m_settings.theme() == 1) ? QColor(180, 180, 0) : QColor("yellow");
        return {};
    }
    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case COL_ID:
                return m_songs.at(index.row()).id;
            case COL_POSITION:
                return index.row();
            case COL_ARTIST:
                return m_songs.at(index.row()).artist;
            case COL_TITLE:
                return m_songs.at(index.row()).title;
            case COL_FILENAME:
                return m_songs.at(index.row()).filename;
            case COL_DURATION:
                return QTime(0, 0, 0, 0).addSecs(m_songs.at(index.row()).duration).toString("m:ss");
            case COL_PATH:
                return m_songs.at(index.row()).path;
        }
    }
    if (role == Qt::TextAlignmentRole) {
        switch (index.column()) {
            case COL_DURATION:
                return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
            default:
                return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);
        }
    }
    return {};
}

void TableModelPlaylistSongs::setCurrentPlaylist(const int playlistId) {
    beginResetModel();
    m_curPlaylistId = playlistId;
    m_songs.clear();
    QSqlQuery query;
    query.prepare(
            "SELECT bmplsongs.plsongid, bmplsongs.artist, COALESCE(bmplsongs.position, 0), bmsongs.artist, bmsongs.title, bmsongs.Filename, bmsongs.path, bmsongs.Duration FROM bmplsongs INNER JOIN bmsongs ON bmsongs.songid=bmplsongs.Artist WHERE bmplsongs.playlist = :playlistId ORDER BY COALESCE(bmplsongs.position, 0), bmplsongs.plsongid");
    query.bindValue(":playlistId", playlistId);
    query.exec();
    while (query.next()) {
        m_songs.push_back(PlaylistSong{
                query.value(0).toInt(),
                query.value(1).toInt(),
                query.value(2).toLongLong(),
                query.value(3).toString(),
                query.value(4).toString(),
                query.value(5).toString(),
                query.value(6).toString(),
                query.value(7).toInt()
        });
    }
    endResetModel();
    m_logger->info("{} Loaded {} songs from db on disk", m_loggingPrefix, m_songs.size());
}

void TableModelPlaylistSongs::setCurrentPosition(int row)
{
    const int oldRow = m_playingPlaylist == m_curPlaylistId ? getSongPositionById(m_playingPlSongId) : -1;
    m_playingPlSongId = getPlSongIdAtPos(row);
    m_playingPlaylist = m_curPlaylistId;
    emit playingPlSongIdChanged(m_playingPlSongId);
    if (oldRow >= 0 && oldRow != row)
        emit dataChanged(index(oldRow, 0), index(oldRow, columnCount() - 1));
    if (m_playingPlSongId >= 0)
        emit dataChanged(index(row, 0), index(row, columnCount() - 1));
}

void TableModelPlaylistSongs::reportSaveError(const QString &error)
{
    m_logger->error("{} Could not save playlist edit: {}", m_loggingPrefix, error.toStdString());
    emit playlistSaveFailed(error);
}

bool TableModelPlaylistSongs::addSong(int songId)
{
    return insertSongs({songId}, rowCount());
}

bool TableModelPlaylistSongs::insertSongs(const QList<int> &songIds, int row)
{
    if (songIds.isEmpty() || row < 0 || row > rowCount())
        return false;

    std::vector<PlaylistSong> inserted;
    inserted.reserve(songIds.size());
    try {
        for (int songId : songIds) {
            const auto &song = m_breakSongsModel.getSong(songId);
            inserted.push_back({0, song.id, 0, song.artist, song.title, song.filename, song.path, song.duration});
        }

        writePlaylist([&](QSqlDatabase &database) {
            QSqlQuery query(database);
            if (!query.prepare("SELECT 1 FROM bmplaylists WHERE playlistid = ?"))
                throw std::runtime_error(query.lastError().text().toStdString());
            query.addBindValue(m_curPlaylistId);
            if (!query.exec())
                throw std::runtime_error(query.lastError().text().toStdString());
            if (!query.next()) {
                if (query.lastError().isValid())
                    throw std::runtime_error(query.lastError().text().toStdString());
                throw std::runtime_error("The destination playlist is no longer available.");
            }
            query.finish();

            qint64 position;
            if (row == rowCount()) {
                if (!query.prepare("SELECT COALESCE(MAX(position), -1) FROM bmplsongs WHERE playlist = ?"))
                    throw std::runtime_error(query.lastError().text().toStdString());
                query.addBindValue(m_curPlaylistId);
                if (!query.exec() || !query.next())
                    throw std::runtime_error(query.lastError().text().toStdString());
                position = std::max(qint64(-1), query.value(0).toLongLong()) + 1;
                query.finish();
            } else {
                const auto &anchor = m_songs[row];
                position = anchor.position;
                // The entry ID breaks ties left by older versions with duplicate positions.
                if (!query.prepare("UPDATE bmplsongs SET position = COALESCE(position, 0) + :count "
                                   "WHERE playlist = :playlist AND (COALESCE(position, 0), plsongid) >= (:pos, :id)"))
                    throw std::runtime_error(query.lastError().text().toStdString());
                query.bindValue(":count", songIds.size());
                query.bindValue(":playlist", m_curPlaylistId);
                query.bindValue(":pos", position);
                query.bindValue(":id", anchor.id);
                if (!query.exec())
                    throw std::runtime_error(query.lastError().text().toStdString());
            }

            if (!query.prepare("INSERT INTO bmplsongs (playlist, position, artist, title, filename, duration, path) "
                               "SELECT :playlist, :pos, songid, songid, songid, songid, songid "
                               "FROM bmsongs WHERE songid = :song"))
                throw std::runtime_error(query.lastError().text().toStdString());
            query.bindValue(":playlist", m_curPlaylistId);
            for (auto &song : inserted) {
                song.position = position++;
                query.bindValue(":pos", song.position);
                query.bindValue(":song", song.breakSongId);
                executeChange(query);
                song.id = query.lastInsertId().toInt();
            }
        });
    } catch (const std::out_of_range &) {
        reportSaveError(tr("A selected track is no longer in the Break Music library."));
        return false;
    } catch (const std::runtime_error &error) {
        reportSaveError(QString::fromUtf8(error.what()));
        return false;
    }

    beginInsertRows({}, row, row + static_cast<int>(inserted.size()) - 1);
    for (auto it = m_songs.begin() + row; it != m_songs.end(); ++it)
        it->position += static_cast<qint64>(inserted.size());
    m_songs.insert(m_songs.begin() + row, std::make_move_iterator(inserted.begin()),
                   std::make_move_iterator(inserted.end()));
    endInsertRows();
    emit playlistEdited();
    return true;
}

bool TableModelPlaylistSongs::removeSongs(const QList<int> &rows)
{
    if (rows.isEmpty())
        return false;
    QSet<int> ids;
    for (int row : rows) {
        if (row < 0 || row >= rowCount())
            return false;
        ids.insert(m_songs[row].id);
    }

    try {
        writePlaylist([&](QSqlDatabase &database) {
            QSqlQuery query(database);
            if (!query.prepare("DELETE FROM bmplsongs WHERE playlist = :playlist AND plsongid = :id"))
                throw std::runtime_error(query.lastError().text().toStdString());
            query.bindValue(":playlist", m_curPlaylistId);
            for (int id : ids) {
                query.bindValue(":id", id);
                executeChange(query);
            }
        });
    } catch (const std::runtime_error &error) {
        reportSaveError(QString::fromUtf8(error.what()));
        return false;
    }

    // Keep gaps in the stored positions. Playback and the table use visible row order.
    beginResetModel();
    std::erase_if(m_songs, [&](const auto &song) { return ids.contains(song.id); });
    if (m_playingPlaylist == m_curPlaylistId && ids.contains(m_playingPlSongId)) {
        m_playingPlSongId = -1;
        emit playingPlSongIdChanged(-1);
    }
    endResetModel();
    emit playlistEdited();
    return true;
}

bool TableModelPlaylistSongs::moveSongs(const QList<int> &rows, int beforeRow)
{
    if (rows.isEmpty() || beforeRow < 0 || beforeRow > rowCount())
        return false;
    QList<int> moving = rows;
    std::sort(moving.begin(), moving.end());
    moving.erase(std::unique(moving.begin(), moving.end()), moving.end());
    if (moving.front() < 0 || moving.back() >= rowCount())
        return false;

    std::vector<int> order;
    order.reserve(m_songs.size());
    auto nextMoving = moving.cbegin();
    for (int row = 0; row < rowCount(); ++row) {
        if (nextMoving != moving.cend() && *nextMoving == row)
            ++nextMoving;
        else
            order.push_back(row);
    }
    const auto movedBefore = std::lower_bound(moving.cbegin(), moving.cend(), beforeRow) - moving.cbegin();
    order.insert(order.begin() + beforeRow - movedBefore, moving.cbegin(), moving.cend());
    return saveOrder(order);
}

bool TableModelPlaylistSongs::saveOrder(const std::vector<int> &order)
{
    int first = 0;
    while (first < rowCount() && order[first] == first)
        ++first;
    if (first == rowCount())
        return true;
    int last = rowCount() - 1;
    while (order[last] == last)
        --last;

    // Reuse the existing position slots where possible, including gaps from deletions.
    // A legacy tie may require advancing the next slot even beyond the moved range.
    std::vector<qint64> positions;
    auto position = first == 0 ? m_songs.front().position : m_songs[first - 1].position + 1;
    for (int row = first; row < rowCount(); ++row) {
        if (row > last && position <= m_songs[row].position)
            break;
        position = std::max(position, m_songs[row].position);
        positions.push_back(position++);
    }

    try {
        writePlaylist([&](QSqlDatabase &database) {
            QSqlQuery query(database);
            if (!query.prepare("UPDATE bmplsongs SET position = :pos WHERE playlist = :playlist AND plsongid = :id"))
                throw std::runtime_error(query.lastError().text().toStdString());
            query.bindValue(":playlist", m_curPlaylistId);
            for (std::size_t offset = 0; offset < positions.size(); ++offset) {
                const auto &song = m_songs[order[first + offset]];
                if (song.position == positions[offset])
                    continue;
                query.bindValue(":pos", positions[offset]);
                query.bindValue(":id", song.id);
                executeChange(query);
            }
        });
    } catch (const std::runtime_error &error) {
        reportSaveError(QString::fromUtf8(error.what()));
        return false;
    }

    emit layoutAboutToBeChanged();
    const auto oldIndexes = persistentIndexList();
    std::vector<int> newRows(order.size());
    std::vector<PlaylistSong> reordered;
    reordered.reserve(order.size());
    for (int row = 0; row < rowCount(); ++row) {
        const int oldRow = order[row];
        newRows[oldRow] = row;
        reordered.push_back(std::move(m_songs[oldRow]));
        if (row >= first && static_cast<std::size_t>(row - first) < positions.size())
            reordered.back().position = positions[row - first];
    }
    m_songs.swap(reordered);
    QModelIndexList newIndexes;
    newIndexes.reserve(oldIndexes.size());
    for (const auto &old : oldIndexes)
        newIndexes.append(index(newRows[old.row()], old.column()));
    changePersistentIndexList(oldIndexes, newIndexes);
    emit layoutChanged();
    emit playlistEdited();
    return true;
}

int TableModelPlaylistSongs::currentPlaylist() const
{
    return m_curPlaylistId;
}

void TableModelPlaylistSongs::randomizePlaylist()
{
    std::vector<int> order(m_songs.size());
    std::iota(order.begin(), order.end(), 0);
    std::mt19937 generator(std::random_device{}());
    std::shuffle(order.begin(), order.end(), generator);
    saveOrder(order);
}

int TableModelPlaylistSongs::getPlSongIdAtPos(int row) const
{
    return row >= 0 && row < rowCount() ? m_songs[row].id : -1;
}

int TableModelPlaylistSongs::getSongPositionById(int plSongId) const
{
    const auto it = std::find_if(m_songs.cbegin(), m_songs.cend(),
                                 [plSongId](const auto &song) { return song.id == plSongId; });
    return it == m_songs.cend() ? -1 : static_cast<int>(it - m_songs.cbegin());
}

void ItemDelegatePlaylistSongs::resizeIconsForFont(const QFont &font) {
    QString thm = (m_settings.theme() == 1) ? ":/theme/Icons/okjbreeze-dark/" : ":/theme/Icons/okjbreeze/";
    m_curFontHeight = QFontMetrics(font).height();
    m_iconDelete = QImage(m_curFontHeight, m_curFontHeight, QImage::Format_ARGB32);
    m_iconPlaying = QImage(m_curFontHeight, m_curFontHeight, QImage::Format_ARGB32);
    m_iconDelete.fill(Qt::transparent);
    m_iconPlaying.fill(Qt::transparent);
    QPainter painterDelete(&m_iconDelete);
    QPainter painterPlaying(&m_iconPlaying);
    QSvgRenderer svgrndrDelete(thm + "actions/16/edit-delete.svg");
    QSvgRenderer svgrndrPlaying(thm + "actions/22/media-playback-start.svg");
    svgrndrDelete.render(&painterDelete);
    svgrndrPlaying.render(&painterPlaying);
}

ItemDelegatePlaylistSongs::ItemDelegatePlaylistSongs(QObject *parent) :
        QItemDelegate(parent) {
    resizeIconsForFont(m_settings.applicationFont());
}

void ItemDelegatePlaylistSongs::paint(QPainter *painter, const QStyleOptionViewItem &option,
                                      const QModelIndex &index) const {
    if (index.column() == TableModelPlaylistSongs::COL_ID) {
        if (index.data(Qt::UserRole).toInt() == m_playingPlSongId) {
            int topPad = (option.rect.height() - m_curFontHeight) / 2;
            int leftPad = (option.rect.width() - m_curFontHeight) / 2;
            painter->drawImage(
                    QRect(option.rect.x() + leftPad, option.rect.y() + topPad, m_curFontHeight, m_curFontHeight),
                    m_iconPlaying);
        }
        return;
    }
    if (index.column() == TableModelPlaylistSongs::COL_PATH) {
        int topPad = (option.rect.height() - m_curFontHeight) / 2;
        int leftPad = (option.rect.width() - m_curFontHeight) / 2;
        painter->drawImage(QRect(option.rect.x() + leftPad, option.rect.y() + topPad, m_curFontHeight, m_curFontHeight),
                           m_iconDelete);
        return;
    }
    QItemDelegate::paint(painter, option, index);
}

void ItemDelegatePlaylistSongs::setPlayingPlSongId(int plSongId) {
    m_playingPlSongId = plSongId;
}

QStringList TableModelPlaylistSongs::mimeTypes() const
{
    return {"application/vnd.bmsongid.list", "application/plsongids"};
}

QMimeData *TableModelPlaylistSongs::mimeData(const QModelIndexList &indexes) const
{
    auto *mimeData = new QMimeData();
    QSet<int> rows;
    for (const auto &index : indexes)
        rows.insert(index.row());
    auto ordered = rows.values();
    std::sort(ordered.begin(), ordered.end());

    QJsonArray ids;
    for (int row : ordered) {
        const int id = getPlSongIdAtPos(row);
        if (id > 0)
            ids.append(id);
    }
    if (!ids.isEmpty())
        mimeData->setData("application/plsongids", QJsonDocument(ids).toJson(QJsonDocument::Compact));
    return mimeData;
}

bool TableModelPlaylistSongs::canDropMimeData(const QMimeData *data, Qt::DropAction action,
                                              int, int, const QModelIndex &) const
{
    return (action == Qt::MoveAction && data->hasFormat("application/plsongids")) ||
           (action == Qt::CopyAction && data->hasFormat("application/vnd.bmsongid.list"));
}

bool TableModelPlaylistSongs::dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                                           const QModelIndex &parent)
{
    if (!canDropMimeData(data, action, row, column, parent))
        return false;
    int beforeRow = parent.isValid() ? parent.row() : row;
    if (beforeRow < 0)
        beforeRow = rowCount();
    if (action == Qt::CopyAction) {
        auto encoded = data->data("application/vnd.bmsongid.list");
        QDataStream stream(&encoded, QIODevice::ReadOnly);
        QList<int> songIds;
        stream >> songIds;
        return stream.status() == QDataStream::Ok && stream.atEnd() && insertSongs(songIds, beforeRow);
    }

    const auto ids = QJsonDocument::fromJson(data->data("application/plsongids")).array();
    QSet<int> movingIds;
    for (const auto &id : ids)
        movingIds.insert(id.toInt());
    if (movingIds.isEmpty() || movingIds.contains(0) || movingIds.size() != ids.size())
        return false;

    QList<int> rows;
    for (int current = 0; current < rowCount(); ++current) {
        if (movingIds.contains(m_songs[current].id))
            rows.append(current);
    }
    if (rows.size() != movingIds.size())
        return false;
    // Dropping on the last row sends the selection to the end.
    if (parent.isValid() && beforeRow == rowCount() - 1)
        beforeRow = rowCount();
    return moveSongs(rows, beforeRow);
}

Qt::DropActions TableModelPlaylistSongs::supportedDropActions() const {
    return Qt::CopyAction | Qt::MoveAction;
}

Qt::ItemFlags TableModelPlaylistSongs::flags([[maybe_unused]]const QModelIndex &index) const {
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled;
}

std::optional<std::reference_wrapper<PlaylistSong>> TableModelPlaylistSongs::getPlSong(int plSongId)
{
    return getPlSongByPosition(getSongPositionById(plSongId));
}

std::optional<std::reference_wrapper<PlaylistSong>> TableModelPlaylistSongs::getPlSongByPosition(int row)
{
    if (row < 0 || row >= rowCount())
        return std::nullopt;
    return m_songs[row];
}

std::optional<std::reference_wrapper<PlaylistSong>> TableModelPlaylistSongs::getNextPlSong()
{
    if (m_songs.empty())
        return std::nullopt;
    const int current = m_playingPlaylist == m_curPlaylistId ? getSongPositionById(m_playingPlSongId) : -1;
    return getPlSongByPosition((current + 1) % rowCount());
}

std::optional<std::reference_wrapper<PlaylistSong>> TableModelPlaylistSongs::getCurrentSong()
{
    return m_playingPlaylist == m_curPlaylistId ? getPlSong(m_playingPlSongId) : std::nullopt;
}

bool TableModelPlaylistSongs::isCurrentlyPlayingSong(int plSongId) const {
    return (plSongId == m_playingPlSongId && m_curPlaylistId == m_playingPlaylist);
}
