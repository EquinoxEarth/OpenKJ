#ifndef SOUNDSGRID_H
#define SOUNDSGRID_H

#include "settings.h"

#include <QScrollArea>
#include <QTimer>

class QDragEnterEvent;
class QDragLeaveEvent;
class QDragMoveEvent;
class QDropEvent;
class QGridLayout;
class QLabel;

class SoundsGrid : public QScrollArea
{
    Q_OBJECT

public:
    explicit SoundsGrid(QWidget *parent = nullptr);

    void setEntries(const SfxEntryList &entries);
    void setColumnCount(int columns);
    void setEditing(bool editing);
    void setPlayingRow(int row);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void playRequested(int row);
    void renameRequested(int row);
    void removeRequested(int row);
    void moveRequested(int from, int to);

protected:
    bool eventFilter(QObject *object, QEvent *event) override;
    void changeEvent(QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    class Tile;
    int tileHeight() const;
    void arrangeTiles();
    void removeTile(int row);
    void moveTile(int from, int to);
    void startDrag(int row, const QPoint &hotspot);
    void setDropTarget(int row);
    int dropTargetAt(const QPoint &viewportPosition) const;

    QWidget *m_content;
    QGridLayout *m_grid;
    QLabel *m_emptyLabel;
    QList<Tile *> m_tiles;
    int m_columns{2};
    int m_playingRow{-1};
    quint64 m_entriesRevision{0};
    bool m_editing{false};
    int m_pressedRow{-1};
    QPoint m_pressPosition;
    int m_dragRow{-1};
    int m_dropTarget{-1};
    QPoint m_dragPosition;
    int m_dragScrollStep{0};
    QTimer m_dragScrollTimer;
};

#endif
