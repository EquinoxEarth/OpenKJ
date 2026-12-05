#include "soundsgrid.h"

#include <QApplication>
#include <QDrag>
#include <QDragMoveEvent>
#include <QGridLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPolygonF>
#include <QPushButton>
#include <QScrollBar>
#include <QStyle>
#include <QTextLayout>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
constexpr int TileSpacing = 6;
constexpr int MinimumTileHeight = 38;
constexpr int DragScrollMargin = 24;

class SoundTileButton : public QPushButton
{
public:
    using QPushButton::QPushButton;

    bool editing{false};
    bool playing{false};
    bool dropTarget{false};

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);

        const auto fill = palette().color(QPalette::Button);
        const auto ink = palette().color(QPalette::ButtonText);
        const auto accent = palette().color(QPalette::Highlight);
        QColor overlay = playing || dropTarget ? accent : ink;
        overlay.setAlpha(playing ? 38 : isDown() ? 30 : underMouse() ? 16 : 0);
        const QRectF surface = QRectF(rect()).adjusted(1, 1, -1, -1);
        QColor border = ink;
        border.setAlpha(46);
        painter.setPen(QPen(dropTarget || hasFocus() || playing ? accent : border,
                            dropTarget || hasFocus() ? 2 : 1));
        painter.setBrush(fill);
        painter.drawRoundedRect(surface, 6, 6);
        painter.setPen(Qt::NoPen);
        painter.setBrush(overlay);
        painter.drawRoundedRect(surface, 6, 6);

        const auto iconRect = style()->visualRect(layoutDirection(), rect(),
                                                   {8, (height() - 12) / 2, 12, 12});
        painter.setBrush(playing ? accent : ink);
        if (editing) {
            for (int y : {2, 6, 10}) {
                painter.drawEllipse(QPointF(iconRect.x() + 4, iconRect.y() + y), 1, 1);
                painter.drawEllipse(QPointF(iconRect.x() + 8, iconRect.y() + y), 1, 1);
            }
        } else if (playing) {
            const int barHeights[] = {6, 11, 8};
            for (int i = 0; i < 3; ++i)
                painter.drawRoundedRect(QRectF(iconRect.x() + 1 + 4 * i, iconRect.bottom() - barHeights[i],
                                               2, barHeights[i]), 1, 1);
        } else {
            const auto start = QPointF(iconRect.x() + 3, iconRect.y() + 1);
            painter.drawPolygon(QPolygonF{start, start + QPointF(8, 5), start + QPointF(0, 10)});
        }

        const auto textRect = style()->visualRect(layoutDirection(), rect(), rect().adjusted(26, 0, -8, 0));
        if (textRect.width() <= 0)
            return;
        painter.setPen(ink);
        const int align = layoutDirection() == Qt::RightToLeft ? Qt::AlignRight : Qt::AlignLeft;
        const int flags = Qt::AlignVCenter | Qt::TextSingleLine | align;
        const auto metrics = fontMetrics();
        const auto label = text();
        if (metrics.horizontalAdvance(label) <= textRect.width()) {
            painter.drawText(textRect, flags, label);
            return;
        }

        QTextLayout wrapped(label, font(), this);
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        wrapped.setTextOption(option);
        wrapped.beginLayout();
        auto firstLine = wrapped.createLine();
        firstLine.setLineWidth(textRect.width());
        wrapped.endLayout();

        const auto first = label.left(firstLine.textLength()).trimmed();
        const auto remainder = label.mid(firstLine.textLength()).trimmed();
        const int lineSpacing = remainder.isEmpty() ? 0 : metrics.lineSpacing();
        QRect lineRect(textRect.x(), (height() - metrics.height() - lineSpacing) / 2,
                       textRect.width(), metrics.height());
        painter.drawText(lineRect, flags, metrics.elidedText(first, Qt::ElideRight, lineRect.width()));
        if (!remainder.isEmpty()) {
            lineRect.translate(0, lineSpacing);
            painter.drawText(lineRect, flags, metrics.elidedText(remainder, Qt::ElideRight, lineRect.width()));
        }
    }
};
}

class SoundsGrid::Tile : public QWidget
{
public:
    explicit Tile(QWidget *parent) : QWidget(parent)
    {
        button = new SoundTileButton(this);
        button->setObjectName(QStringLiteral("soundTile"));
        button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        button->setFocusPolicy(Qt::StrongFocus);
        button->setAttribute(Qt::WA_Hover);
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        remove = new QToolButton(this);
        remove->setObjectName(QStringLiteral("soundRemoveButton"));
        remove->setText(QStringLiteral("×"));
        remove->setAutoRaise(true);
        remove->setFixedSize(22, 22);
        remove->setFocusPolicy(Qt::StrongFocus);

        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(1);
        layout->addWidget(button, 1);
        layout->addWidget(remove);
    }

    void setName(const QString &name)
    {
        button->setText(name);
        button->setAccessibleName(name);
        remove->setAccessibleName(tr("Remove %1").arg(name));
        remove->setToolTip(QStringLiteral("<span>%1</span>").arg(tr("Remove %1").arg(name).toHtmlEscaped()));
        updateHelp();
    }

    void setEditing(bool editing)
    {
        button->editing = editing;
        button->setCursor(editing ? Qt::OpenHandCursor : Qt::PointingHandCursor);
        button->update();
        remove->setVisible(editing);
        updateHelp();
    }

    void setPlaying(bool playing)
    {
        button->playing = playing;
        button->update();
        updateHelp();
    }

    SoundTileButton *button;
    QToolButton *remove;

private:
    void updateHelp()
    {
        QStringList help;
        if (button->playing)
            help.append(tr("Playing"));
        if (button->editing) {
            const auto earlier = QKeySequence(Qt::ALT | Qt::Key_Left).toString(QKeySequence::NativeText);
            const auto later = QKeySequence(Qt::ALT | Qt::Key_Right).toString(QKeySequence::NativeText);
            help.append(tr("Double-click or press F2 to rename."));
            help.append(tr("Drag to reorder, or press %1 or %2.").arg(earlier, later));
        }
        button->setAccessibleDescription(help.join(QLatin1Char(' ')));
        help.prepend(button->text());
        for (QString &line : help)
            line = line.toHtmlEscaped();
        button->setToolTip(QStringLiteral("<span>%1</span>").arg(help.join(QStringLiteral("<br>"))));
    }
};

SoundsGrid::SoundsGrid(QWidget *parent)
    : QScrollArea(parent)
    , m_content(new QWidget)
    , m_grid(new QGridLayout)
    , m_emptyLabel(new QLabel(tr("No sounds yet"), m_content))
{
    setObjectName(QStringLiteral("soundsGrid"));
    setAccessibleName(tr("Sounds"));
    setFrameShape(QFrame::NoFrame);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setWidgetResizable(true);
    setWidget(m_content);
    m_content->setAutoFillBackground(false);
    viewport()->setAutoFillBackground(false);
    viewport()->setAcceptDrops(true);

    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setSpacing(TileSpacing);
    auto *layout = new QVBoxLayout(m_content);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_emptyLabel);
    layout->addLayout(m_grid);
    layout->addStretch();

    m_dragScrollTimer.setInterval(30);
    connect(&m_dragScrollTimer, &QTimer::timeout, this, [this] {
        auto *bar = verticalScrollBar();
        bar->setValue(bar->value() + m_dragScrollStep);
        setDropTarget(dropTargetAt(m_dragPosition));
    });
}

void SoundsGrid::setEntries(const SfxEntryList &entries)
{
    ++m_entriesRevision;
    const bool countChanged = m_tiles.size() != entries.size();
    m_pressedRow = -1;
    m_dragScrollTimer.stop();
    setDropTarget(-1);
    m_dragRow = -1;
    if (m_playingRow >= entries.size())
        setPlayingRow(-1);
    while (m_tiles.size() > entries.size()) {
        auto *tile = m_tiles.takeLast();
        m_grid->removeWidget(tile);
        tile->hide();
        tile->deleteLater();
    }
    for (int row = m_tiles.size(); row < entries.size(); ++row) {
        auto *tile = new Tile(m_content);
        tile->button->setFixedHeight(tileHeight());
        tile->setEditing(m_editing);
        tile->button->setProperty("soundRow", row);
        tile->button->installEventFilter(this);
        connect(tile->button, &QPushButton::clicked, this, [this, row] {
            if (!m_editing)
                emit playRequested(row);
        });
        connect(tile->remove, &QToolButton::clicked, this, [this, row] { removeTile(row); });
        connect(tile->button, &QWidget::customContextMenuRequested, this, [this, tile, row](const QPoint &pos) {
            const auto revision = m_entriesRevision;
            auto *menu = new QMenu(tile);
            connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
            menu->addAction(tr("Rename…"), tile, [this, row, revision] {
                if (revision == m_entriesRevision)
                    emit renameRequested(row);
            });
            menu->addAction(tr("Remove"), tile, [this, row, revision] {
                if (revision == m_entriesRevision)
                    removeTile(row);
            });
            menu->popup(tile->button->mapToGlobal(pos));
        });
        m_tiles.append(tile);
    }
    for (int row = 0; row < entries.size(); ++row)
        m_tiles[row]->setName(entries[row].name);
    if (countChanged)
        arrangeTiles();
    m_emptyLabel->setVisible(entries.isEmpty());
}

void SoundsGrid::setColumnCount(int columns)
{
    if (m_columns == columns)
        return;
    m_columns = qBound(2, columns, 4);
    arrangeTiles();
}

void SoundsGrid::setEditing(bool editing)
{
    if (m_editing == editing)
        return;
    m_editing = editing;
    m_pressedRow = -1;
    if (!editing) {
        m_dragScrollTimer.stop();
        setDropTarget(-1);
    }
    for (auto *tile : m_tiles)
        tile->setEditing(editing);
}

void SoundsGrid::setPlayingRow(int row)
{
    if (row < 0 || row >= m_tiles.size())
        row = -1;
    if (row == m_playingRow)
        return;
    if (m_playingRow >= 0)
        m_tiles[m_playingRow]->setPlaying(false);
    m_playingRow = row;
    if (row >= 0)
        m_tiles[row]->setPlaying(true);
}

int SoundsGrid::tileHeight() const
{
    const auto metrics = fontMetrics();
    return qMax(MinimumTileHeight, metrics.height() + metrics.lineSpacing() + 10);
}

QSize SoundsGrid::sizeHint() const
{
    const int rows = qMax(1, (int(m_tiles.size()) + m_columns - 1) / m_columns);
    return {0, rows * tileHeight() + (rows - 1) * TileSpacing};
}

QSize SoundsGrid::minimumSizeHint() const
{
    return {0, tileHeight()};
}

void SoundsGrid::arrangeTiles()
{
    while (auto *item = m_grid->takeAt(0))
        delete item;
    for (int column = 0; column < 4; ++column)
        m_grid->setColumnStretch(column, column < m_columns ? 1 : 0);
    for (int row = 0; row < m_tiles.size(); ++row)
        m_grid->addWidget(m_tiles[row], row / m_columns, row % m_columns);
    updateGeometry();
}

void SoundsGrid::changeEvent(QEvent *event)
{
    QScrollArea::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        for (auto *tile : m_tiles)
            tile->button->setFixedHeight(tileHeight());
        updateGeometry();
    }
}

bool SoundsGrid::eventFilter(QObject *object, QEvent *event)
{
    if (!m_editing)
        return QScrollArea::eventFilter(object, event);

    bool isTile = false;
    const int row = object->property("soundRow").toInt(&isTile);
    if (!isTile || row < 0 || row >= m_tiles.size() || m_tiles[row]->button != object)
        return QScrollArea::eventFilter(object, event);
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton) {
            m_pressedRow = row;
            m_pressPosition = mouse->position().toPoint();
        }
        break;
    }
    case QEvent::MouseMove: {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (m_pressedRow == row && mouse->buttons().testFlag(Qt::LeftButton) &&
            (mouse->position().toPoint() - m_pressPosition).manhattanLength() >= QApplication::startDragDistance()) {
            m_tiles[row]->button->setDown(false);
            m_pressedRow = -1;
            startDrag(row, m_pressPosition);
            return true;
        }
        break;
    }
    case QEvent::MouseButtonRelease:
        m_pressedRow = -1;
        break;
    case QEvent::MouseButtonDblClick: {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton) {
            m_pressedRow = -1;
            m_tiles[row]->button->setDown(false);
            emit renameRequested(row);
            return true;
        }
        break;
    }
    case QEvent::KeyPress: {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_F2 && key->modifiers() == Qt::NoModifier && !key->isAutoRepeat()) {
            emit renameRequested(row);
            return true;
        }
        if (key->modifiers() == Qt::NoModifier && (key->key() == Qt::Key_Backspace || key->key() == Qt::Key_Delete)) {
            removeTile(row);
            return true;
        }
        if (key->modifiers() == Qt::AltModifier && (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)) {
            const bool earlier = (key->key() == Qt::Key_Left) != (layoutDirection() == Qt::RightToLeft);
            moveTile(row, row + (earlier ? -1 : 1));
            return true;
        }
        break;
    }
    default:
        break;
    }
    return QScrollArea::eventFilter(object, event);
}

void SoundsGrid::moveTile(int from, int to)
{
    if (from == to || to < 0 || to >= m_tiles.size())
        return;
    emit moveRequested(from, to);
    if (to < m_tiles.size()) {
        auto *button = m_tiles[to]->button;
        button->setFocus(Qt::OtherFocusReason);
        ensureWidgetVisible(button, 0, 0);
    }
}

void SoundsGrid::removeTile(int row)
{
    if (row >= m_tiles.size())
        return;
    const bool restoreFocus = m_editing && m_tiles[row]->isAncestorOf(QApplication::focusWidget());
    emit removeRequested(row);
    if (restoreFocus && m_editing && !m_tiles.isEmpty()) {
        auto *button = m_tiles[qMin(row, int(m_tiles.size()) - 1)]->button;
        button->setFocus(Qt::OtherFocusReason);
        ensureWidgetVisible(button, 0, 0);
    }
}

void SoundsGrid::startDrag(int row, const QPoint &hotspot)
{
    m_dragRow = row;
    auto *drag = new QDrag(this);
    auto *mime = new QMimeData;
    mime->setData(QStringLiteral("application/x-openkj-sound"), {});
    drag->setMimeData(mime);
    drag->setPixmap(m_tiles[row]->button->grab());
    drag->setHotSpot(hotspot);
    const QPointer<SoundsGrid> alive(this);
    const auto action = drag->exec(Qt::MoveAction);
    if (!alive)
        return;
    const int target = m_dropTarget;
    setDropTarget(-1);
    m_dragScrollTimer.stop();
    m_dragRow = -1;
    if (action == Qt::MoveAction)
        moveTile(row, target);
}

void SoundsGrid::setDropTarget(int row)
{
    if (row == m_dropTarget)
        return;
    if (m_dropTarget >= 0 && m_dropTarget < m_tiles.size()) {
        auto *button = m_tiles[m_dropTarget]->button;
        button->dropTarget = false;
        button->update();
    }
    m_dropTarget = row;
    if (row >= 0 && row != m_dragRow) {
        auto *button = m_tiles[row]->button;
        button->dropTarget = true;
        button->update();
    }
}

int SoundsGrid::dropTargetAt(const QPoint &viewportPosition) const
{
    const QPoint point = m_content->mapFrom(viewport(), viewportPosition);
    for (int row = 0; row < m_tiles.size(); ++row) {
        if (m_tiles[row]->geometry().adjusted(-TileSpacing / 2, -TileSpacing / 2,
                                               TileSpacing / 2, TileSpacing / 2).contains(point))
            return row;
    }
    return int(m_tiles.size()) - 1;
}

void SoundsGrid::dragEnterEvent(QDragEnterEvent *event)
{
    if (m_editing && m_dragRow >= 0 && event->source() == this)
        event->acceptProposedAction();
}

void SoundsGrid::dragMoveEvent(QDragMoveEvent *event)
{
    if (!m_editing || m_dragRow < 0 || event->source() != this)
        return;
    m_dragPosition = event->position().toPoint();
    setDropTarget(dropTargetAt(m_dragPosition));
    m_dragScrollStep = 0;
    if (m_dragPosition.y() < DragScrollMargin)
        m_dragScrollStep = -8;
    else if (m_dragPosition.y() >= viewport()->height() - DragScrollMargin)
        m_dragScrollStep = 8;
    if (m_dragScrollStep != 0 && !m_dragScrollTimer.isActive())
        m_dragScrollTimer.start();
    else if (m_dragScrollStep == 0)
        m_dragScrollTimer.stop();
    event->acceptProposedAction();
}

void SoundsGrid::dragLeaveEvent(QDragLeaveEvent *event)
{
    setDropTarget(-1);
    m_dragScrollTimer.stop();
    event->accept();
}

void SoundsGrid::dropEvent(QDropEvent *event)
{
    if (!m_editing || m_dragRow < 0 || event->source() != this)
        return;
    setDropTarget(dropTargetAt(event->position().toPoint()));
    m_dragScrollTimer.stop();
    event->acceptProposedAction();
}
