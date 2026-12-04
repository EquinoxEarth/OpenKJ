#include "overflowlabel.h"

#include <QEvent>
#include <QFontMetrics>
#include <QPainter>
#include <QtMath>

namespace {
constexpr int EndpointPauseMs = 4000;
constexpr qreal ScrollPixelsPerSecond = 30.0;
}

OverflowLabel::OverflowLabel(QWidget *parent)
    : QLabel(parent)
{
    setTextFormat(Qt::PlainText);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_scroll.setLoopCount(-1);
    connect(&m_scroll, &QVariantAnimation::valueChanged, this, [this] { update(); });
}

QSize OverflowLabel::sizeHint() const
{
    return {0, fontMetrics().height()};
}

QSize OverflowLabel::minimumSizeHint() const
{
    return sizeHint();
}

void OverflowLabel::setText(const QString &value)
{
    if (text() == value)
        return;
    QLabel::setText(value);
    restartScroll();
}

void OverflowLabel::setScrollOnOverflow(bool enabled)
{
    if (m_scrollOnOverflow == enabled)
        return;
    m_scrollOnOverflow = enabled;
    restartScroll();
}

void OverflowLabel::restartScroll()
{
    m_scroll.stop();
    m_textWidth = QFontMetricsF(font()).size(Qt::TextSingleLine, text()).width();
    const int available = contentsRect().width();
    const qreal overflow = m_textWidth - available;
    if (overflow > 0)
        setToolTip(QStringLiteral("<span>%1</span>").arg(text().toHtmlEscaped()));
    else
        setToolTip({});
    update();

    if (!m_scrollOnOverflow || !isVisible() || window()->isMinimized() || available <= 0 || overflow <= 0)
        return;

    const int travel = qMax(1, qRound(1000 * overflow / ScrollPixelsPerSecond));
    const int duration = 2 * (EndpointPauseMs + travel);
    m_scroll.setDuration(duration);
    m_scroll.setKeyValues({
        {0.0, 0.0},
        {qreal(EndpointPauseMs) / duration, 0.0},
        {qreal(EndpointPauseMs + travel) / duration, overflow},
        {qreal(2 * EndpointPauseMs + travel) / duration, overflow},
        {1.0, 0.0}
    });
    m_scroll.start();
}

void OverflowLabel::paintEvent(QPaintEvent *event)
{
    QFrame::paintEvent(event);
    const QRect area = contentsRect();
    const bool rtl = text().isRightToLeft();
    const int flags = Qt::AlignAbsolute | (rtl ? Qt::AlignRight : Qt::AlignLeft)
                      | Qt::AlignVCenter | Qt::TextSingleLine;
    QPainter painter(this);
    painter.setClipRect(area);
    painter.setPen(palette().color(foregroundRole()));
    painter.setLayoutDirection(rtl ? Qt::RightToLeft : Qt::LeftToRight);

    if (!m_scrollOnOverflow) {
        const auto displayed = fontMetrics().elidedText(
            text(), Qt::ElideRight, area.width(), Qt::TextSingleLine);
        painter.drawText(area, flags, displayed);
        return;
    }

    const qreal width = qMax(qreal(area.width()), m_textWidth);
    const qreal offset = m_scroll.state() == QAbstractAnimation::Running
        ? m_scroll.currentValue().toReal() : 0.0;
    const qreal left = rtl ? area.x() + area.width() - width + offset : area.x() - offset;
    painter.drawText(QRectF(left, area.y(), width, area.height()), flags, text());
}

void OverflowLabel::resizeEvent(QResizeEvent *event)
{
    QLabel::resizeEvent(event);
    restartScroll();
}

void OverflowLabel::showEvent(QShowEvent *event)
{
    QLabel::showEvent(event);
    restartScroll();
}

void OverflowLabel::hideEvent(QHideEvent *event)
{
    m_scroll.stop();
    QLabel::hideEvent(event);
}

void OverflowLabel::changeEvent(QEvent *event)
{
    QLabel::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
        restartScroll();
}
