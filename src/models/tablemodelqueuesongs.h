#ifndef TABLEMODELQUEUESONGSNEW_H
#define TABLEMODELQUEUESONGSNEW_H

#include <QAbstractTableModel>
#include <QItemDelegate>
#include <QModelIndex>
#include <QPainter>
#include <QUrl>
#include "tablemodelkaraokesongs.h"
#include "settings.h"
#include <spdlog/spdlog.h>
#include <spdlog/async_logger.h>
#include "logging.h"
#include "okjtypes.h"



class ItemDelegateQueueSongs : public QItemDelegate
{
    Q_OBJECT
private:
    QImage m_iconDelete;
    int m_curFontHeight{0};
    Settings m_settings;

public:
    explicit ItemDelegateQueueSongs(QObject *parent = nullptr);
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;

public slots:
    void resizeIconsForFont(const QFont &font);

};

class TableModelQueueSongs : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum {COL_ID=0,COL_DBSONGID,COL_ARTIST,COL_TITLE,COL_SONGID,COL_KEY,COL_DURATION,COL_PATH};
    explicit TableModelQueueSongs(TableModelKaraokeSongs &karaokeSongsModel, QObject *parent = nullptr);
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    [[nodiscard]] int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    [[nodiscard]] int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex &index, int role) const override;
    [[nodiscard]] QStringList mimeTypes() const override;
    [[nodiscard]] QMimeData *mimeData(const QModelIndexList &indexes) const override;
    [[nodiscard]] bool canDropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column, const QModelIndex &parent) const override;
    [[nodiscard]] bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column, const QModelIndex &parent) override;
    [[nodiscard]] Qt::DropActions supportedDropActions() const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex &index) const override;
    void sort(int column, Qt::SortOrder order) override;

    void loadSinger(int singerId);
    void appendSongForSinger(int songId, int singerId, int keyChange = 0);
    [[nodiscard]] int getSingerId() const { return m_curSingerId; }
    [[nodiscard]] bool isQueueReady() const { return m_queueLoaded && m_curSingerId >= 0; }
    [[nodiscard]] int getPosition(int songId);
    [[nodiscard]] bool getPlayed(int songId);
    [[nodiscard]] int getKey(int songId);
    void move(int oldPosition, int newPosition);
    void moveSongId(int songId, int newPosition);
    int add(int songId);
    void insert(int songId, int position);
    void remove(int songId);
    void setKey(int songId, int semitones);
    void setPlayed(int qSongId, bool played = true);
    void setPlayedForSinger(int singerId, int qSongId, bool played = true);
    void removeAll();
    void commitChanges();

private:
    std::string m_loggingPrefix{"[QueueSongsModel]"};
    std::shared_ptr<spdlog::logger> m_logger;
    int m_curSingerId{-1};
    quint64 m_queueRequestId{0};
    bool m_queueLoaded{false};
    TableModelKaraokeSongs &m_karaokeSongsModel;
    std::vector<okj::QueueSong> m_songs;
    // Expected state after previously issued writes; refreshed by a database load.
    QList<okj::QueueSong> m_expectedState;
    Settings m_settings;
    QFont m_itemFont;
    QFont m_itemFontStrikeout;
    QFont m_headerFont;
    QFontMetrics m_itemFontMetrics{m_settings.applicationFont()};
    int m_itemHeight{20};

    [[nodiscard]] QVariant getItemDisplayRoleData(const QModelIndex &index) const;
    [[nodiscard]] static QVariant getColumnTextAlignmentRoleData(int column);
    [[nodiscard]] static QString getColumnName(int section);
    [[nodiscard]] QSize getColumnSizeHint(int section) const;



signals:
    void databaseWriteError(const QString &message);
    void queueModified(int singerId);
    void songDroppedWithoutSinger();
    void filesDroppedOnSinger(QList<QUrl> urls, int singerId, int position);
    void qSongsMoved(int startRow, int startCol, int endRow, int endCol);

    void requestLoadQueue(int singerId, quint64 requestId);
    void requestCommitQueue(int singerId, const QList<okj::QueueSong> &songs, const QList<okj::QueueSong> &expected);
    void requestSetQueueSongKey(int singerId, int qSongId, int semitones);
    void requestSetQueueSongPlayed(int singerId, int qSongId, bool played);
    void requestRemoveAllQueueSongs(int singerId);
    void requestAddSongToQueue(int singerId, int songId, int keyChange);

public slots:
    void songAddSlot(int songId, int singerId, int keyChg = 0);
    void setFont(const QFont &font);
    void onQueueLoaded(int singerId, quint64 requestId, const QList<okj::QueueSong> &songs);


};

#endif // TABLEMODELQUEUESONGSNEW_H
