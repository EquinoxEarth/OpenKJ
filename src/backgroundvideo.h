#pragma once

#include <QColor>
#include <QFutureWatcher>
#include <QImage>
#include <QThreadPool>
#include <memory>

class BackgroundVideoStream;
class BackgroundVideoFrame;
class QMediaPlayer;
class QWidget;

// One output per display. Outputs for the same file share a playback clock,
// but each has its own latest-frame queue and image dimensions.
class BackgroundVideoOutput final : public QObject
{
    Q_OBJECT
public:
    explicit BackgroundVideoOutput(QWidget *target);
    ~BackgroundVideoOutput() override;

    enum class Loading { Direct, Preload };
    // Changing the source detaches this output until the caller sets its visibility.
    // Joining a running stream preserves its loading mode and current position.
    bool setSource(const QString &path, Loading loading = Loading::Direct);
    void setActive(bool active);
    void setDimming(QColor background, int alpha);
    [[nodiscard]] QMediaPlayer *player() const;

signals:
    void frameReady(const QImage &image);

private:
    friend class BackgroundVideoStream;
    void prepareFrame();
    void invalidate();

    QWidget *m_target;
    QString m_path;
    std::shared_ptr<BackgroundVideoStream> m_stream;
    std::shared_ptr<BackgroundVideoFrame> m_pending;
    QThreadPool m_pool;
    QFutureWatcher<QImage> m_watcher;
    QColor m_color{Qt::black};
    int m_dim{0};
    quint64 m_generation{0};
    quint64 m_preparingGeneration{0};
    bool m_active{false};
    bool m_preparing{false};
};
