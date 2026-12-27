#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include "customlineedit.h"
#include <QtSql>
#include <QSortFilterProxyModel>
#include <QSqlTableModel>
#include <QTemporaryDir>
#include <QDir>
#include <QElapsedTimer>
#include <QTimer>
#include <QSplashScreen>
#include <QLabel>
#include "dlgdatabase.h"
#include "dlgsettings.h"
#include "mediabackend.h"
#include "dlgcdg.h"
#include "rotationdisplay.h"
#include "settings.h"
#include "dlgregularsingers.h"
#include "dlgregularexport.h"
#include "dlgregularimport.h"
#include "dlgrequests.h"
#include "dlgkeychange.h"
#include "src/models/tablemodelkaraokesongs.h"
#include "src/models/tablemodelqueuesongs.h"
#include "src/models/tablemodelrotation.h"
#include "src/models/tablemodelbreaksongs.h"
#include "databaseworker.h"
#include "src/models/tablemodelplaylistsongs.h"
#include "bmdbdialog.h"
#include "breakplaylistimporter.h"
#include "tablelayout.h"
#include <QShortcut>
#include <QSet>
#include <QThread>
#include <QThreadPool>
#include "audiorecorder.h"
#include "dlgbookcreator.h"
#include "dlgeq.h"
#include "updatechecker.h"
#include "dlgaddsinger.h"
#include "dlgsongshop.h"
#include "songshop.h"
#include "durationlazyupdater.h"
#include "librarynormalizationscan.h"
#include "dlgvideopreview.h"
#include "src/models/tablemodelhistorysongs.h"
#include "src/models/tablemodelplaylistsongs.h"
#include "src/models/tablemodelqueuesongs.h"

#include <spdlog/async_logger.h>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <chrono>

class QMessageBox;
class LibraryTab;
class AnalyticsTab;
class SoundsGrid;
#ifdef OPENKJ_HAVE_TRACK_KEY
class DlgTrackKey;
class QMenu;
#endif
template<typename T> class QFutureWatcher;

namespace Ui {
    class MainWindow;
}

class MainWindow : public QMainWindow {
Q_OBJECT

private:
    Settings m_settings;
    std::unique_ptr<Ui::MainWindow> ui;
    std::string m_loggingPrefix{"[MainWindow]"};
    std::shared_ptr<spdlog::logger> m_logger;
    bool m_initialUiSetupDone{false};
    bool m_sliderPositionPressed{false};
    bool m_sliderBmPositionPressed{false};
    bool m_shuttingDown{false};
    bool m_kAASkip{false};
    bool m_karaokePlaybackActive{false};
    bool m_kHasActiveVideo{false};
    bool m_bmHasActiveVideo{false};
    bool m_kNeedAutoSize{false};
    bool m_bNeedAutoSize{true};
    bool m_testMode{false};
    int m_rtClickQueueSongId{-1};
    int m_rtClickRotationSingerId{-1};
    int m_kAANextSinger{-1};
    int m_bmCurrentPlaylist{0};
    QString m_dbRtClickFile;
    QString m_curSinger;
    QString m_curArtist;
    QString m_curTitle;
    QString m_kAANextSongPath;
    SoundsGrid *m_soundsGrid{};
    QFutureWatcher<QList<MediaBackend::AudioOutputDevice>> *m_soundOutputProbe{};
    bool m_soundOutputsChangedDuringProbe{false};
    SfxEntryList m_sounds;
    int m_playingSoundRow{-1};
    QSqlDatabase m_database;
    LibraryTab *m_libraryTab{};
    AnalyticsTab *m_analyticsTab{};
    QTimer m_analyticsCheckpoint{this};
    TableModelKaraokeSongs m_karaokeSongsModel;
    TableModelQueueSongs m_qModel{m_karaokeSongsModel, this};
    ItemDelegateQueueSongs m_qDelegate{this};
    TableModelRotation m_rotModel{this};
    ItemDelegateRotation m_rotDelegate{this};
    TableModelHistorySongs m_historySongsModel{m_karaokeSongsModel};
    TableModelBreakSongs m_tableModelBreakSongs{this};
    TableModelPlaylistSongs m_tableModelPlaylistSongs{m_tableModelBreakSongs, this};
    BreakPlaylistImporter m_playlistImporter{this};
    std::unique_ptr<QSqlTableModel> m_tableModelPlaylists;
    ItemDelegatePlaylistSongs m_itemDelegatePlSongs{this};
    std::unique_ptr<DlgCdg> cdgWindow;
    std::unique_ptr<RotationDisplay> m_rotationDisplay;
    std::unique_ptr<DlgDatabase> dbDialog;
    std::unique_ptr<DlgKeyChange> dlgKeyChange;
#ifdef OPENKJ_HAVE_TRACK_KEY
    std::unique_ptr<DlgTrackKey> m_trackKeyDialog;
    void addEstimateKeyAction(QMenu &menu, const QString &path, const QString &artist, const QString &title);
#endif
    std::unique_ptr<DlgRequests> requestsDialog;
    std::unique_ptr<DlgSongShop> dlgSongShop;
    std::unique_ptr<BmDbDialog> bmDbDialog;
    DlgRegularSingers m_dlgRegularSingers{&m_rotModel, this};
    MediaBackend m_mediaBackendKar{this, "KAR", MediaBackend::Karaoke};
    MediaBackend m_mediaBackendSfx{this, "SFX", MediaBackend::SFX};
    MediaBackend m_mediaBackendBm{this, "BM", MediaBackend::BackgroundMusic};
    AudioRecorder audioRecorder;
    QLabel m_labelSingerCount;
    QLabel m_labelRotationDuration;
    QLabel m_labelAutoplayStatus;
    QLabel m_labelNormalizationStatus;
    QLabel m_labelDatabaseStage;
    QLabel m_labelDatabaseStatus;
    enum class DurationScanState { Idle, Selecting, Scanning, Stopped, Failed };
    DurationScanState m_durationScanState{DurationScanState::Idle};
    qint64 m_durationProcessed{0}, m_durationTotal{0}, m_durationUpdated{0}, m_durationMissing{0}, m_durationFailed{0};
    bool m_libraryLoadFailed{false};
    bool m_historyRefreshPending{false};
    QString m_durationScanError;
    QThreadPool m_normalizationPool;
    std::shared_ptr<okj::LibraryNormalizationControl> m_libraryNormalizationControl;
    qint64 m_normalizationRemaining{0};
    bool m_normalizationSelecting{false};
    okj::LibraryNormalizationResult m_normalizationResult;
    bool m_normalizationKaraokeBusy{false};
    void setNormalizationKaraokeBusy(bool busy);
    void updateDatabaseStatus();
    void connectDurationScanStatus();
    void startLibraryNormalization();
    void stopLibraryNormalization();
    void updateAutoplayStatus();
    void updateNormalizationStatus(bool enabled);
    bool updateKaraokeAutoAdvanceTarget();
    void applyQueueTabLayout();
    okj::DeferredLayout m_queueLayout{this, [this] { applyQueueTabLayout(); }};
    QTimer m_timerKaraokeAA;
    QTimer m_timerSlowUiUpdate;
    QTimer m_timerLazyDurationStart;
    QTimer m_timerTest;
    QTimer m_timerButtonFlash;
    QShortcut m_scutAddSinger{this};
    QShortcut m_scutKSelectNextSinger{this};
    QShortcut m_scutKPlayNextUnsung{this};
    QShortcut m_scutBFfwd{this};
    QShortcut m_scutBPause{this};
    QShortcut m_scutBRestartSong{this};
    QShortcut m_scutBNextTrack{this};
    QShortcut m_scutBCrossfade{this};
    QShortcut m_scutBRwnd{this};
    QShortcut m_scutBStop{this};
    QShortcut m_scutBVolDn{this};
    QShortcut m_scutBVolMute{this};
    QShortcut m_scutBVolUp{this};
    QShortcut m_scutJumpToSearch{this};
    QShortcut m_scutKFfwd{this};
    QShortcut m_scutKPause{this};
    QShortcut m_scutKRestartSong{this};
    QShortcut m_scutKRwnd{this};
    QShortcut m_scutKStop{this};
    QShortcut m_scutKVolDn{this};
    QShortcut m_scutKVolMute{this};
    QShortcut m_scutKVolUp{this};
    QShortcut m_scutLoadRegularSinger{this};
    QShortcut m_scutShowPausedSingers{this};
    QShortcut m_scutRequests{this};
    QShortcut m_scutToggleSingerWindow{this};
    QShortcut m_scutToggleRotationDisplay{this};
    QShortcut m_scutDeleteSinger{nullptr};
    QShortcut m_scutDeleteSong{nullptr};
    QShortcut m_scutDeletePlSong{nullptr};
    std::unique_ptr<LazyDurationUpdateController> m_lazyDurationUpdater;
    std::shared_ptr<std::atomic_bool> m_mediaPreparationCancelled;
    void cancelMediaPreparation();
    void initDatabaseWorker();
    struct KaraokePlaybackRequest {
        okj::QueueSong song;
        bool trackSong{true};
        bool selectSinger{false};
        std::optional<qint64> breakMusicSilenceMs{};
    };
    enum class InterruptionWarning { Never, Playing, PlayingOrPaused };
    QPointer<QMessageBox> m_karaokeInterruptionPrompt;
    std::optional<KaraokePlaybackRequest> m_pendingKaraokePlayback;
    std::optional<KaraokePlaybackRequest> m_startingKaraokePlayback;
    bool m_karaokeStopReady{false};
    bool m_analyticsTrackPlaying{false};
    QDateTime m_analyticsPreviousEndedAt;
    QElapsedTimer m_analyticsGapTimer;
    int m_preparingSingerId{-1};
    int m_preparingQueueSongId{-1};
    int m_playingQueueSongId{-1};
    QString m_karaokeMediaPath;
    QSet<int> m_pendingQueueSongTransfers;
    int m_singerPausePending{-1};
    QPointer<QDialog> m_pausedSingersDialog;
    bool canPauseSinger(int singerId) const;
    void setSingerPaused(int singerId, bool paused, bool upNext = false);
    bool confirmSingerRemoval(QWidget *parent);
    void showPausedSingers();
    bool canTransferQueueSong(int queueSongId) const;
    void addQueueSongTransferMenu(QMenu &menu, const okj::QueueSong &song);
    void addSingerDestinationMenu(QMenu &menu, const QString &title,
                                  const std::function<void(int)> &chooseSinger, int excludedSingerId = -1);

    void requestKaraokePlayback(KaraokePlaybackRequest request, InterruptionWarning warning);
    void requestRotationSong(const okj::RotationSinger &singer, InterruptionWarning warning, bool selectSinger);
    void startKaraokePlayback(const KaraokePlaybackRequest &request);
    void continueKaraokePlayback();
    bool prepareKaraokeSelection(KaraokePlaybackRequest &request);
    void recordKaraokeStart(const KaraokePlaybackRequest &request);
    void setKaraokeNowPlaying(bool hasSong);
    bool discardKaraokeStart();
    void cancelKaraokePlayback();
    void stopKaraokePlayback();
    std::shared_ptr<SongShop> m_songShop;
    std::unique_ptr<UpdateChecker> m_updateChecker;
    OKJSongbookAPI m_songbookApi;
    QWidget *m_historyTabWidget;
    std::mt19937_64 rng;
    QThread *m_dbThread{nullptr};
    DatabaseWorker *m_dbWorker{nullptr};



    void updateIcons();
    void setupShortcuts();
    void setupConnections();
    void setupAudioOutputRecovery();
    void openSettings(MediaBackend *output);
    void setupBreakMusicPanel();
    void setupSoundsPanel();
    void refreshSoundOutputs();
    void updateSoundOutputs(const QList<MediaBackend::AudioOutputDevice> &devices);
    void saveSounds();
    void loadSettings();
    void updateMainWindowVideoPreview(bool visible);
    void setBmPlayingTitle(const QString &title);
    void resetBmLabels();
    void play(const QString &karaokeFilePath);
    void restoreBreakMusicVolume();
    void toggleBreakMusicPlayback();
    void playBmPlaylistSong(PlaylistSong song);
    void startNextBmCrossfade(qint64 durationMs);
    void updateBreakMusicControls();
    void refreshLibrarySong(int songId);
    void moveLibraryTrackToTrash(int songId, QString path);
    void bmAddPlaylist(const QString& title);
    bool bmPlaylistExists(const QString& name);
    void playSound(int row);
    void renameSound(int row);
    void removeSound(int row);
    void moveSound(int from, int to);

public:
    explicit MainWindow(const QSqlDatabase &database, QWidget *parent = nullptr);
    ~MainWindow() override;

signals:
    void audioOutputSelectionChanged();

private slots:
    void search();
    void databaseUpdated();
    void restartLazyDurationScan();
    void databaseCleared();
    void buttonStopClicked();
    void buttonPauseClicked();
    void tableViewDbDoubleClicked(const QModelIndex &index);
    void tableViewRotationDoubleClicked(const QModelIndex &index);
    void tableViewRotationClicked(const QModelIndex &index);
    void tableViewQueueDoubleClicked(const QModelIndex &index);
    void actionExportRegularsTriggered();
    void actionImportRegularsTriggered();
    void actionSettingsTriggered();
    void songDroppedOnSinger(const int &singerId, const int &songId, const int &dropRow);
    void tableViewQueueClicked(const QModelIndex &index);
    void clearRotation();
    void clearSingerQueue();
    void spinBoxKeyValueChanged(const int &arg1);
    void karaokeMediaBackend_positionChanged(const qint64 &position);
    void karaokeMediaBackend_durationChanged(const qint64 &duration);
    void karaokeMediaBackend_stateChanged(const MediaBackend::State &state);
    void sfxAudioBackend_positionChanged(const qint64 &position);
    void sfxAudioBackend_durationChanged(const qint64 &duration);
    void sfxAudioBackend_stateChanged(const MediaBackend::State &state);
    void hasActiveVideoChanged();
    void rotationDataChanged();
    void silenceDetectedKar();
    void tableViewDBContextMenuRequested(const QPoint &pos);
    void tableViewRotationContextMenuRequested(const QPoint &pos);
    void tableViewQueueContextMenuRequested(const QPoint &pos);
    void renameSinger();
    void sliderProgressPressed();
    void sliderProgressReleased();
    void setKeyChange();
    void toggleQueuePlayed();
    void previewKaraokeSong(const QString &path);
    void editSong(const std::shared_ptr<okj::KaraokeSong>& song);
    void markSongBad(const std::shared_ptr<okj::KaraokeSong>& song);
    void karaokeAATimerTimeout();
    void timerButtonFlashTimeout();
    void autosizeViews();
    void autosizeQueueCols();
    void autosizeBmViews();
    void autosizeHistoryCols();
    void bmDbUpdated();
    void bmDbCleared();
    void bmMediaStateChanged(const MediaBackend::State &newState);
    

    void bmMediaPositionChanged(const qint64 &position);
    void bmMediaDurationChanged(const qint64 &duration);
    void tableViewBmPlaylistClicked(const QModelIndex &index);
    void tableViewBmPlaylistDoubleClicked(const QModelIndex &index);
    void tableViewBmDbDoubleClicked(const QModelIndex &index);
    void tableViewBmDbClicked(const QModelIndex &index);
    void comboBoxBmPlaylistsIndexChanged(const int &index);
    void checkBoxBmBreakToggled(const bool &checked);
    void buttonBmStopClicked();
    void buttonBmNextClicked();
    void buttonBmCrossfadeClicked();
    void searchBreakMusic();
    void buttonBmPauseClicked(const bool &checked);
    void actionDisplayMetadataToggled(const bool &arg1);
    void actionDisplayFilenamesToggled(const bool &arg1);
    void actionPlaylistNewTriggered();
    void actionPlaylistImportTriggered();
    void actionPlaylistCreateFromFolderTriggered();
    void startBreakPlaylistImport(BreakPlaylistImportRequest request);
    void actionPlaylistExportTriggered();
    void actionPlaylistDeleteTriggered();
    void actionAboutTriggered();
    void pushButtonMplxLeftToggled(const bool &checked);
    void pushButtonMplxBothToggled(const bool &checked);
    void pushButtonMplxRightToggled(const bool &checked);
    void lineEditSearchTextChanged(const QString &arg1);
    void setMultiPlayed();
    void setMultiUnplayed();
    void spinBoxTempoValueChanged(const int &arg1);
    static void audioError(const QString &msg);
    void autosizeRotationCols();
    static void songDropNoSingerSel();
    void newVersionAvailable(const QString &version, const QUrl &releasePage, bool preview);
    void filesDroppedOnQueue(const QList<QUrl> &urls, const int &singerId, const int &position);
    void appFontChanged(const QFont &font);
    void tabWidgetCurrentChanged(const int &index);
    void bmDatabaseAboutToUpdate();
    void removeBreakPlaylistRows(const QModelIndexList &indexes);
    void moveSelectedBreakPlaylistRows(int beforeRow);
    void sliderBmPositionPressed();
    void sliderBmPositionReleased();
    void addSound();
    void stopSfxPlayback();
    static void showAlert(const QString &title, const QString &message);
    void updateRotationDuration();
    void rotationSelectionChanged();
    void lineEditBmSearchChanged(const QString &arg1);
    void btnRotTopClicked();
    void btnRotUpClicked();
    void btnRotDownClicked();
    void btnRotBottomClicked();
    void btnQTopClicked();
    void btnQUpClicked();
    void btnQDownClicked();
    void btnQBottomClicked();
    void btnPlTopClicked();
    void btnPlUpClicked();
    void btnPlDownClicked();
    void btnPlBottomClicked();
    void btnBmPlRandomizeClicked();
    void actionNowPlayingTriggered(const bool &checked);
    void actionVideoSmallTriggered();
    void actionVideoMediumTriggered();
    void actionVideoLargeTriggered();
    void actionKaraokeTorture();
    void actionKAndBTorture();
    void actionBurnIn();
    void actionPreviewBurnIn();
    void actionCdgDecodeTorture();
    void writeGstPipelineDiagramToDisk();
    void comboBoxSearchTypeIndexChanged(int index);
    static void actionDocumentation();
    void shortcutsUpdated();
    void tableViewBmPlaylistContextMenu(const QPoint &pos);
    void treatAllSingersAsRegsChanged(bool enabled);
    void buttonHistoryPlayClicked();
    void buttonHistoryToQueueClicked();
    void tableViewHistoryDoubleClicked(const QModelIndex &index);
    void tableViewHistoryContextMenu(const QPoint &pos);
    void actionBreakMusicTorture();
    void actionBurnInEosJump();
    void showAddSingerDialog();


protected:
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void tableViewQueueSelChanged();
    void tableViewPlaylistSelectionChanged();

    void autosizeKaraokeDbCols() const;
};


#endif // MAINWINDOW_H
