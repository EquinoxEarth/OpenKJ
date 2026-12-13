#ifndef ROTATIONDISPLAY_H
#define ROTATIONDISPLAY_H

#include "settings.h"
#include <QCache>
#include <QElapsedTimer>
#include <QPixmap>
#include <QPointer>
#include <QVariantAnimation>
#include <QWidget>

class QAction;
class BackgroundVideoOutput;
class QLabel;
class QPainter;
class TableModelRotation;
class VideoDisplay;
class QWindow;

class RotationDisplay : public QWidget
{
    Q_OBJECT
public:
    explicit RotationDisplay(TableModelRotation &rotation, QWidget *parent = nullptr);
    [[nodiscard]] const QStringList &singerNames() const { return m_names; }
    [[nodiscard]] QString currentSingerName() const;
    [[nodiscard]] VideoDisplay *videoDisplay() const { return m_videoDisplay; }
    void saveForShutdown();
    void updateSummary(int durationSeconds);

public slots:
    void refresh();
    void applySettings();
    void setDisplayVisible(bool visible);
    void setFullscreen(bool fullscreen);
    void setCurrentSinger(int singerId, const QString &name);

signals:
    void visibilityChanged(bool visible);

protected:
    void paintEvent(QPaintEvent *) override;
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void changeEvent(QEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    TableModelRotation &m_rotation;
    Settings m_settings;
    QStringList m_names;
    QString m_emptySingerMessage;
    QString m_currentSinger;
    int m_currentSingerId{-1};
    QColor m_textColor;
    int m_rowAlpha{0};
    int m_firstRowAlpha{0};
    QColor m_accentColor;
    QColor m_backgroundColor;
    int m_backgroundDimAlpha{0};
    QString m_backgroundImagePath;
    QPixmap m_backgroundImage;
    QPixmap m_staticLayer;
    QCache<qsizetype, QPixmap> m_cardImages{16 * 1024 * 1024};
    BackgroundVideoOutput *m_backgroundVideo{nullptr};
    QPixmap m_readyBackgroundFrame;
    bool m_backgroundIsVideo{false};
    VideoDisplay *m_videoDisplay{nullptr};
    QLabel *m_summary{nullptr};
    class TickerStrip;
    TickerStrip *m_tickerStrip{nullptr};
    QRectF m_singerArea;
    QRectF m_tickerCurrentArea;
    QRectF m_tickerHeadingArea;
    bool m_ticker{false};
    QString m_tickerLabel;
    struct TickerCard {
        qreal offset;
        qreal width;
        QString number;
        QString text;
    };
    QList<TickerCard> m_tickerCards;
    qreal m_tickerCycleWidth{0};
    qreal m_tickerNumberWidth{0};
    QFont m_tickerFont;
    QFont m_tickerFirstFont;
    QVariantAnimation m_tickerAnimation{this};
    const bool m_syncTickerToDisplay;
    QPointer<QWindow> m_tickerWindow;
    QElapsedTimer m_tickerRefreshClock;
    qreal m_tickerOffset{0};
    bool m_showHeading{true};
    bool m_hideNameNotes{false};
    bool m_shuttingDown{false};
    bool m_changingState{false};
    QByteArray m_windowedGeometry;
    QAction *m_fullscreenAction{nullptr};
    void ensureOnScreen();
    void rememberWindowedGeometry();
    void saveWindowedGeometry();
    void updateContentGeometry();
    void refreshSingers();
    void updateBackgroundPlayback();
    bool presentBackgroundFrame();
    void rebuildTickerCards();
    void updateTickerAnimation();
    void paintSingerList(QPainter &painter) const;
    void paintTickerHeadings(QPainter &painter) const;
    void paintTickerCards(QPainter &painter, const QRectF &area);
    void drawSingerCard(QPainter &painter, const QRectF &rect, qreal radius, qreal inset,
                        qreal numberWidth, const QString &number, const QString &name, bool first) const;
    [[nodiscard]] int maxFontPixels() const;
    [[nodiscard]] QString displayName(const QString &name) const;
};

#endif
