#include "videodisplay.h"
#include <QFileInfo>
#include <QtConcurrent/QtConcurrentRun>
#include <QGraphicsDropShadowEffect>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QPainter>
#include <QPaintEvent>
#include <QSvgRenderer>
#include <QtMath>
#include "xbrz.h"
#include <algorithm>
#include <cstdint>

namespace {

void drawCenteredPixmap(QPainter &painter, const QRect &bounds, const QPixmap &pixmap,
                        Qt::AspectRatioMode aspectRatio)
{
    QRect target(QPoint(), pixmap.size().scaled(bounds.size(), aspectRatio));
    target.moveCenter(bounds.center());
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawPixmap(target, pixmap, pixmap.rect());
}

QPixmap renderLogoWithShadow(const QPixmap &logo, const QSize &size, qreal devicePixelRatio)
{
    auto scaled = logo.scaled(size * devicePixelRatio, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    scaled.setDevicePixelRatio(1.0);
    QGraphicsScene scene;
    auto *item = scene.addPixmap(scaled);
    auto *effect = new QGraphicsDropShadowEffect;
    effect->setColor(QColor(0, 0, 0, 210));
    effect->setBlurRadius(12 * devicePixelRatio);
    effect->setOffset(3 * devicePixelRatio, 5 * devicePixelRatio);
    item->setGraphicsEffect(effect);

    const int padding = qCeil(18 * devicePixelRatio);
    const QRectF source = item->boundingRect().adjusted(-padding, -padding, padding, padding);
    QPixmap rendered(source.size().toSize());
    rendered.fill(Qt::transparent);
    {
        QPainter painter(&rendered);
        scene.render(&painter, QRectF(rendered.rect()), source);
    }
    rendered.setDevicePixelRatio(devicePixelRatio);
    return rendered;
}

} // namespace

QFuture<std::shared_ptr<VideoDisplayFrame>> VideoDisplayFrame::prepareCdg(
    QThreadPool &pool, QImage image, QList<QSize> sizes, bool prescale, Qt::AspectRatioMode aspect)
{
    return QtConcurrent::run(&pool, [image = std::move(image), sizes = std::move(sizes), prescale, aspect] {
        auto frame = std::make_shared<VideoDisplayFrame>(image);
        // Allow two distinct UHD outputs plus a preview without evicting the first
        // output before it paints. The cache allocates only the actual fitted sizes.
        frame->m_scaled.setMaxCost(68 * 1024 * 1024);
        for (const auto &size : sizes)
            frame->scaled(size, prescale, aspect);
        return frame;
    });
}

QImage VideoDisplayFrame::scaled(const QSize &bounds, bool prescaleCdg, Qt::AspectRatioMode aspectRatio)
{
    const QSize targetSize = m_image.size().scaled(bounds, aspectRatio);
    int factor = 1;
    if (prescaleCdg && isCdgSized())
        factor = std::clamp(std::min(targetSize.width() / 300, targetSize.height() / 216), 1, 6);

    const auto key = std::pair{targetSize, factor};
    if (const auto *cached = m_scaled.object(key))
        return *cached;

    QImage scaled;
    if (factor >= 2) {
        auto &enlarged = m_enlarged[factor - 2];
        if (enlarged.isNull()) {
            if (m_argb.isNull())
                m_argb = m_image.convertToFormat(QImage::Format_ARGB32);
            QImage output(m_image.width() * factor, m_image.height() * factor, QImage::Format_ARGB32);
            if (!m_argb.isNull() && !output.isNull()) {
                xbrz::scale(factor,
                            reinterpret_cast<const uint32_t*>(m_argb.constBits()),
                            reinterpret_cast<uint32_t*>(output.bits()),
                            m_argb.width(), m_argb.height(), xbrz::ColorFormat::ARGB);
                enlarged = std::move(output);
            }
        }
        scaled = enlarged.scaled(targetSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    } else {
        scaled = m_image.scaled(targetSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }

    if (!scaled.isNull())
        m_scaled.insert(key, new QImage(scaled), scaled.sizeInBytes());
    return scaled;
}

VideoDisplay::VideoDisplay(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    auto palette = this->palette();
    palette.setColor(QPalette::Window, Qt::black);
    setPalette(palette);
    setMouseTracking(true);

    m_videoSink = new QVideoSink(this);
    connect(m_videoSink, &QVideoSink::videoFrameChanged, this, &VideoDisplay::onVideoFrameChanged);
}

void VideoDisplay::onVideoFrameChanged(const QVideoFrame &frame)
{
    if (frame.isValid()) {
        updateFrame(frame.toImage());
    }
}


void VideoDisplay::setBackground(const QPixmap &pixmap)
{
    m_useDefaultBg = false;
    m_currentBg = pixmap;
    m_staticBackground = {};
    update();
}

QImage VideoDisplay::prepareBackground(const QImage &source, QSize pixels, qreal scale, QColor color, int dim)
{
    if (source.isNull())
        return QImage{};
    QImage result(pixels, QImage::Format_RGB32);
    if (result.isNull())
        return result;
    if (source.hasAlphaChannel())
        result.fill(color.rgb());
    {
        QPainter painter(&result);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        QRect target(QPoint(), source.size().scaled(pixels, Qt::KeepAspectRatioByExpanding));
        target.moveCenter(result.rect().center());
        painter.drawImage(target, source);
        if (dim > 0)
            painter.fillRect(result.rect(), QColor(0, 0, 0, dim));
    }
    result.setDevicePixelRatio(scale);
    return result;
}

bool VideoDisplay::isBackgroundVideo(const QString &path)
{
    const auto suffix = QFileInfo(path).suffix().toLower();
    return suffix == "mp4" || suffix == "mov" || suffix == "m4v";
}

void VideoDisplay::useDefaultBackground()
{
    m_useDefaultBg = true;
    m_currentBg = {};
    m_staticBackground = {};
    update();
}

void VideoDisplay::setTransparentIdleBackground(bool enabled)
{
    if (m_transparentIdleBackground == enabled)
        return;
    m_staticBackground = {};
    m_transparentIdleBackground = enabled;
    updateBackgroundAttributes();
    update();
}

void VideoDisplay::setTransparentFramePadding(bool enabled)
{
    if (m_transparentFramePadding == enabled)
        return;
    m_transparentFramePadding = enabled;
    updateBackgroundAttributes();
    update();
}

void VideoDisplay::setIdleImage(const QPixmap &image, Qt::AspectRatioMode aspectRatio)
{
    m_staticBackground = {};
    m_idleImage = image;
    m_idleImageAspectRatio = aspectRatio;
    if (m_hasActiveVideo)
        return;
    updateBackgroundAttributes();
    update();
}

void VideoDisplay::setIdleLogo(const QPixmap &logo)
{
    m_idleLogo = logo;
    m_idleLogoWithShadow = {};
    update();
}

void VideoDisplay::setIdleLogoAppearance(int sizePercent, bool shadow)
{
    m_idleLogoScale = sizePercent / 100.0;
    m_idleLogoShadow = shadow;
    m_idleLogoWithShadow = {};
    update();
}

void VideoDisplay::setIdleLogoVisible(bool visible)
{
    if (m_idleLogoVisible == visible)
        return;
    m_idleLogoVisible = visible;
    if (!m_idleLogo.isNull())
        update();
}

void VideoDisplay::updateBackgroundAttributes()
{
    const bool hasFrame = m_hasActiveVideo && m_currentFrame;
    const bool opaque = hasFrame ? !m_transparentFramePadding
                                 : !m_transparentIdleBackground && m_idleImage.isNull();
    if (testAttribute(Qt::WA_OpaquePaintEvent) == opaque)
        return;
    setAttribute(Qt::WA_OpaquePaintEvent, opaque);
    setAttribute(Qt::WA_NoSystemBackground, opaque);
}

void VideoDisplay::updateFrame(const QImage &image)
{
    updateSharedFrame(image.isNull() ? nullptr : std::make_shared<VideoDisplayFrame>(image));
}

void VideoDisplay::updateSharedFrame(const std::shared_ptr<VideoDisplayFrame> &frame)
{
    m_currentFrame = frame;
    if (!m_hasActiveVideo) {
        m_hasActiveVideo = true;
        m_staticBackground = {};
        emit activeVideoChanged();
    }
    if (m_transparentIdleBackground || m_transparentFramePadding || !m_idleImage.isNull())
        updateBackgroundAttributes();
    update();
}

void VideoDisplay::clearFrame()
{
    if (!m_hasActiveVideo)
        return;
    m_currentFrame.reset();
    m_hasActiveVideo = false;
    emit activeVideoChanged();
    if (m_transparentIdleBackground || m_transparentFramePadding || !m_idleImage.isNull())
        updateBackgroundAttributes();
    update();
}

void VideoDisplay::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);

    if (m_hasActiveVideo && m_currentFrame)
    {
        if (!m_transparentFramePadding)
            painter.fillRect(event->rect(), Qt::black);
        const bool prescale = m_currentFrame->isCdgSized() && m_settings.cdgPrescalingEnabled();
        const auto aspectRatio = m_settings.enforceAspectRatio() ? Qt::KeepAspectRatio : Qt::IgnoreAspectRatio;
        const auto scaled = m_currentFrame->scaled(size(), prescale, aspectRatio);
        int x = (width() - scaled.width()) / 2;
        int y = (height() - scaled.height()) / 2;
        painter.drawImage(x, y, scaled);
        return;
    }

    const bool showLogo = m_idleLogoVisible && !m_idleLogo.isNull();
    if (!m_idleImage.isNull())
    {
        if (m_idleImage.deviceIndependentSize() == QSizeF(size()))
            painter.drawPixmap(0, 0, m_idleImage);
        else
            drawCenteredPixmap(painter, rect(), m_idleImage, m_idleImageAspectRatio);
    }
    else
    {
        const bool drawDefault = m_useDefaultBg && !showLogo;
        const bool drawImage = !m_useDefaultBg && !m_transparentIdleBackground;
        if (drawDefault || drawImage) {
            const auto ratio = devicePixelRatioF();
            const QSize pixels(qCeil(width() * ratio), qCeil(height() * ratio));
            if (m_staticBackground.size() != pixels || m_staticBackground.devicePixelRatio() != ratio) {
                m_staticBackground = QPixmap(pixels);
                m_staticBackground.setDevicePixelRatio(ratio);
                m_staticBackground.fill(m_transparentIdleBackground ? Qt::transparent : Qt::black);
                QPainter layer(&m_staticBackground);
                if (drawDefault) {
                    const auto logo = m_transparentIdleBackground
                        ? QStringLiteral(":/icons/Icons/openkj-splash-logo.svg")
                        : QStringLiteral(":/icons/Icons/okjlogo.svg");
                    QSvgRenderer renderer(logo);
                    renderer.setAspectRatioMode(Qt::KeepAspectRatio);
                    renderer.render(&layer, QRectF(rect()));
                } else {
                    drawCenteredPixmap(layer, rect(), m_currentBg, Qt::KeepAspectRatioByExpanding);
                }
            }
            painter.drawPixmap(0, 0, m_staticBackground);
        } else if (!m_transparentIdleBackground) {
            painter.fillRect(event->rect(), Qt::black);
        }
    }

    if (showLogo)
        paintIdleLogo(painter);
}

void VideoDisplay::paintIdleLogo(QPainter &painter)
{
    const auto logoSize = m_idleLogo.size().scaled(size() * m_idleLogoScale, Qt::KeepAspectRatio);
    if (logoSize.isEmpty())
        return;

    QRect target(QPoint(), logoSize);
    target.moveCenter(rect().center());
    if (!m_idleLogoShadow || !m_idleLogo.hasAlphaChannel()) {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawPixmap(target, m_idleLogo, m_idleLogo.rect());
        return;
    }

    // Cache the effect separately from the background, which can change every frame.
    const auto pixelRatio = devicePixelRatioF();
    if (m_idleLogoWithShadow.isNull() || m_idleLogoShadowSize != logoSize ||
        m_idleLogoWithShadow.devicePixelRatio() != pixelRatio) {
        m_idleLogoWithShadow = renderLogoWithShadow(m_idleLogo, logoSize, pixelRatio);
        m_idleLogoShadowSize = logoSize;
    }
    const auto padding = (m_idleLogoWithShadow.deviceIndependentSize() - QSizeF(logoSize)) / 2;
    painter.drawPixmap(QPointF(target.topLeft()) - QPointF(padding.width(), padding.height()), m_idleLogoWithShadow);
}
