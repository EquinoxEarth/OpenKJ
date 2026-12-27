#ifndef MEDIABACKEND_H
#define MEDIABACKEND_H

#include <QObject>
#include <QTimer>
#include <QThread>
#include <QMutex>
#include <QImage>
#include <QPointer>
#include <QProcess>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <memory>
#include <vector>
#include <atomic>
#include <QFutureWatcher>
#include <QVariantAnimation>
#include <deque>
#include <functional>
#include <gst/gst.h>
#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include "settings.h"
#include "audiofader.h"
#include "trackgaincache.h"
#include "videodisplay.h"
#include <spdlog/spdlog.h>

std::ostream& operator<<(std::ostream& os, const QString& s);
namespace okj { class AudioOutputGuard; }

#define STUP 1.0594630943592952645618252949461
#define STDN 0.94387431268169349664191315666784
#define Multiplex_Normal 0
#define Multiplex_LeftChannel 1
#define Multiplex_RightChannel 2

class MediaBackend : public QObject
{
    Q_OBJECT
public:
    std::string m_loggingPrefix;
    std::shared_ptr<spdlog::logger> m_logger;
    
    enum MediaType {
        Karaoke,
        BackgroundMusic,
        SFX,
        VideoPreview
    };

    enum State {
        PlayingState=0,
        PausedState,
        StoppedState,
        EndOfMediaState,
        UnknownState
    };

    enum accel {
        OpenGL=0,
        XVideo
    };

    struct AudioOutputDevice {
        QString id;
        QString name;
        bool isDefault{false};
    };

    explicit MediaBackend(QObject *parent, QString objectName, MediaType type);
    ~MediaBackend() override;

    static bool canChangeTempo() { return true; }
    static bool canFade() { return true; }
    static bool canPitchShift() { return true; }
    bool hasVideo() { return m_hasVideo; }
    bool isSilent();
    void setAccelType(const accel &type=accel::XVideo) {}
    void setAudioOutputDevice(const AudioOutputDevice &device, bool applyImmediately = true);
    void setAudioOutputDevice(const QString &deviceName, bool applyImmediately = true);
    QString activeAudioOutputDevice() const { return m_activeOutputDevice; }
    QString activeAudioOutputDeviceId() const { return m_outputDeviceId; }
    static QList<AudioOutputDevice> outputDevices();
    static QList<AudioOutputDevice> previewOutputDevices(const QStringList &activeOutputs);
    bool outputRecoveryPending() const { return m_recovery.has_value(); }
    void retryAudioOutput();
    void audioOutputsChanged();
    bool hasPreviewAudioOutput() const;
    void setAudioNormalizationEnabled(bool enabled);
    // Returns a referenced pad after the karaoke DSP and before live volume.
    GstPad *recordingMusicPad() const;
    void setVideoOutputWidgets(const std::vector<QWidget*>& surfaces);
    void setVideoEnabled(const bool &enabled);
    [[nodiscard]] bool isVideoEnabled() const { return m_videoEnabled; }
    bool hasActiveVideo();
    [[nodiscard]] int getVolume() const { return m_volume; }
    void forceVideoExpose() {}
    QString getName() { return m_objName; }
    void writePipelinesGraphToFile(const QString& filePath) {}

    qint64 position();
    qint64 duration();
    State state();
    bool isPlaybackStopped() const { return m_state == StoppedState && !m_cdgStateBusy; }
    static QStringList getOutputDevices(QStringList *defaultOutputs = nullptr);
    static QStringList getPreviewOutputDevices(const QStringList &activeOutputs);
    
    static QString msToMMSS(const qint64 &msec)
    {
        QString sec;
        QString min;
        int seconds = (int) (msec / 1000) % 60 ;
        int minutes = (int) ((msec / (1000*60)) % 60);

        if (seconds < 10)
            sec = "0" + QString::number(seconds);
        else
        {
            sec = QString::number(seconds);
        }
        min = QString::number(minutes);
        return QString(min + ":" + sec);
    }

private:
    QString m_objName;
    MediaType m_type;
    Settings m_settings;

    // GStreamer elements
    GstElement *m_pipeline{nullptr};
    GstElement *m_cdgPipeline{nullptr};
    GstClock *m_sharedClock{nullptr};
    GstElement *m_pitch{nullptr};
    GstElement *m_scaleTempo{nullptr};
    GstElement *m_eq{nullptr};
    GstElement *m_karaokeLevel{nullptr};
    GstElement *m_panorama{nullptr};
    GstElement *m_audioSink{nullptr};
    GstElement *m_volumeElement{nullptr};
    GstElement *m_audioBin{nullptr};
    GstElement *m_downmixFilter{nullptr};
    bool m_downmixEnabled{false};

    std::atomic<bool> m_hasVideo{false};
    bool m_videoEnabled{true};
    bool m_fade{false};
    bool m_stopAfterFade{false};
    bool m_suppressedForKaraoke{false};
    // Odd generations accept frames; even generations represent stopped playback.
    // Streaming callbacks capture this before pulling a sample.
    std::atomic<quint64> m_frameGeneration{0};
    struct VideoCallbackContext {
        MediaBackend *backend;
        std::shared_ptr<std::atomic_bool> active;
    };
    std::shared_ptr<std::atomic_bool> m_playbinVideoActive;
    QMutex m_frameMutex;
    QImage m_pendingFrame;
    bool m_frameDeliveryQueued{false};
    QThreadPool m_cdgScalePool;
    QFutureWatcher<std::shared_ptr<VideoDisplayFrame>> m_cdgScaleWatcher{this};
    quint64 m_scalingGeneration{0};
    void presentVideoFrame(const std::shared_ptr<VideoDisplayFrame> &frame, quint64 generation);

    void queueVideoFrame(QImage image, quint64 generation);
    void deliverVideoFrame();
    void invalidateVideoFrames(bool stopping);

    // Connected display widgets
    QList<QPointer<VideoDisplay>> m_videoSinks;

    QString m_filename;
    QString m_cdgFilename;
    AudioOutputDevice m_requestedOutput;
    QString m_activeOutputDevice;
    QString m_outputDeviceId;
    bool m_audioBinReady{false};
    bool m_playRequested{false};
    qint64 m_lastPositionMs{0};
    struct OutputRecovery {
        qint64 position, duration;
        bool resume;
        QString reason;
        bool retrying{false};
    };
    std::optional<OutputRecovery> m_recovery;
    std::shared_ptr<okj::AudioOutputGuard> m_outputGuard, m_outgoingGuard;
    QString m_routeError;
    bool applyAudioOutputDevice();
    bool ensureAudioOutput();
    void saveResolvedOutput();
    void holdForAudioOutput(const QString &reason);
    bool checkAudioOutputs(bool opening = false);
    void logAudioWarning(GstMessage *message, bool outgoing);

    QTimer m_eventTimer;
    QTimer m_cdgTempoTimer;
    QPointer<AudioFader> m_fader{nullptr};

    // A Break Music transition retains the old playbin until the new track
    // has faded in. Its bus never drives the current track's public state.
    GstElement *m_outgoingPipeline{nullptr};
    GstElement *m_outgoingVolume{nullptr};
    GstElement *m_outgoingEq{nullptr};
    std::shared_ptr<QTemporaryDir> m_outgoingTempDir;
    double m_outgoingNormalizationGain{1.0};
    double m_crossfadeGain{1.0};
    QVariantAnimation m_crossfadeRamp;
    qint64 m_breakMusicCrossfadeMs{2000};
    qint64 m_pendingCrossfadeMs{0};
    bool m_crossfadeRequested{false};
    bool m_loadingCrossfade{false};
    bool m_crossfadePaused{false};
    QElapsedTimer m_crossfadeStartupTimer;
    void finishCrossfade(bool preserveStartup = false);
    void pollOutgoingTrack();
    void startCrossfadeRamp();

    int m_volume{100};
    bool m_normalizeAudio{false};
    QString m_normalizationPath;
    okj::TrackGainKey m_normalizationKey;
    std::shared_ptr<std::atomic_bool> m_normalizationCancelled;
    bool m_normalizationAnalyzed{false};
    double m_normalizationGain{1.0};
    QVariantAnimation m_normalizationRamp;
    void startAudioNormalization(bool beforePlayback = false);
    void cancelAudioNormalization();
    void rampAudioNormalization(double gain);
    void applyOutputGain(double fadeMultiplier);
    bool m_muted{false};
    int m_pitchShift{0};
    int m_tempoPercent{100};
    struct KaraokeIntroFade {
        qint64 onsetMs;
        qint64 leadMs;
    };
    std::optional<KaraokeIntroFade> m_karaokeIntroFade;
    int m_mplxMode{Multiplex_Normal};
    bool m_eqBypass{true};
    std::array<int,10> m_eqLevels{0,0,0,0,0,0,0,0,0,0};

    // MP4 Rate-control Members
    bool m_rateControlledVideo{false};
    double m_appliedVideoRate{1.0};
    QTimer m_videoTempoTimer;
    bool seekVideoRate(qint64 positionMs);

    std::shared_ptr<QTemporaryDir> m_tempDir;
    State m_state{StoppedState};

    bool m_silenceDetect{false};
    bool m_silenceDetectedEmitted{false};
    bool m_cdgGraphicsFinished{false};
    qint64 m_cdgLastDrawPosMs{-1};
    std::optional<qint64> m_verifiedTailMs;
    GstClockTime m_silenceAllowedAt{GST_CLOCK_TIME_NONE};
    GstClockTime m_quietAudioStart{GST_CLOCK_TIME_NONE};
    GstClockTime m_quietAudioEnd{GST_CLOCK_TIME_NONE};
    qint64 m_lastDuration{-1};

    void resetSilenceDetection();
    void readKaraokeLevel(const GstStructure *level);
    void checkKaraokeSilence(qint64 positionMs);

    void setupPipeline();
    void applyDownmix();
    bool setupCdgPipeline(const QString &cdgPath);
    bool seekCdg(qint64 positionMs);
    void destroyCdgPipeline();
    void updateVolume();
    void updateAudioFilters();
    QElapsedTimer m_cdgSyncTimer;
    qint64 m_lastCdgSyncCheckMs{-1};
    qint64 m_lastCdgCorrectionMs{-1};

    friend struct MediaBackendTestAccess;
    void handleBusMessage(GstMessage *msg);
    void failPlayback(const QString &message);
    bool m_playbackFailed{false};

    static GstFlowReturn onNewVideoSample(
        GstAppSink *sink,
        gpointer userData
    );

    // Coordinated seek handling code
    enum class SeekPhase {
        Idle,
        WaitingForPause,
        WaitingForSeek
    };

    SeekPhase m_seekPhase{SeekPhase::Idle};

    qint64 m_seekTargetMs{0};
    bool m_resumeAfterSeek{false};

    QElapsedTimer m_seekTimer;

    void processCoordinatedSeek();
    void finishCoordinatedSeek(bool success);
    bool m_cdgStartPending{false};
    GstClockTime m_cdgRunningTime{0};
    QElapsedTimer m_cdgStartTimer;
    void prepareCdgPlayback();
    void processCdgStartup();
    struct CdgStateResult {
        GstState target;
        quint64 revision;
        GstStateChangeReturn audio, cdg;
        bool cancelled;
        qint64 elapsedMs;
        std::shared_ptr<GstMessage> error;
    };
    QFutureWatcher<CdgStateResult> m_cdgStateWatcher{this};
    std::shared_ptr<std::atomic<quint64>> m_cdgStateRevision = std::make_shared<std::atomic<quint64>>(0);
    bool m_cdgStateBusy{false};
    bool m_stopCompletionPending{false};
    qint64 m_stateChangePosition{0}, m_stateChangeDuration{0};
    std::deque<std::function<void()>> m_deferredControls;
    bool deferControl(std::function<void()> control);
    void requestCdgState(GstState target);

private slots:
    void eventTimer_timeout();

public slots:
    void setVideoOffset(int offsetMs) {}
    void play(bool startSilent = false);
    void setSuppressedForKaraoke(bool suppressed, bool crossfade);
    void scheduleKaraokeIntroFade(qint64 onsetMs, qint64 silenceMs, bool fadeBreakMusic);
    void setBreakMusicCrossfadeSeconds(double seconds);
    bool crossfadeTo(const QString &filename, qint64 durationMs);
    void pause();
    void setMedia(const QString &filename);
    void setMediaCdg(const QString &cdgFilename, const QString &audioFilename,
                     std::optional<okj::TrackGainKey> sourceGainKey = std::nullopt,
                     std::shared_ptr<QTemporaryDir> directory = {},
                     std::optional<qint64> lastDrawMs = std::nullopt,
                     std::optional<qint64> verifiedTailMs = std::nullopt);
    void setMuted(const bool &muted);
    bool isMuted();
    void setPosition(const qint64 &position);
    void setVolume(const int &volume);
    void stop(const bool &skipFade = false);
    void rawStop();
    void setPitchShift(const int &pitchShift);
    void fadeOut(const bool &waitForFade = true);
    void fadeIn(const bool &waitForFade = true);
    void setUseFader(const bool &fade) { m_fade = fade; }
    void setUseSilenceDetection(const bool &enabled);
    void setTempo(const int &percent);
    void setMplxMode(const int &mode);
    void setEqBypass(const bool &m_bypass);
    void setEqLevel(const int &band, const int &level);
    void fadeInImmediate();
    void fadeOutImmediate();

signals:
    // Emitted on the GUI thread after delivering the newest available frame.
    void frameReady(const QImage &image, quint64 generation);
    void audioAvailableChanged(const bool audioAvailable);
    void bufferStatusChanged(const int status);
    void durationChanged(const qint64 duration);
    void mutedChanged(const bool muted);
    void positionChanged(const qint64 position);
    void stateChanged(const State state);
    void stopCompleted();
    void hasActiveVideoChanged(const bool hasVideo);
    void volumeChanged(const int vol);
    void silenceDetected();
    void karaokeIntroFadeDue();
    void crossfadeRequested(qint64 durationMs);
    void pitchChanged(const int key);
    void audioError(const QString &msg);
    void audioOutputLost(const QString &device, const QString &reason);
    void audioOutputRestored();
};

#endif // MEDIABACKEND_H
