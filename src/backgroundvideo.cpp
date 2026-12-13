#include "backgroundvideo.h"
#include "videodisplay.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMediaPlayer>
#include <QVideoSink>
#include <QtConcurrent/QtConcurrentRun>
#include <mutex>
#include <utility>

class BackgroundVideoFrame
{
public:
    explicit BackgroundVideoFrame(const QVideoFrame &frame) : m_frame(frame) {}

    const QImage &image()
    {
        // The two scaling workers can arrive in either order. Map the decoder
        // buffer only once and share the immutable pixels between them.
        std::call_once(m_once, [this] { m_image = m_frame.toImage(); });
        return m_image;
    }

private:
    QVideoFrame m_frame;
    QImage m_image;
    std::once_flag m_once;
};

class BackgroundVideoStream final : public QObject
{
public:
    static std::shared_ptr<BackgroundVideoStream> acquire(const QString &path, BackgroundVideoOutput::Loading loading)
    {
        // Only GUI-thread outputs access this index. The last output releases
        // the player and any buffered file, even when a file load is pending.
        const QFileInfo file(path);
        auto key = file.canonicalFilePath();
        if (key.isEmpty())
            key = file.absoluteFilePath();
        if (auto stream = streams.value(key).lock())
            return stream;
        auto stream = std::make_shared<BackgroundVideoStream>(key, QUrl::fromLocalFile(path), loading);
        streams.insert(key, stream);
        return stream;
    }

    BackgroundVideoStream(const QString &key, const QUrl &source, BackgroundVideoOutput::Loading loading)
        : m_key(key), m_source(source)
    {
        auto *sink = new QVideoSink(&player);
        player.setVideoSink(sink);
        player.setLoops(QMediaPlayer::Infinite);
        connect(&player, &QMediaPlayer::tracksChanged, this, [this] { player.setActiveAudioTrack(-1); });
        connect(sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &frame) {
            if (!frame.isValid() || m_outputs.isEmpty())
                return;
            auto shared = std::make_shared<BackgroundVideoFrame>(frame);
            for (auto *output : std::as_const(m_outputs)) {
                output->m_pending = shared;
                output->prepareFrame();
            }
        });
        connect(&player, &QMediaPlayer::errorOccurred, this, [this] {
            if (m_buffer && player.error() != QMediaPlayer::NoError) {
                auto *failedBuffer = std::exchange(m_buffer, nullptr);
                player.setSource(m_source);
                failedBuffer->deleteLater();
                if (!m_outputs.isEmpty())
                    player.play();
            }
        }, Qt::QueuedConnection);

        if (loading == BackgroundVideoOutput::Loading::Direct) {
            player.setSource(source);
            return;
        }
        connect(&m_load, &QFutureWatcherBase::finished, this, [this] {
            auto data = m_load.future().takeResult();
            if (data.isEmpty()) {
                player.setSource(m_source);
            } else {
                m_buffer = new QBuffer(&player);
                m_buffer->setData(std::move(data));
                m_buffer->open(QIODevice::ReadOnly);
                player.setSourceDevice(m_buffer, m_source);
            }
            if (!m_outputs.isEmpty())
                player.play();
        });
        m_load.setFuture(QtConcurrent::run([path = source.toLocalFile()] {
            constexpr qint64 limit = 256 * 1024 * 1024;
            QFile file(path);
            if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly))
                return QByteArray{};
            const auto size = file.size();
            if (size <= 0 || size > limit)
                return QByteArray{};
            auto data = file.read(size + 1);
            return data.size() == size ? data : QByteArray{};
        }));
    }

    ~BackgroundVideoStream() override
    {
        streams.remove(m_key);
        player.videoSink()->disconnect(this);
        player.disconnect(this);
    }

    void subscribe(BackgroundVideoOutput *output)
    {
        m_outputs.append(output);
        if (m_outputs.size() == 1 && !player.source().isEmpty())
            player.play();
    }

    void unsubscribe(BackgroundVideoOutput *output)
    {
        m_outputs.removeOne(output);
        if (m_outputs.isEmpty() && !player.source().isEmpty())
            player.pause();
    }

    QMediaPlayer player;

private:
    inline static QHash<QString, std::weak_ptr<BackgroundVideoStream>> streams;
    QString m_key;
    QUrl m_source;
    QBuffer *m_buffer{nullptr};
    QList<BackgroundVideoOutput *> m_outputs;
    QFutureWatcher<QByteArray> m_load;
};

BackgroundVideoOutput::BackgroundVideoOutput(QWidget *target) : QObject(target), m_target(target)
{
    m_pool.setMaxThreadCount(1);
    connect(&m_watcher, &QFutureWatcherBase::finished, this, [this] {
        const auto image = m_watcher.future().takeResult();
        m_preparing = false;
        if (m_active && m_preparingGeneration == m_generation && !image.isNull())
            emit frameReady(image);
        prepareFrame();
    });
}

BackgroundVideoOutput::~BackgroundVideoOutput()
{
    setActive(false);
}

QMediaPlayer *BackgroundVideoOutput::player() const
{
    return m_stream ? &m_stream->player : nullptr;
}

bool BackgroundVideoOutput::setSource(const QString &path, Loading loading)
{
    if (path == m_path)
        return false;
    setActive(false);
    m_path = path;
    m_stream.reset();
    if (!path.isEmpty())
        m_stream = BackgroundVideoStream::acquire(path, loading);
    return true;
}

void BackgroundVideoOutput::setActive(bool active)
{
    if (!m_stream || m_active == active)
        return;
    m_active = active;
    if (active) {
        m_stream->subscribe(this);
    } else {
        invalidate();
        m_stream->unsubscribe(this);
    }
}

void BackgroundVideoOutput::setDimming(QColor background, int alpha)
{
    if (m_color == background && m_dim == alpha)
        return;
    m_color = background;
    m_dim = alpha;
    invalidate();
}

void BackgroundVideoOutput::invalidate()
{
    ++m_generation;
    m_pending.reset();
}

void BackgroundVideoOutput::prepareFrame()
{
    if (m_preparing || !m_pending)
        return;
    m_preparing = true;
    m_preparingGeneration = m_generation;
    const auto frame = std::exchange(m_pending, {});
    const auto ratio = m_target->devicePixelRatioF();
    const QSize pixels(qCeil(m_target->width() * ratio), qCeil(m_target->height() * ratio));
    m_watcher.setFuture(QtConcurrent::run(&m_pool, [frame, pixels, ratio, color = m_color, dim = m_dim] {
        return VideoDisplay::prepareBackground(frame->image(), pixels, ratio, color, dim);
    }));
}
