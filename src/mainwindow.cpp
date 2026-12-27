#include <qglobal.h>
#include "okjversion.h"
#include "mainwindow.h"
#include "nightendtimecontrol.h"
#include "dlgregularhistory.h"
#include "historyview.h"
#include "ui_mainwindow.h"
#include <QMessageBox>
#include <QProgressDialog>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QStyle>
#include <limits>
#include <QElapsedTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <QFutureWatcher>
#include <QFrame>
#include <QMenu>
#include <QInputDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QImageReader>
#include <QDesktopServices>
#include <QHeaderView>
#include <QTableView>
#include <QToolButton>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QTableWidget>
#include <QMediaDevices>
#include <QVBoxLayout>
#include <algorithm>
#include "mzarchive.h"
#include "mediapreparation.h"
#include "dlgeditsong.h"
#include "songedit.h"
#include "databasecleanup.h"
#include "librarynormalizationscan.h"
#include "librarytab.h"
#include "analyticstab.h"
#include "soundsgrid.h"
#include "src/models/tableviewtooltipfilter.h"
#include "dbupdater.h"
#include "okjutil.h"
#include <algorithm>
#include <memory>
#include "dlgaddsong.h"
#include <taglib.h>
#include <zip.h>
#include <gst/gst.h>
#include "okjtypes.h"

#ifdef OPENKJ_HAVE_TRACK_KEY
#include "dlgtrackkey.h"
#endif

#ifdef _MSC_VER
#define NOMINMAX
#include <Windows.h>
#include <timeapi.h>
#endif

namespace {
QString mediaControlIconDirectory(const QWidget &button)
{
    const auto &palette = button.palette();
    const bool lightIcons = palette.color(QPalette::Active, QPalette::ButtonText).lightness() >
                            palette.color(QPalette::Active, QPalette::Button).lightness();
    return lightIcons ? QStringLiteral(":/theme/Icons/okjbreeze-dark/actions/22/")
                      : QStringLiteral(":/theme/Icons/okjbreeze/actions/22/");
}
}

void MainWindow::updateIcons() {
    QString thm = (m_settings.theme() == 1) ? ":/theme/Icons/okjbreeze-dark/" : ":/theme/Icons/okjbreeze/";
    ui->buttonClearRotation->setIcon(QIcon(thm + "actions/22/edit-clear-all.svg"));
    ui->buttonAddSinger->setIcon(QIcon(thm + "actions/22/list-add-user.svg"));
    ui->buttonRegulars->setIcon(QIcon(thm + "actions/22/user-others.svg"));
    ui->buttonPausedSingers->setIcon(QIcon(thm + "actions/22/user-others-paused.svg"));
    ui->btnRotTop->setIcon(QIcon(thm + "actions/22/go-top.svg"));
    ui->btnRotUp->setIcon(QIcon(thm + "actions/22/go-up.svg"));
    ui->btnRotBottom->setIcon(QIcon(thm + "actions/22/go-bottom.svg"));
    ui->btnRotDown->setIcon(QIcon(thm + "actions/22/go-down.svg"));
    m_libraryTab->setCompanyPriorityIcons(ui->btnRotTop->icon(), ui->btnRotUp->icon(), ui->btnRotDown->icon(),
                                        QIcon(thm + "actions/22/view-refresh.svg"));
    ui->buttonClearQueue->setIcon(QIcon(thm + "actions/22/edit-clear-all.svg"));
    ui->btnQTop->setIcon(QIcon(thm + "actions/22/go-top.svg"));
    ui->btnQUp->setIcon(QIcon(thm + "actions/22/go-up.svg"));
    ui->btnQBottom->setIcon(QIcon(thm + "actions/22/go-bottom.svg"));
    ui->btnQDown->setIcon(QIcon(thm + "actions/22/go-down.svg"));
    ui->buttonPause->setIcon(QIcon(thm + "actions/22/media-playback-pause.svg"));
    ui->buttonStop->setIcon(QIcon(thm + "actions/22/media-playback-stop.svg"));
    const QPixmap volumeIcon(thm + "actions/16/player-volume.svg");
    ui->labelVolume->setPixmap(volumeIcon);
    ui->labelVolumeBm->setPixmap(volumeIcon);
    ui->labelQuickBmVolume->setPixmap(volumeIcon);
    ui->labelSfxVolume->setPixmap(volumeIcon);
    ui->pushButtonTempoDn->setIcon(QIcon(thm + "actions/22/downindicator.svg"));
    ui->pushButtonTempoUp->setIcon(QIcon(thm + "actions/22/upindicator.svg"));
    ui->pushButtonKeyDn->setIcon(QIcon(thm + "actions/22/downindicator.svg"));
    ui->pushButtonKeyUp->setIcon(QIcon(thm + "actions/22/upindicator.svg"));
    ui->btnSfxStop->setIcon(QIcon(mediaControlIconDirectory(*ui->btnSfxStop) + "media-playback-stop.svg"));
    const auto bmIcons = mediaControlIconDirectory(*ui->buttonBmPause);
    ui->buttonBmPause->setIcon(QIcon(bmIcons + "media-playback-pause.svg"));
    ui->buttonBmStop->setIcon(QIcon(bmIcons + "media-playback-stop.svg"));
    ui->buttonBmNext->setIcon(QIcon(bmIcons + "media-skip-forward.svg"));
    ui->buttonBmCrossfade->setIcon(QIcon(bmIcons + "media-playback-crossfade.svg"));
    ui->buttonQuickBmStop->setIcon(ui->buttonBmStop->icon());
    ui->buttonQuickBmNext->setIcon(ui->buttonBmNext->icon());
    ui->buttonQuickBmCrossfade->setIcon(ui->buttonBmCrossfade->icon());
    ui->btnPlTop->setIcon(QIcon(thm + "actions/22/go-top.svg"));
    ui->btnPlUp->setIcon(QIcon(thm + "actions/22/go-up.svg"));
    ui->btnPlBottom->setIcon(QIcon(thm + "actions/22/go-bottom.svg"));
    ui->btnPlDown->setIcon(QIcon(thm + "actions/22/go-down.svg"));
    ui->buttonBmSearch->setIcon(QIcon(thm + "actions/22/edit-find.svg"));

    requestsDialog->updateIcons();
    treatAllSingersAsRegsChanged(m_settings.treatAllSingersAsRegs());
}

void MainWindow::setupShortcuts() {

    m_scutKSelectNextSinger.setKey(m_settings.loadShortcutKeySequence("kSelectNextSinger"));
    m_scutKSelectNextSinger.setContext(Qt::ApplicationShortcut);
    connect(&m_scutKSelectNextSinger, &QShortcut::activated, [&]() {
        const auto nextSinger = m_rotModel.nextSinger();
        if (!nextSinger.isValid()) {
            QMessageBox::information(this, "Unable to select next",
                                     "Sorry, no unsung karaoke songs are currently in any singer's queue");
            return;
        }
        ui->tableViewRotation->clearSelection();
        ui->tableViewRotation->selectRow(nextSinger.position);
    });

    m_scutKPlayNextUnsung.setKey(m_settings.loadShortcutKeySequence("kPlayNextUnsung"));
    m_scutKPlayNextUnsung.setContext(Qt::ApplicationShortcut);
    connect(&m_scutKPlayNextUnsung, &QShortcut::activated, this, [this] {
        const auto singer = m_rotModel.nextSinger();
        if (!singer.isValid()) {
            QMessageBox::information(this, tr("Unable to play next"),
                                     tr("Sorry, no unsung karaoke songs are currently in any singer's queue"));
            return;
        }
        requestRotationSong(singer, InterruptionWarning::PlayingOrPaused, true);
    });

    m_scutAddSinger.setKey(m_settings.loadShortcutKeySequence("addSinger"));
    m_scutAddSinger.setContext(Qt::ApplicationShortcut);
    connect(&m_scutAddSinger, &QShortcut::activated, this, &MainWindow::showAddSingerDialog);

    m_scutBFfwd.setKey(m_settings.loadShortcutKeySequence("bFfwd"));
    m_scutBFfwd.setContext(Qt::ApplicationShortcut);
    connect(&m_scutBFfwd, &QShortcut::activated, [&]() {
        auto mediaState = m_mediaBackendBm.state();
        if (mediaState == MediaBackend::PlayingState || mediaState == MediaBackend::PausedState) {
            auto curPos = m_mediaBackendBm.position();
            auto duration = m_mediaBackendBm.duration();
            if (curPos + 5000 < duration)
                m_mediaBackendBm.setPosition(curPos + 5000);
        }
    });

    m_scutBPause.setKey(m_settings.loadShortcutKeySequence("bPause"));
    m_scutBPause.setContext(Qt::ApplicationShortcut);
    connect(&m_scutBPause, &QShortcut::activated, [&]() {
        if (m_mediaBackendBm.outputRecoveryPending())
            return;
        auto mediaState = m_mediaBackendBm.state();
        if (mediaState == MediaBackend::PlayingState) {
            m_mediaBackendBm.pause();
            ui->buttonBmPause->setChecked(true);
        } else if (mediaState == MediaBackend::PausedState) {
            m_mediaBackendBm.play();
            ui->buttonBmPause->setChecked(false);
        }
    });

    m_scutBRestartSong.setKey(m_settings.loadShortcutKeySequence("bRestartSong"));
    m_scutBRestartSong.setContext(Qt::ApplicationShortcut);
    connect(&m_scutBRestartSong, &QShortcut::activated, [&]() {
        auto mediaState = m_mediaBackendBm.state();
        if (mediaState == MediaBackend::PlayingState || mediaState == MediaBackend::PausedState) {
            m_mediaBackendBm.setPosition(0);
        }
    });

    m_scutBNextTrack.setKey(m_settings.loadShortcutKeySequence("bNextTrack"));
    m_scutBNextTrack.setContext(Qt::ApplicationShortcut);
    connect(&m_scutBNextTrack, &QShortcut::activated, this, &MainWindow::buttonBmNextClicked);

    m_scutBCrossfade.setKey(m_settings.loadShortcutKeySequence("bCrossfade"));
    m_scutBCrossfade.setContext(Qt::ApplicationShortcut);
    connect(&m_scutBCrossfade, &QShortcut::activated, this, &MainWindow::buttonBmCrossfadeClicked);

    m_scutBRwnd.setKey(m_settings.loadShortcutKeySequence("bRwnd"));
    m_scutBRwnd.setContext(Qt::ApplicationShortcut);
    connect(&m_scutBRwnd, &QShortcut::activated, [&]() {
        auto mediaState = m_mediaBackendBm.state();
        if (mediaState == MediaBackend::PlayingState || mediaState == MediaBackend::PausedState) {
            auto curPos = m_mediaBackendBm.position();
            if (curPos - 5000 > 0)
                m_mediaBackendBm.setPosition(curPos - 5000);
            else
                m_mediaBackendBm.setPosition(0);
        }
    });

    m_scutBStop.setKey(m_settings.loadShortcutKeySequence("bStop"));
    m_scutBStop.setContext(Qt::ApplicationShortcut);
    connect(&m_scutBStop, &QShortcut::activated, [&]() {
        m_mediaBackendBm.stop();
    });

    m_scutBVolDn.setKey(m_settings.loadShortcutKeySequence("bVolDn"));
    m_scutBVolDn.setContext(Qt::ApplicationShortcut);
    connect(&m_scutBVolDn, &QShortcut::activated, this, [this] {
        ui->sliderBmVolume->setValue(ui->sliderBmVolume->value() - 1);
    });

    m_scutBVolMute.setKey(m_settings.loadShortcutKeySequence("bVolMute"));
    m_scutBVolMute.setContext(Qt::ApplicationShortcut);
    connect(&m_scutBVolMute, &QShortcut::activated, [&]() {
        m_mediaBackendBm.setMuted(!m_mediaBackendBm.isMuted());
    });

    m_scutBVolUp.setKey(m_settings.loadShortcutKeySequence("bVolUp"));
    m_scutBVolUp.setContext(Qt::ApplicationShortcut);
    connect(&m_scutBVolUp, &QShortcut::activated, this, [this] {
        ui->sliderBmVolume->setValue(ui->sliderBmVolume->value() + 1);
    });

    m_scutJumpToSearch.setKey(m_settings.loadShortcutKeySequence("jumpToSearch"));
    m_scutJumpToSearch.setContext(Qt::ApplicationShortcut);
    connect(&m_scutJumpToSearch, &QShortcut::activated, [&]() {
        activateWindow();
        if (!hasFocus() && !ui->lineEdit->hasFocus())
            setFocus();
        if (ui->lineEdit->hasFocus())
            ui->lineEdit->clear();
        else
            ui->lineEdit->setFocus();
    });

    m_scutKFfwd.setKey(m_settings.loadShortcutKeySequence("kFfwd"));
    m_scutKFfwd.setContext(Qt::ApplicationShortcut);
    connect(&m_scutKFfwd, &QShortcut::activated, [&]() {
        if (auto state = m_mediaBackendKar.state(); state == MediaBackend::PlayingState ||
                                                    state == MediaBackend::PausedState) {
            if (auto curPos = m_mediaBackendKar.position(); curPos + 5000 < m_mediaBackendKar.duration())
                m_mediaBackendKar.setPosition(curPos + 5000);
        }
    });

    m_scutKPause.setKey(m_settings.loadShortcutKeySequence("kPause"));
    m_scutKPause.setContext(Qt::ApplicationShortcut);
    connect(&m_scutKPause, &QShortcut::activated, this, &MainWindow::buttonPauseClicked);

    m_scutKRestartSong.setKey(m_settings.loadShortcutKeySequence("kRestartSong"));
    m_scutKRestartSong.setContext(Qt::ApplicationShortcut);
    connect(&m_scutKRestartSong, &QShortcut::activated, [&]() {
        if (auto state = m_mediaBackendKar.state(); state == MediaBackend::PlayingState ||
                                                    state == MediaBackend::PausedState)
            m_mediaBackendKar.setPosition(0);
    });

    m_scutKRwnd.setKey(m_settings.loadShortcutKeySequence("kRwnd"));
    m_scutKRwnd.setContext(Qt::ApplicationShortcut);
    connect(&m_scutKRwnd, &QShortcut::activated, [&]() {
        if (auto state = m_mediaBackendKar.state(); state == MediaBackend::PlayingState ||
                                                    state == MediaBackend::PausedState) {

            if (auto curPos = m_mediaBackendKar.position(); curPos - 5000 > 0)
                m_mediaBackendKar.setPosition(curPos - 5000);
            else
                m_mediaBackendKar.setPosition(0);
        }
    });

    m_scutKStop.setKey(m_settings.loadShortcutKeySequence("kStop"));
    m_scutKStop.setContext(Qt::ApplicationShortcut);
    connect(&m_scutKStop, &QShortcut::activated, this, &MainWindow::stopKaraokePlayback);

    m_scutKVolDn.setKey(m_settings.loadShortcutKeySequence("kVolDn"));
    m_scutKVolDn.setContext(Qt::ApplicationShortcut);
    connect(&m_scutKVolDn, &QShortcut::activated, [&]() {
        int curVol = m_mediaBackendKar.getVolume();
        if (curVol > 0)
            m_mediaBackendKar.setVolume(curVol - 1);
    });

    m_scutKVolMute.setKey(m_settings.loadShortcutKeySequence("kVolMute"));
    m_scutKVolMute.setContext(Qt::ApplicationShortcut);
    connect(&m_scutKVolMute, &QShortcut::activated, [&]() {
        m_mediaBackendKar.setMuted(!m_mediaBackendKar.isMuted());
    });

    m_scutKVolUp.setKey(m_settings.loadShortcutKeySequence("kVolUp"));
    m_scutKVolUp.setContext(Qt::ApplicationShortcut);
    connect(&m_scutKVolUp, &QShortcut::activated, [&]() {
        if (int curVol = m_mediaBackendKar.getVolume(); curVol < 100)
            m_mediaBackendKar.setVolume(curVol + 1);
    });

    m_scutLoadRegularSinger.setKey(m_settings.loadShortcutKeySequence("loadRegularSinger"));
    m_scutLoadRegularSinger.setContext(Qt::ApplicationShortcut);
    connect(&m_scutLoadRegularSinger, &QShortcut::activated, &m_dlgRegularSingers,
            &DlgRegularSingers::toggleVisibility);

    m_scutShowPausedSingers.setKey(m_settings.loadShortcutKeySequence("showPausedSingers"));
    m_scutShowPausedSingers.setContext(Qt::ApplicationShortcut);
    connect(&m_scutShowPausedSingers, &QShortcut::activated, this, &MainWindow::showPausedSingers);

    m_scutToggleSingerWindow.setKey(m_settings.loadShortcutKeySequence("toggleSingerWindow"));
    m_scutToggleSingerWindow.setContext(Qt::ApplicationShortcut);
    connect(&m_scutToggleSingerWindow, &QShortcut::activated, [&]() {
        cdgWindow->setVisible(!cdgWindow->isVisible());
    });

    m_scutToggleRotationDisplay.setKey(m_settings.loadShortcutKeySequence("toggleRotationDisplay"));
    m_scutToggleRotationDisplay.setContext(Qt::ApplicationShortcut);
    connect(&m_scutToggleRotationDisplay, &QShortcut::activated, this, [this] {
        m_rotationDisplay->setDisplayVisible(!m_rotationDisplay->isVisible());
    });

    m_scutRequests.setKey(m_settings.loadShortcutKeySequence("showIncomingRequests"));
    m_scutRequests.setContext(Qt::ApplicationShortcut);
    connect(&m_scutRequests, &QShortcut::activated, requestsDialog.get(), &DlgRequests::show);

    m_scutDeleteSinger.setParent(ui->tableViewRotation);
    m_scutDeleteSinger.setKey(QKeySequence::Delete);
    m_scutDeleteSinger.setContext(Qt::WidgetShortcut);
    connect(&m_scutDeleteSinger, &QShortcut::activated, [&]() {
        auto indexes = ui->tableViewRotation->selectionModel()->selectedRows(0);
        std::vector<int> singerIds;
        std::for_each(indexes.begin(), indexes.end(), [&](auto index) {
            singerIds.emplace_back(index.data(Qt::UserRole).toInt());
        });
        if (singerIds.empty())
            return;
        if (m_settings.showSingerRemovalWarning()) {
            QMessageBox msgBox(this);
            auto *cb = new QCheckBox("Show this warning in the future");
            cb->setChecked(m_settings.showSingerRemovalWarning());
            msgBox.setIcon(QMessageBox::Warning);
            if (singerIds.size() == 1) {
                msgBox.setText("Are you sure you want to remove this singer?");
                msgBox.setInformativeText(
                        "Unless this singer is a tracked regular, you will be unable retrieve any queue data for this singer once they are deleted.");
            } else {
                msgBox.setText("Are you sure you want to remove these singers?");
                msgBox.setInformativeText(
                        "Unless these singers are tracked regulars, you will be unable retrieve any queue data for them once they are deleted.");
            }
            QPushButton *yesButton = msgBox.addButton(QMessageBox::Yes);
            msgBox.addButton(QMessageBox::Cancel);
            msgBox.setCheckBox(cb);
            connect(cb, &QCheckBox::toggled, &m_settings, &Settings::setShowSingerRemovalWarning);
            msgBox.exec();
            if (msgBox.clickedButton() != yesButton) {
                return;
            }
        }

        m_qModel.loadSinger(-1);
        std::for_each(singerIds.begin(), singerIds.end(), [&](auto singerId) {
            if (m_rotModel.currentSinger() == singerId) {
                m_rotModel.setCurrentSinger(-1);
                m_rotDelegate.setCurrentSinger(-1);
            }
            m_rotModel.singerDelete(singerId);
        });
        ui->tableViewRotation->clearSelection();
        ui->tableViewQueue->clearSelection();
    });

    m_scutDeleteSong.setParent(ui->tableViewQueue);
    m_scutDeleteSong.setKey(QKeySequence::Delete);
    m_scutDeleteSong.setContext(Qt::WidgetShortcut);
    connect(&m_scutDeleteSong, &QShortcut::activated, [&]() {
        auto indexes = ui->tableViewQueue->selectionModel()->selectedRows(0);
        bool containsUnplayed{false};
        std::vector<int> songIds;
        std::for_each(indexes.begin(), indexes.end(), [&](auto index) {
            songIds.emplace_back(index.data().toInt());
            if (!m_qModel.getPlayed(index.data().toInt()))
                containsUnplayed = true;
        });
        if ((m_settings.showQueueRemovalWarning()) && containsUnplayed) {
            QMessageBox msgBox(this);
            auto *cb = new QCheckBox("Show this warning in the future");
            cb->setChecked(m_settings.showQueueRemovalWarning());
            msgBox.setIcon(QMessageBox::Warning);
            msgBox.setText("Removing un-played song from queue");
            msgBox.setInformativeText("This song has not been played yet, are you sure you want to remove it?");
            QPushButton *yesButton = msgBox.addButton(QMessageBox::Yes);
            msgBox.addButton(QMessageBox::Cancel);
            msgBox.setCheckBox(cb);
            connect(cb, &QCheckBox::toggled, &m_settings, &Settings::setShowQueueRemovalWarning);
            msgBox.exec();
            if (msgBox.clickedButton() != yesButton)
                return;
        }
        std::for_each(songIds.begin(), songIds.end(), [&](auto songId) {
            m_qModel.remove(songId);
        });
    });

    m_scutDeletePlSong.setParent(ui->tableViewBmPlaylist);
    m_scutDeletePlSong.setKey(QKeySequence::Delete);
    m_scutDeletePlSong.setContext(Qt::WidgetShortcut);
    connect(&m_scutDeletePlSong, &QShortcut::activated, this, [this] {
        removeBreakPlaylistRows(ui->tableViewBmPlaylist->selectionModel()->selectedRows());
    });

}

void MainWindow::shortcutsUpdated() {
    m_scutKSelectNextSinger.setKey(m_settings.loadShortcutKeySequence("kSelectNextSinger"));
    m_scutKPlayNextUnsung.setKey(m_settings.loadShortcutKeySequence("kPlayNextUnsung"));
    m_scutAddSinger.setKey(m_settings.loadShortcutKeySequence("addSinger"));
    m_scutBFfwd.setKey(m_settings.loadShortcutKeySequence("bFfwd"));
    m_scutBPause.setKey(m_settings.loadShortcutKeySequence("bPause"));
    m_scutBRestartSong.setKey(m_settings.loadShortcutKeySequence("bRestartSong"));
    m_scutBNextTrack.setKey(m_settings.loadShortcutKeySequence("bNextTrack"));
    m_scutBCrossfade.setKey(m_settings.loadShortcutKeySequence("bCrossfade"));
    m_scutBRwnd.setKey(m_settings.loadShortcutKeySequence("bRwnd"));
    m_scutBStop.setKey(m_settings.loadShortcutKeySequence("bStop"));
    m_scutBVolDn.setKey(m_settings.loadShortcutKeySequence("bVolDn"));
    m_scutBVolMute.setKey(m_settings.loadShortcutKeySequence("bVolMute"));
    m_scutBVolUp.setKey(m_settings.loadShortcutKeySequence("bVolUp"));
    m_scutJumpToSearch.setKey(m_settings.loadShortcutKeySequence("jumpToSearch"));
    m_scutKFfwd.setKey(m_settings.loadShortcutKeySequence("kFfwd"));
    m_scutKPause.setKey(m_settings.loadShortcutKeySequence("kPause"));
    m_scutKRestartSong.setKey(m_settings.loadShortcutKeySequence("kRestartSong"));
    m_scutKRwnd.setKey(m_settings.loadShortcutKeySequence("kRwnd"));
    m_scutKStop.setKey(m_settings.loadShortcutKeySequence("kStop"));
    m_scutKVolDn.setKey(m_settings.loadShortcutKeySequence("kVolDn"));
    m_scutKVolMute.setKey(m_settings.loadShortcutKeySequence("kVolMute"));
    m_scutKVolUp.setKey(m_settings.loadShortcutKeySequence("kVolUp"));
    m_scutLoadRegularSinger.setKey(m_settings.loadShortcutKeySequence("loadRegularSinger"));
    m_scutShowPausedSingers.setKey(m_settings.loadShortcutKeySequence("showPausedSingers"));
    m_scutRequests.setKey(m_settings.loadShortcutKeySequence("showIncomingRequests"));
    m_scutToggleSingerWindow.setKey(m_settings.loadShortcutKeySequence("toggleSingerWindow"));
    m_scutToggleRotationDisplay.setKey(m_settings.loadShortcutKeySequence("toggleRotationDisplay"));
}

void MainWindow::treatAllSingersAsRegsChanged(bool enabled) {
    m_rotModel.setTreatAllSingersAsRegulars(enabled);
    if (enabled) {
        ui->tableViewRotation->hideColumn(TableModelRotation::COL_REGULAR);
        if (ui->tabWidgetQueue->count() == 1)
            ui->tabWidgetQueue->addTab(m_historyTabWidget, "History");
    } else {
        ui->tableViewRotation->showColumn(TableModelRotation::COL_REGULAR);
        int curSelSingerId{-1};
        if (ui->tableViewRotation->selectionModel()->selectedRows().count() > 1) {
            curSelSingerId = ui->tableViewRotation->selectionModel()->selectedRows(0).at(
                    TableModelRotation::COL_ID).data(Qt::UserRole).toInt();
        }
        if (!m_rotModel.getSinger(curSelSingerId).regular && ui->tabWidgetQueue->count() == 2)
            ui->tabWidgetQueue->removeTab(1);
    }
    autosizeRotationCols();
}

MainWindow::MainWindow(const QSqlDatabase &database, QWidget *parent) :
        QMainWindow(parent),
        ui(new Ui::MainWindow),
        m_database(database),
        rng(std::mt19937_64(std::chrono::system_clock::now().time_since_epoch().count())){
    m_logger = spdlog::get("logger");
#ifdef _MSC_VER
    timeBeginPeriod(1);
#endif
    ui->setupUi(this);
    m_libraryTab = new LibraryTab(m_database, m_settings, ui->tabWidget);
    ui->tabWidget->addTab(m_libraryTab, tr("Library"));
    m_analyticsTab = new AnalyticsTab(m_database, ui->tabWidget);
    ui->tabWidget->addTab(m_analyticsTab, tr("Analytics"));
    const auto resetAnalyticsGap = [this] {
        m_analyticsTrackPlaying = false;
        m_analyticsPreviousEndedAt = {};
        m_analyticsGapTimer.invalidate();
    };
    connect(m_analyticsTab, &AnalyticsTab::activityCleared, this, resetAnalyticsGap);
    connect(m_analyticsTab, &AnalyticsTab::trackingActiveChanged, this, [this, resetAnalyticsGap](bool active) {
        resetAnalyticsGap();
        if (active)
            m_analyticsCheckpoint.start();
        else
            m_analyticsCheckpoint.stop();
    });
    const auto applyCompanyPriority = [this] {
        m_karaokeSongsModel.setCompanyPriority(m_libraryTab->companySortEnabled(), m_libraryTab->companyPriority());
    };
    connect(m_libraryTab, &LibraryTab::companyPriorityChanged, this, applyCompanyPriority);
    connect(m_libraryTab, &LibraryTab::trackChanged, this, &MainWindow::refreshLibrarySong);
    connect(m_libraryTab, &LibraryTab::trashRequested, this, &MainWindow::moveLibraryTrackToTrash);
    applyCompanyPriority();
    setMouseTracking(true);
    m_normalizationPool.setMaxThreadCount(1);
    m_normalizationPool.setThreadPriority(QThread::LowPriority);
    m_songShop = std::make_unique<SongShop>(this);
    m_lazyDurationUpdater = std::make_unique<LazyDurationUpdateController>(this);
    connectDurationScanStatus();
    m_timerLazyDurationStart.setSingleShot(true);
    m_timerLazyDurationStart.setInterval(50);
    connect(&m_timerLazyDurationStart, &QTimer::timeout, this, &MainWindow::restartLazyDurationScan);
    // Connect before starting the asynchronous initial library load.
    connect(&m_karaokeSongsModel, &TableModelKaraokeSongs::libraryLoadStarted, this, [this] {
        m_libraryLoadFailed = false;
        updateDatabaseStatus();
        ui->labelLibraryLoading->setText(tr("Loading song library…"));
        ui->labelLibraryLoading->show();
        m_timerLazyDurationStart.stop();
        m_lazyDurationUpdater->stopWork();
        stopLibraryNormalization();
    });
    connect(&m_karaokeSongsModel, &TableModelKaraokeSongs::libraryLoadFinished, this, [this](bool success) {
        if (m_shuttingDown)
            return;
        m_libraryLoadFailed = !success;
        updateDatabaseStatus();
        ui->labelLibraryLoading->setVisible(!success || m_karaokeSongsModel.isLoading());
        if (!success)
            ui->labelLibraryLoading->setText(tr("Could not load song library. See the log for details."));
        if (success) {
            m_libraryTab->invalidate();
            if (m_historyRefreshPending) {
                // The path lookup must see the new library before History exposes the relink.
                m_historyRefreshPending = false;
                m_historySongsModel.refresh();
            } else {
                const int rows = m_historySongsModel.rowCount({});
                if (rows > 0)
                    emit m_historySongsModel.dataChanged(m_historySongsModel.index(0, 0),
                        m_historySongsModel.index(rows - 1, m_historySongsModel.columnCount({}) - 1),
                        {Qt::ForegroundRole, Qt::ToolTipRole});
            }
            restartLazyDurationScan();
        }
    });
    ui->tableViewBmPlaylist->setMouseTracking(true);
    m_historyTabWidget = ui->tabWidgetQueue->widget(1);
    ui->actionShow_Debug_Log->setChecked(m_settings.logShow());
#ifdef Q_OS_WIN
    ui->sliderBmPosition->setMaximumHeight(12);
    ui->sliderBmVolume->setMaximumWidth(12);
    ui->sliderProgress->setMaximumHeight(12);
#endif
    initDatabaseWorker();
    ui->videoPreviewBm->hide();
    ui->pushButtonKeyDn->setEnabled(false);
    ui->pushButtonKeyUp->setEnabled(false);
    ui->pushButtonTempoDn->setEnabled(false);
    ui->pushButtonTempoUp->setEnabled(false);
    m_karaokeSongsModel.loadData();
    m_rotModel.refreshVenueTags();
    m_rotModel.loadData();
    ui->comboBoxHistoryDblClick->addItems(QStringList{"Adds to queue", "Plays song"});
    ui->tabWidgetQueue->setCurrentIndex(0);
    okj::configureHistoryTable(ui->tableViewHistory, &m_historySongsModel);
    ui->comboBoxSearchType->addItems({QString("All"), QString("Artist"), QString("Title")});
    ui->tableViewDB->hideColumn(TableModelKaraokeSongs::COL_ID);
    ui->tableViewDB->hideColumn(TableModelKaraokeSongs::COL_FILENAME);
    ui->tableViewRotation->setModel(&m_rotModel);
    ui->tableViewRotation->setItemDelegate(&m_rotDelegate);
    ui->tableViewRotation->hideColumn(TableModelRotation::COL_ADDTS);
    ui->tableViewRotation->hideColumn(TableModelRotation::COL_POSITION);
    if (m_settings.treatAllSingersAsRegs())
        ui->tableViewRotation->hideColumn(TableModelRotation::COL_REGULAR);
    if (m_settings.rotationShowNextSong()) {
        ui->tableViewRotation->horizontalHeader()->setSectionResizeMode(TableModelRotation::COL_NAME,
                                                                        QHeaderView::Interactive);
        ui->tableViewRotation->horizontalHeader()->setSectionResizeMode(TableModelRotation::COL_NEXT_SONG,
                                                                        QHeaderView::Stretch);
    } else {
        ui->tableViewRotation->horizontalHeader()->setSectionResizeMode(TableModelRotation::COL_NAME,
                                                                        QHeaderView::Stretch);
        ui->tableViewRotation->hideColumn(TableModelRotation::COL_NEXT_SONG);
    }
    ui->tableViewRotation->horizontalHeader()->setSectionResizeMode(TableModelRotation::COL_ID,
                                                                    QHeaderView::ResizeToContents);
    ui->tableViewRotation->horizontalHeader()->setSectionResizeMode(TableModelRotation::COL_DELETE,
                                                                    QHeaderView::ResizeToContents);
    ui->tableViewRotation->horizontalHeader()->setSectionResizeMode(TableModelRotation::COL_REGULAR,
                                                                    QHeaderView::ResizeToContents);
    auto *rotationHeader = ui->tableViewRotation->horizontalHeader();
    rotationHeader->setSectionResizeMode(TableModelRotation::COL_PAUSE, QHeaderView::ResizeToContents);
    // Keep Delete's column number so saved widths still apply to the same columns.
    rotationHeader->moveSection(rotationHeader->visualIndex(TableModelRotation::COL_PAUSE),
                                rotationHeader->visualIndex(TableModelRotation::COL_DELETE));
    ui->tableViewQueue->setModel(&m_qModel);
    ui->tableViewQueue->setItemDelegate(&m_qDelegate);
    ui->tableViewQueue->viewport()->installEventFilter(new TableViewToolTipFilter(ui->tableViewQueue));
    ui->labelNoSinger->setVisible(true);
    ui->tabWidgetQueue->setVisible(false);
    dbDialog = std::make_unique<DlgDatabase>(m_karaokeSongsModel, this);
    dlgKeyChange = std::make_unique<DlgKeyChange>(&m_qModel, this);
    requestsDialog = std::make_unique<DlgRequests>(m_rotModel, m_songbookApi);
    requestsDialog->setModal(false);
    dlgSongShop = std::make_unique<DlgSongShop>(m_songShop);
    dlgSongShop->setModal(false);
    ui->tableViewDB->setModel(&m_karaokeSongsModel);
    ui->tableViewDB->sortByColumn(TableModelKaraokeSongs::COL_SONGID, Qt::AscendingOrder);
    ui->tableViewDB->viewport()->installEventFilter(new TableViewToolTipFilter(ui->tableViewDB));
    if (!MediaBackend::canPitchShift()) {
        ui->spinBoxKey->hide();
        ui->lblKey->hide();
        ui->tableViewQueue->hideColumn(7);
    }
    if (!MediaBackend::canChangeTempo()) {
        ui->spinBoxTempo->hide();
        ui->lblTempo->hide();
    }
    ui->videoPreview->setFillOnPaint(true);
    cdgWindow = std::make_unique<DlgCdg>(m_mediaBackendKar, m_mediaBackendBm, nullptr, Qt::Window);
    m_rotationDisplay = std::make_unique<RotationDisplay>(m_rotModel);
    auto *nightEndTime = new NightEndTimeControl({}, ui->rotgroupBox_2);
    ui->verticalLayout_14->insertWidget(ui->verticalLayout_14->indexOf(ui->frame_9), nightEndTime);
    connect(nightEndTime, &NightEndTimeControl::endTimeChanged,
            &m_rotModel, &TableModelRotation::setNightEndTime);
    ui->tableViewDB->hideColumn(TableModelKaraokeSongs::COL_ID);
    ui->tableViewDB->hideColumn(TableModelKaraokeSongs::COL_FILENAME);
    ui->tableViewQueue->hideColumn(TableModelQueueSongs::COL_ID);
    ui->tableViewQueue->hideColumn(TableModelQueueSongs::COL_DBSONGID);
    if (!MediaBackend::canPitchShift()) {
        ui->tableViewQueue->hideColumn(TableModelQueueSongs::COL_KEY);
    }
    m_rotModel.setHeaderData(0, Qt::Horizontal, "");
    m_rotModel.setHeaderData(1, Qt::Horizontal, "Singer");
    m_rotModel.setHeaderData(3, Qt::Horizontal, "");
    m_rotModel.setHeaderData(4, Qt::Horizontal, "");
    m_logger->info("{} Adding singer count to status bar", m_loggingPrefix);
    ui->statusBar->setContentsMargins(12, 0, 12, 0);
    ui->statusBar->addWidget(&m_labelSingerCount);
    ui->statusBar->addWidget(&m_labelRotationDuration);
    ui->statusBar->addWidget(&m_labelAutoplayStatus);
    ui->statusBar->addWidget(&m_labelNormalizationStatus);
    m_labelNormalizationStatus.setToolTip(tr("Karaoke audio normalization. Change this in Settings > Audio > Karaoke."));
    updateNormalizationStatus(m_settings.normalizeKaraokeAudio());
    ui->statusBar->addPermanentWidget(&m_labelDatabaseStage);
    m_labelDatabaseStage.hide();
    ui->statusBar->addPermanentWidget(&m_labelDatabaseStatus);
    m_tableModelPlaylists = std::make_unique<QSqlTableModel>(this, m_database);
    m_tableModelPlaylists->setTable("bmplaylists");
    m_tableModelPlaylists->sort(2, Qt::AscendingOrder);
    bmDbDialog = std::make_unique<BmDbDialog>(this);
    ui->comboBoxBmPlaylists->setModel(m_tableModelPlaylists.get());
    ui->comboBoxBmPlaylists->setModelColumn(1);
    if (m_tableModelPlaylists->rowCount() == 0) {
        bmAddPlaylist("Default");
        ui->comboBoxBmPlaylists->setCurrentIndex(0);
    }
    ui->tableViewBmDb->setModel(&m_tableModelBreakSongs);
    m_tableModelBreakSongs.loadDatabase();
    ui->tableViewBmDb->viewport()->installEventFilter(new TableViewToolTipFilter(ui->tableViewBmDb));
    ui->tableViewBmPlaylist->setModel(&m_tableModelPlaylistSongs);
    ui->tableViewBmPlaylist->viewport()->installEventFilter(new TableViewToolTipFilter(ui->tableViewBmPlaylist));
    ui->tableViewBmPlaylist->setItemDelegate(&m_itemDelegatePlSongs);
    ui->tableViewBmDb->setColumnHidden(TableModelBreakSongs::COL_ID, true);
    ui->tableViewBmPlaylist->setColumnHidden(TableModelPlaylistSongs::COL_POSITION, true);
    m_updateChecker = std::make_unique<UpdateChecker>(this);
    m_timerButtonFlash.start(1000);
    m_logger->info("{} Initial UI setup complete", m_loggingPrefix);
    appFontChanged(m_settings.applicationFont());
    QTimer::singleShot(500, this, [this]() {
        autosizeViews();
        autosizeBmViews();
        // Keep the final startup sizing pass from overwriting host-saved widths.
        m_settings.restoreColumnWidths(ui->tableViewDB);
        m_settings.restoreColumnWidths(ui->tableViewQueue);
        m_settings.restoreColumnWidths(ui->tableViewHistory);
    });
    m_dlgRegularSingers.regularsChanged();
    m_dlgRegularSingers.setModal(false);
    updateRotationDuration();
    // The duration scan starts after the asynchronous library load finishes.
    ui->labelVolume->setPixmap(QIcon::fromTheme("player-volume").pixmap(QSize(22, 22)));
    ui->labelVolumeBm->setPixmap(QIcon::fromTheme("player-volume").pixmap(QSize(22, 22)));
    updateIcons();

    // Keep the extra view registered even when hidden, so enabling it during
    // a pause shows the retained frame without changing the playback sink.
    std::vector<QWidget *> videoWidgets{cdgWindow->getVideoDisplay(), ui->videoPreview,
                                       m_rotationDisplay->videoDisplay()};
    m_mediaBackendBm.setVideoOutputWidgets({cdgWindow->getVideoDisplayBm(), ui->videoPreviewBm});
    m_mediaBackendKar.setVideoOutputWidgets(videoWidgets);
    audioRecorder.setMusicPad(m_mediaBackendKar.recordingMusicPad());
    m_settings.setStartupOk(true);
    m_mediaBackendBm.stop(true);

    setupSoundsPanel();
    loadSettings();
    setupShortcuts();
    setupConnections();
    updateAutoplayStatus();
    updateDatabaseStatus();
    m_timerSlowUiUpdate.start(10000);
}

void MainWindow::loadSettings() {
    if (m_settings.theme() != 0) {
        ui->pushButtonIncomingRequests->setStyleSheet("");
        update();
    }
    ui->sliderBmVolume->setValue(m_settings.bmVolume());
    m_mediaBackendBm.setVolume(m_settings.bmVolume());
    ui->sliderVolume->setValue(m_settings.audioVolume());
    m_mediaBackendKar.setVolume(m_settings.audioVolume());
    m_logger->debug("{} Initial volumes - K: {} - BM {}", m_loggingPrefix, m_settings.audioVolume(), m_settings.bmVolume());
    ui->comboBoxHistoryDblClick->setCurrentIndex(m_settings.historyDblClickAction());
    if (m_settings.rotationShowNextSong())
        m_settings.restoreColumnWidths(ui->tableViewRotation);
    m_settings.restoreWindowState(cdgWindow.get());
    m_mediaBackendKar.setUseFader(m_settings.audioUseFader());
    m_mediaBackendKar.setUseSilenceDetection(m_settings.audioDetectSilence());
    m_mediaBackendBm.setUseFader(m_settings.audioUseFaderBm());
    m_mediaBackendBm.setBreakMusicCrossfadeSeconds(m_settings.breakMusicCrossfadeSeconds());
    m_settings.restoreWindowState(requestsDialog.get());
    m_settings.restoreWindowState(dbDialog.get());
    m_settings.applyMainWindowDefaults(this, ui->splitter_3, ui->splitter);
    m_settings.restoreSplitterState(ui->splitter);
    m_settings.restoreSplitterState(ui->splitter_2);
    m_settings.restoreSplitterState(ui->splitterBm);
    m_settings.restoreWindowState(dlgSongShop.get());
    m_bmCurrentPlaylist = m_settings.bmPlaylistIndex();
    ui->comboBoxBmPlaylists->setCurrentIndex(m_settings.bmPlaylistIndex());
    ui->actionDisplay_Filenames->setChecked(m_settings.bmShowFilenames());
    ui->actionDisplay_Metadata->setChecked(m_settings.bmShowMetadata());
    actionDisplayFilenamesToggled(m_settings.bmShowFilenames());
    actionDisplayMetadataToggled(m_settings.bmShowMetadata());
    m_settings.restoreSplitterState(ui->splitterBm);
    m_settings.restoreSplitterState(ui->splitter_3);
    if (m_settings.mplxMode() == Multiplex_Normal)
        pushButtonMplxBothToggled(true);
    else if (m_settings.mplxMode() == Multiplex_LeftChannel)
        pushButtonMplxLeftToggled(true);
    else if (m_settings.mplxMode() == Multiplex_RightChannel)
        pushButtonMplxRightToggled(true);
    ui->actionAutoplay_mode->setChecked(m_settings.karaokeAutoAdvance());
    m_mediaBackendKar.setEqBypass(m_settings.eqKBypass());
    m_mediaBackendBm.setEqBypass(m_settings.eqBBypass());
    for (int band = 0; band < 10; band++) {
        m_mediaBackendKar.setEqLevel(band, m_settings.getEqKLevel(band));
        m_mediaBackendBm.setEqLevel(band, m_settings.getEqBLevel(band));
    }
    ui->pushButtonIncomingRequests->setVisible(m_settings.requestServerEnabled());
    ui->btnToggleCdgWindow->setChecked(m_settings.showCdgWindow());
    ui->labelTitle->setScrollOnOverflow(true);
    ui->labelArtist->setScrollOnOverflow(true);
    setKaraokeNowPlaying(false);
    ui->nowPlayingCaption->setVisible(m_settings.showMainWindowNowPlaying());
    m_rotModel.setCurrentSinger(m_settings.currentRotationPosition());
    m_rotDelegate.setCurrentSinger(m_settings.currentRotationPosition());
    updateMainWindowVideoPreview(m_settings.showMainWindowVideo());
    ui->actionNow_Playing->setChecked(m_settings.showMainWindowNowPlaying());
    ui->actionVideo_Output_2->setChecked(m_settings.showMainWindowVideo());
    ui->actionMultiplex_Controls->setChecked(m_settings.showMplxControls());
    ui->widgetMplxControls->setVisible(m_settings.showMplxControls());
    ui->menuTesting->menuAction()->setVisible(m_settings.testingEnabled());
    switch (m_settings.mainWindowVideoSize()) {
        case Settings::Small:
            actionVideoSmallTriggered();
            break;
        case Settings::Medium:
            actionVideoMediumTriggered();
            break;
        case Settings::Large:
            actionVideoLargeTriggered();
            break;
    }
    comboBoxBmPlaylistsIndexChanged(m_settings.bmPlaylistIndex());
    QTimer::singleShot(250, this, [this]() {
        m_settings.restoreWindowState(this);
        m_initialUiSetupDone = true;
        rotationDataChanged();
    });
    if (m_settings.bmAutoStart()) {
        QTimer::singleShot(1000, this, [this]() {
            if (m_shuttingDown || m_mediaBackendBm.outputRecoveryPending())
                return;
            if (m_tableModelPlaylistSongs.rowCount() > 0)
            {
                m_tableModelPlaylistSongs.setCurrentPosition(0);
                auto plSong = m_tableModelPlaylistSongs.getCurrentSong();
                if (plSong.has_value()) {
                    if (QFile::exists(plSong->get().path)) {
                        m_mediaBackendBm.setMedia(plSong->get().path);
                        m_mediaBackendBm.play();
                        m_mediaBackendBm.setVolume(ui->sliderBmVolume->value());
                    } else {
                        QMessageBox::warning(this, tr("Break music autostart failure"),
                                             tr("Break music is set to autostart but the first song in the current playlist was not found.\n\nAborting playback."),
                                             QMessageBox::Ok);
                    }
                }
            }
        });
    }
    // Without this, QAction items aren't getting set properly on program startup.  Not sure why, but it must be
    // something to do with it needing to be set after the window is finished building.
    QTimer::singleShot(250, this, [this] () {
        appFontChanged(m_settings.applicationFont());
        m_settings.restoreColumnWidths(ui->tableViewDB);
        m_settings.restoreColumnWidths(ui->tableViewQueue);
    });
}

void MainWindow::setupAudioOutputRecovery()
{
    auto *devices = new QMediaDevices(this);
    connect(devices, &QMediaDevices::audioOutputsChanged, this, [this] {
        if (m_shuttingDown)
            return;
        for (auto *player : {&m_mediaBackendKar, &m_mediaBackendBm, &m_mediaBackendSfx})
            player->audioOutputsChanged();
        if (m_soundOutputProbe || ui->comboBoxSfxOutput->count() > 0)
            refreshSoundOutputs();
    });

    // Keep both warnings above the host's tabs if a shared mixer disappears.
    // Each player stays paused independently until the host acts.
    ui->horizontalLayout_19->setDirection(QBoxLayout::TopToBottom);
    for (auto *player : {&m_mediaBackendKar, &m_mediaBackendBm}) {
        const bool karaoke = player == &m_mediaBackendKar;
        const auto role = karaoke ? tr("Karaoke") : tr("Break Music");
        auto *banner = new QFrame(ui->centralWidget);
        banner->setObjectName(karaoke ? "karaokeOutputRecovery" : "breakMusicOutputRecovery");
        banner->setFrameShape(QFrame::StyledPanel);
        banner->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
        auto *row = new QHBoxLayout(banner);
        row->setContentsMargins(10, 6, 10, 6);
        auto *icon = new QLabel(banner);
        icon->setPixmap(style()->standardIcon(QStyle::SP_MessageBoxWarning).pixmap(28, 28));
        row->addWidget(icon);
        auto *message = new QVBoxLayout;
        message->setSpacing(2);
        auto *title = new QLabel(banner);
        auto bold = title->font();
        bold.setBold(true);
        title->setFont(bold);
        title->setTextFormat(Qt::PlainText);
        message->addWidget(title);
        auto *details = new QLabel(banner);
        details->setTextFormat(Qt::PlainText);
        details->setWordWrap(true);
        message->addWidget(details);
        row->addLayout(message, 1);
        auto *choose = new QPushButton(tr("Choose Output…"), banner);
        auto *retry = new QPushButton(banner);
        auto *stop = new QPushButton(tr("Stop"), banner);
        choose->setAccessibleName(tr("Choose %1 output").arg(role));
        stop->setAccessibleName(tr("Stop %1").arg(role));
        row->addWidget(choose);
        row->addWidget(retry);
        row->addWidget(stop);
        ui->horizontalLayout_19->insertWidget(karaoke ? 0 : 1, banner);
        banner->hide();

        const auto updateRetry = [this, karaoke, retry, role] {
            const auto device = karaoke ? m_settings.audioOutputDevice() : m_settings.effectiveAudioOutputDeviceBm();
            const auto name = retry->fontMetrics().elidedText(device, Qt::ElideMiddle, 180);
            retry->setText(device.isEmpty() ? tr("Retry") : tr("Retry %1").arg(name).replace(u'&', QStringLiteral("&&")));
            retry->setToolTip(device.isEmpty() ? tr("Select an output first.") : tr("Retry output %1").arg(device));
            retry->setAccessibleName(tr("Retry %1 output %2").arg(role, device));
            retry->setEnabled(!device.isEmpty());
        };
        connect(this, &MainWindow::audioOutputSelectionChanged, banner, updateRetry);
        connect(choose, &QPushButton::clicked, this, [this, player] { openSettings(player); });
        connect(retry, &QPushButton::clicked, this, [player, retry] {
            if (player->outputRecoveryPending()) {
                retry->setEnabled(false);
                player->retryAudioOutput();
            }
        });
        connect(stop, &QPushButton::clicked, this, [this, karaoke] {
            if (karaoke)
                stopKaraokePlayback();
            else
                buttonBmStopClicked();
        });
        const auto setPending = [this, karaoke, banner](bool pending) {
            if (m_shuttingDown)
                return;
            banner->setVisible(pending);
            if (karaoke) {
                ui->buttonPause->setEnabled(!pending);
                ui->sliderProgress->setEnabled(!pending);
                // Tempo changes also schedule a seek. Keep the saved position
                // stable until the retry completes, including for paused songs.
                ui->pushButtonTempoDn->setEnabled(!pending && m_karaokePlaybackActive);
                ui->pushButtonTempoUp->setEnabled(!pending && m_karaokePlaybackActive);
                m_sliderPositionPressed = false;
            } else {
                ui->sliderBmPosition->setEnabled(!pending);
                m_sliderBmPositionPressed = false;
                updateBreakMusicControls();
            }
        };
        connect(player, &MediaBackend::audioOutputLost, this,
                [this, player, karaoke, role, title, details, updateRetry, setPending]
                (const QString &device, const QString &reason) {
            if (m_shuttingDown || !player->outputRecoveryPending())
                return;
            m_timerTest.stop();
            if (karaoke) {
                // A timed intro may still have Break Music audible at this point.
                m_mediaBackendBm.setSuppressedForKaraoke(true, false);
                m_timerKaraokeAA.stop();
                updateAutoplayStatus();
                cdgWindow->showAlert(false);
            }
            title->setText(tr("%1 paused at %2").arg(role, MediaBackend::msToMMSS(player->position())));
            details->setText(device.isEmpty() ? reason : tr("%1 — %2").arg(device, reason));
            updateRetry();
            setPending(true);
        });
        connect(player, &MediaBackend::audioOutputRestored, this, [setPending] { setPending(false); });
        connect(player, &MediaBackend::stateChanged, this, [banner, setPending](MediaBackend::State state) {
            if (state == MediaBackend::StoppedState && !banner->isHidden())
                setPending(false);
        });
    }
}

void MainWindow::setupConnections() {
    setupAudioOutputRecovery();
    connect(m_libraryTab, &LibraryTab::manageSourcesRequested, dbDialog.get(), &DlgDatabase::showNormal);
    connect(ui->btnToggleRotationWindow, &QPushButton::toggled,
            m_rotationDisplay.get(), &RotationDisplay::setDisplayVisible);
    connect(m_rotationDisplay.get(), &RotationDisplay::visibilityChanged, this, [this](bool visible) {
        const QSignalBlocker blocker(ui->btnToggleRotationWindow);
        ui->btnToggleRotationWindow->setChecked(visible);
    });
    m_rotationDisplay->setDisplayVisible(m_settings.rotationDisplayVisible());
    connect(cdgWindow.get(), &DlgCdg::visibilityChanged, ui->btnToggleCdgWindow, &QPushButton::setChecked);
    connect(ui->comboBoxHistoryDblClick, QOverload<int>::of(&QComboBox::currentIndexChanged), &m_settings,
            &Settings::setHistoryDblClickAction);
    connect(&m_rotModel, &TableModelRotation::songDroppedOnSinger, this, &MainWindow::songDroppedOnSinger);
    connect(dbDialog.get(), &DlgDatabase::databaseUpdateComplete, this, [this] {
        m_historyRefreshPending = true;
        databaseUpdated();
    });
    connect(dbDialog.get(), &DlgDatabase::queueMediaChanged, this, [this] {
        if (m_qModel.getSingerId() >= 0)
            m_qModel.loadSinger(m_qModel.getSingerId());
        m_rotModel.loadData();
    });
    connect(dbDialog.get(), &DlgDatabase::songChanged, this, [this](int id) {
        refreshLibrarySong(id);
        m_libraryTab->invalidate();
    });
    connect(dbDialog.get(), &DlgDatabase::databaseSongAdded, &m_karaokeSongsModel, &TableModelKaraokeSongs::loadData);
    connect(dbDialog.get(), &DlgDatabase::databaseSongAdded, requestsDialog.get(), &DlgRequests::databaseSongAdded);
    connect(dbDialog.get(), &DlgDatabase::databaseCleared, this, &MainWindow::databaseCleared);
    connect(&m_mediaBackendKar, &MediaBackend::volumeChanged, ui->sliderVolume, &QSlider::setValue);
    connect(&m_mediaBackendKar, &MediaBackend::positionChanged, this, &MainWindow::karaokeMediaBackend_positionChanged);
    connect(&m_mediaBackendKar, &MediaBackend::karaokeIntroFadeDue, this, [this] {
        m_mediaBackendBm.setSuppressedForKaraoke(true, true);
    });
    connect(&m_mediaBackendKar, &MediaBackend::durationChanged, this, &MainWindow::karaokeMediaBackend_durationChanged);
    connect(&m_mediaBackendKar, &MediaBackend::stateChanged, this, &MainWindow::karaokeMediaBackend_stateChanged);
    connect(&m_mediaBackendKar, &MediaBackend::stopCompleted, this, [this] {
        if (m_shuttingDown)
            return;
        if (!m_pendingKaraokePlayback) {
            if (!m_mediaPreparationCancelled && !m_startingKaraokePlayback) {
                setNormalizationKaraokeBusy(false);
                restoreBreakMusicVolume();
            }
            return;
        }
        if (m_karaokeStopReady)
            return;
        m_karaokeStopReady = true;
        QMetaObject::invokeMethod(this, &MainWindow::continueKaraokePlayback, Qt::QueuedConnection);
    });
    connect(&m_mediaBackendKar, &MediaBackend::hasActiveVideoChanged, [&](const bool &isActive) {
        m_kHasActiveVideo = isActive;
        hasActiveVideoChanged();
    });
    connect(&m_mediaBackendKar, &MediaBackend::pitchChanged, ui->spinBoxKey, &QSpinBox::setValue);
    connect(&m_mediaBackendKar, &MediaBackend::audioError, this, [this](const QString &message) {
        if (m_shuttingDown)
            return;
        const bool preparing = bool(m_mediaPreparationCancelled);
        cancelMediaPreparation();
        if (discardKaraokeStart() || preparing) {
            setNormalizationKaraokeBusy(false);
            restoreBreakMusicVolume();
        }
        audioRecorder.stop();
        // Finish dispatching the backend error before showing a modal dialog.
        QMetaObject::invokeMethod(this, [this, message] {
            if (!m_shuttingDown)
                audioError(message);
        }, Qt::QueuedConnection);
    });
    connect(&audioRecorder, &AudioRecorder::recordingError, this, [this](const QString &message) {
        if (!m_shuttingDown)
            ui->statusBar->showMessage(tr("Recording failed: %1").arg(message), 15000);
    });
    connect(&m_mediaBackendKar, &MediaBackend::silenceDetected, this, &MainWindow::silenceDetectedKar);
    connect(&m_mediaBackendBm, &MediaBackend::audioError, this, [this](const QString &message) {
        if (!m_shuttingDown)
            audioError(message);
    }, Qt::QueuedConnection);
    connect(&m_mediaBackendBm, &MediaBackend::crossfadeRequested, this, [this](qint64 durationMs) {
        if (m_shuttingDown || ui->checkBoxBmBreak->isChecked())
            return;
        startNextBmCrossfade(durationMs);
    });
    connect(&m_mediaBackendBm, &MediaBackend::hasActiveVideoChanged, [&](const bool &isActive) {
        m_bmHasActiveVideo = isActive;
        hasActiveVideoChanged();
    });
    connect(&m_rotModel, &TableModelRotation::rotationModified, this, &MainWindow::rotationDataChanged, Qt::QueuedConnection);
    connect(m_songShop.get(), &SongShop::karaokeSongDownloaded, dbDialog.get(), &DlgDatabase::singleSongAdd);
    connect(ui->pushButtonTempoDn, &QPushButton::clicked, ui->spinBoxTempo, &QSpinBox::stepDown);
    connect(ui->pushButtonTempoUp, &QPushButton::clicked, ui->spinBoxTempo, &QSpinBox::stepUp);
    connect(ui->pushButtonKeyDn, &QPushButton::clicked, ui->spinBoxKey, &QSpinBox::stepDown);
    connect(ui->pushButtonKeyUp, &QPushButton::clicked, ui->spinBoxKey, &QSpinBox::stepUp);
    connect(requestsDialog.get(), &DlgRequests::queueRequest, m_dbWorker, &DatabaseWorker::queueSongbookRequest);
    connect(m_dbWorker, &DatabaseWorker::songbookRequestSaved, this, [this](quint64, bool committed, int singerId) {
        if (committed && singerId >= 0 && singerId == m_qModel.getSingerId())
            m_qModel.loadSinger(singerId);
    });
    connect(m_dbWorker, &DatabaseWorker::songbookRequestSaved, requestsDialog.get(), &DlgRequests::requestSaved);
    connect(&m_mediaBackendBm, &MediaBackend::stateChanged, this, &MainWindow::bmMediaStateChanged);
    connect(&m_mediaBackendBm, &MediaBackend::positionChanged, this, &MainWindow::bmMediaPositionChanged);
    connect(&m_mediaBackendBm, &MediaBackend::durationChanged, this, &MainWindow::bmMediaDurationChanged);
    connect(&m_mediaBackendBm, &MediaBackend::volumeChanged, ui->sliderBmVolume, &QSlider::setValue);
    connect(bmDbDialog.get(), &BmDbDialog::bmDbUpdated, this, &MainWindow::bmDbUpdated);
    connect(bmDbDialog.get(), &BmDbDialog::bmDbCleared, this, &MainWindow::bmDbCleared);
    connect(bmDbDialog.get(), &BmDbDialog::bmDbAboutToUpdate, this, &MainWindow::bmDatabaseAboutToUpdate);
    connect(&m_timerKaraokeAA, &QTimer::timeout, this, &MainWindow::karaokeAATimerTimeout);
    connect(ui->actionAutoplay_mode, &QAction::toggled, this, [this](bool enabled) {
        m_settings.setKaraokeAutoAdvance(enabled);
        if (!enabled) {
            m_timerKaraokeAA.stop();
            updateAutoplayStatus();
            cdgWindow->showAlert(false);
        }
        updateAutoplayStatus();
    });


    connect(ui->lineEdit, &CustomLineEdit::escapePressed, ui->lineEdit, &CustomLineEdit::clear);
    connect(ui->lineEditBmSearch, &CustomLineEdit::escapePressed, ui->lineEditBmSearch, &CustomLineEdit::clear);
    connect(&m_qModel, &TableModelQueueSongs::songDroppedWithoutSinger, this, &MainWindow::songDropNoSingerSel);
    connect(ui->splitter_3, &QSplitter::splitterMoved, [&]() { autosizeViews(); });
    connect(ui->splitterBm, &QSplitter::splitterMoved, [&]() { autosizeBmViews(); });
    connect(m_updateChecker.get(), &UpdateChecker::newVersionAvailable, this, &MainWindow::newVersionAvailable);
    m_updateChecker->checkForUpdates();
    connect(&m_timerButtonFlash, &QTimer::timeout, this, &MainWindow::timerButtonFlashTimeout);
    connect(&m_timerButtonFlash, &QTimer::timeout, this, &MainWindow::updateAutoplayStatus);
    connect(&m_timerButtonFlash, &QTimer::timeout, this, &MainWindow::updateDatabaseStatus);

    connect(ui->actionSong_Shop, &QAction::triggered, [&]() { show(); });
    connect(&m_qModel, &TableModelQueueSongs::filesDroppedOnSinger, this, &MainWindow::filesDroppedOnQueue);
    connect(&m_tableModelPlaylistSongs, &TableModelPlaylistSongs::playlistEdited, this, [this] {
        checkBoxBmBreakToggled(ui->checkBoxBmBreak->isChecked());
    });
    connect(&m_tableModelPlaylistSongs, &TableModelPlaylistSongs::playlistSaveFailed, this, [this](const QString &error) {
        auto *notice = new QMessageBox(QMessageBox::Warning, tr("Playlist edit failed"), error, QMessageBox::Ok, this);
        notice->setTextFormat(Qt::PlainText);
        notice->setAttribute(Qt::WA_DeleteOnClose);
        notice->open();
    });
    connect(&m_songbookApi, &OKJSongbookAPI::alertRecieved, this, &MainWindow::showAlert);
    connect(&m_dlgRegularSingers.historySingersModel(), &TableModelHistorySingers::historySingersModified, [&]() {
        m_historySongsModel.refresh();
    });
    connect(&m_dlgRegularSingers.historySingersModel(), &TableModelHistorySingers::venueTagsChanged,
            &m_rotModel, &TableModelRotation::refreshVenueTags);
    connect(&m_dlgRegularSingers.historySingersModel(), &TableModelHistorySingers::historySingersModified,
            &m_rotModel, &TableModelRotation::refreshVenueTags);
    connect(&m_dlgRegularSingers, &DlgRegularSingers::viewHistoryRequested, this,
            [this](int singerId, const QString &name) {
        for (auto *dialog : m_dlgRegularSingers.findChildren<DlgRegularHistory *>()) {
            if (dialog->singerId() != singerId || !dialog->isVisible())
                continue;
            dialog->reloadHistory(name);
            if (dialog->isMinimized())
                dialog->showNormal();
            dialog->raise();
            dialog->activateWindow();
            return;
        }
        auto *dialog = new DlgRegularHistory(singerId, name, m_karaokeSongsModel, &m_dlgRegularSingers);
        dialog->show();
    });
    connect(&m_dlgRegularSingers, &DlgRegularSingers::rotationSingerRenamed, this,
            [this](int singerId, const QString &name) {
        if (m_qModel.getSingerId() == singerId) {
            ui->lineEditHistorySearch->clear();
            m_historySongsModel.loadSinger(name);
        }
    });
    connect(&m_qModel, &TableModelQueueSongs::queueModified, &m_dlgRegularSingers, &DlgRegularSingers::regularsChanged);
    connect(&m_qModel, &TableModelQueueSongs::queueModified, m_analyticsTab, &AnalyticsTab::refreshRotationReadiness);
    connect(&m_timerSlowUiUpdate, &QTimer::timeout, this, &MainWindow::updateRotationDuration);
    connect(&m_qModel, &TableModelQueueSongs::queueModified, [&]() {
        updateRotationDuration();
        m_rotModel.layoutChanged();
    });
    auto *rotationSelection = ui->tableViewRotation->selectionModel();
    connect(rotationSelection, &QItemSelectionModel::selectionChanged, this, &MainWindow::rotationSelectionChanged);
    connect(rotationSelection, &QItemSelectionModel::currentChanged, this,
            [this, rotationSelection](const QModelIndex &current) {
        // Restoring focus can move Qt's current index without selecting a singer.
        if (rotationSelection->isSelected(current))
            rotationSelectionChanged();
    });
    connect(&m_rotModel, &QAbstractItemModel::modelReset, this, &MainWindow::rotationSelectionChanged);
    connect(ui->tableViewQueue->selectionModel(), &QItemSelectionModel::selectionChanged, this, &MainWindow::tableViewQueueSelChanged);
    connect(ui->tableViewBmPlaylist->selectionModel(), &QItemSelectionModel::selectionChanged, this, &MainWindow::tableViewPlaylistSelectionChanged);
    connect(&m_tableModelPlaylistSongs, &TableModelPlaylistSongs::playingPlSongIdChanged, &m_itemDelegatePlSongs,
            &ItemDelegatePlaylistSongs::setPlayingPlSongId);
    connect(&m_qModel, &TableModelQueueSongs::qSongsMoved, [&](auto startRow, auto startCol, auto endRow, auto endCol) {
        auto topLeft = ui->tableViewQueue->model()->index(startRow, startCol);
        auto bottomRight = ui->tableViewQueue->model()->index(endRow, endCol);
        ui->tableViewQueue->clearSelection();
        ui->tableViewQueue->selectionModel()->select(QItemSelection(topLeft, bottomRight), QItemSelectionModel::Select);
    });
    connect(&m_rotModel, &TableModelRotation::singersMoved,
            [&](auto startRow, auto startCol, auto endRow, auto endCol) {
        if (startRow == endRow) {
            ui->tableViewRotation->clearSelection();
            ui->tableViewRotation->selectRow(startRow);
            return;
        }
        auto topLeft = ui->tableViewRotation->model()->index(startRow, startCol);
        auto bottomRight = ui->tableViewRotation->model()->index(endRow, endCol);
        ui->tableViewRotation->clearSelection();
        ui->tableViewRotation->selectionModel()->select(QItemSelection(topLeft, bottomRight),
                                                        QItemSelectionModel::Select);
    });
    connect(ui->buttonStop, &QPushButton::clicked, this, &MainWindow::buttonStopClicked);
    connect(ui->buttonPause, &QPushButton::clicked, this, &MainWindow::buttonPauseClicked);
    connect(ui->lineEdit, &QLineEdit::returnPressed, this, &MainWindow::search);
    connect(ui->lineEditBmSearch, &QLineEdit::returnPressed, this, &MainWindow::searchBreakMusic);
    connect(ui->tableViewDB, &QTableView::doubleClicked, this, &MainWindow::tableViewDbDoubleClicked);
    connect(ui->buttonAddSinger, &QPushButton::clicked, this, &MainWindow::showAddSingerDialog);
    connect(ui->tableViewRotation, &QTableView::doubleClicked, this, &MainWindow::tableViewRotationDoubleClicked);
    connect(ui->tableViewRotation, &QTableView::clicked, this, &MainWindow::tableViewRotationClicked);
    connect(ui->tableViewQueue, &QTableView::doubleClicked, this, &MainWindow::tableViewQueueDoubleClicked);
    connect(ui->tableViewQueue, &QTableView::clicked, this, &MainWindow::tableViewQueueClicked);
    connect(ui->tableViewBmPlaylist, &QTableView::clicked, this, &MainWindow::tableViewBmPlaylistClicked);
    connect(ui->tableViewBmPlaylist, &QTableView::doubleClicked, this, &MainWindow::tableViewBmPlaylistDoubleClicked);
    connect(ui->tableViewBmDb, &QTableView::doubleClicked, this, &MainWindow::tableViewBmDbDoubleClicked);
    connect(ui->tableViewBmDb, &QTableView::clicked, this, &MainWindow::tableViewBmDbClicked);
    connect(ui->actionManage_DB, &QAction::triggered, dbDialog.get(), &DlgDatabase::showNormal);
    connect(ui->actionManage_Karaoke_DB, &QAction::triggered, dbDialog.get(), &DlgDatabase::showNormal);
    connect(ui->actionExport_Regulars, &QAction::triggered, this, &MainWindow::actionExportRegularsTriggered);
    connect(ui->actionImport_Regulars, &QAction::triggered, this, &MainWindow::actionImportRegularsTriggered);
    connect(ui->actionSettings, &QAction::triggered, this, &MainWindow::actionSettingsTriggered);
    connect(ui->actionRegulars, &QAction::triggered, &m_dlgRegularSingers, &DlgRegularSingers::showNormal);
    connect(ui->actionIncoming_Requests, &QAction::triggered, requestsDialog.get(), &DlgRequests::show);
    connect(ui->pushButton, &QPushButton::clicked, this, &MainWindow::search);
    connect(ui->lineEdit, &QLineEdit::textEdited, this, [this](const QString &text) {
        if (text.isEmpty()) {
            if (!m_settings.progressiveSearchEnabled())
                search();
            ui->lineEdit->setFocus();
        }
    });
    connect(ui->buttonClearRotation, &QPushButton::clicked, this, &MainWindow::clearRotation);
    connect(ui->buttonClearQueue, &QPushButton::clicked, this, &MainWindow::clearSingerQueue);
    connect(ui->spinBoxKey, qOverload<int>(&QSpinBox::valueChanged), this, &MainWindow::spinBoxKeyValueChanged);
    connect(ui->buttonRegulars, &QPushButton::clicked, &m_dlgRegularSingers, &DlgRegularSingers::toggleVisibility);
    connect(ui->buttonPausedSingers, &QPushButton::clicked, this, &MainWindow::showPausedSingers);
    connect(ui->tableViewDB, &QTableView::customContextMenuRequested, this,
            &MainWindow::tableViewDBContextMenuRequested);
    connect(ui->tableViewQueue, &QTableView::customContextMenuRequested, this,
            &MainWindow::tableViewQueueContextMenuRequested);
    connect(ui->tableViewRotation, &QTableView::customContextMenuRequested, this,
            &MainWindow::tableViewRotationContextMenuRequested);
    connect(ui->sliderProgress, &QSlider::sliderPressed, this, &MainWindow::sliderProgressPressed);
    connect(ui->sliderProgress, &QSlider::sliderReleased, this, &MainWindow::sliderProgressReleased);
    connect(ui->actionManage_Break_DB, &QAction::triggered, bmDbDialog.get(), &BmDbDialog::show);
    connect(ui->comboBoxBmPlaylists, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &MainWindow::comboBoxBmPlaylistsIndexChanged);
    connect(ui->checkBoxBmBreak, &QCheckBox::toggled, this, &MainWindow::checkBoxBmBreakToggled);
    connect(ui->buttonBmStop, &QPushButton::clicked, this, &MainWindow::buttonBmStopClicked);
    connect(ui->buttonBmNext, &QPushButton::clicked, this, &MainWindow::buttonBmNextClicked);
    connect(ui->buttonBmCrossfade, &QPushButton::clicked, this, &MainWindow::buttonBmCrossfadeClicked);
    connect(ui->buttonBmPause, &QPushButton::clicked, this, &MainWindow::buttonBmPauseClicked);
    connect(ui->actionDisplay_Filenames, &QAction::toggled, this, &MainWindow::actionDisplayFilenamesToggled);
    connect(ui->actionDisplay_Metadata, &QAction::toggled, this, &MainWindow::actionDisplayMetadataToggled);
    connect(ui->actionPlaylistNew, &QAction::triggered, this, &MainWindow::actionPlaylistNewTriggered);
    connect(ui->actionPlaylistImport, &QAction::triggered, this, &MainWindow::actionPlaylistImportTriggered);
    connect(ui->actionPlaylistCreateFromFolder, &QAction::triggered,
            this, &MainWindow::actionPlaylistCreateFromFolderTriggered);
    connect(ui->actionPlaylistExport, &QAction::triggered, this, &MainWindow::actionPlaylistExportTriggered);
    connect(ui->actionPlaylistDelete, &QAction::triggered, this, &MainWindow::actionPlaylistDeleteTriggered);
    connect(ui->buttonBmSearch, &QPushButton::clicked, this, &MainWindow::searchBreakMusic);
    connect(ui->actionAbout, &QAction::triggered, this, &MainWindow::actionAboutTriggered);
    connect(ui->pushButtonMplxBoth, &QPushButton::toggled, this, &MainWindow::pushButtonMplxBothToggled);
    connect(ui->pushButtonMplxLeft, &QPushButton::toggled, this, &MainWindow::pushButtonMplxLeftToggled);
    connect(ui->pushButtonMplxRight, &QPushButton::toggled, this, &MainWindow::pushButtonMplxRightToggled);
    connect(ui->lineEdit, &QLineEdit::textChanged, this, &MainWindow::lineEditSearchTextChanged);
    connect(ui->spinBoxTempo, qOverload<int>(&QSpinBox::valueChanged), this, &MainWindow::spinBoxTempoValueChanged);
    connect(ui->actionSongbook_Generator, &QAction::triggered, [&] () {
        auto dlgBookCreator = findChild<DlgBookCreator *>(QString(), Qt::FindDirectChildrenOnly);
        if (dlgBookCreator == nullptr) {
            dlgBookCreator = new DlgBookCreator(this);
            connect(dlgBookCreator, &DlgBookCreator::finished, dlgBookCreator, &DlgBookCreator::deleteLater);
            dlgBookCreator->show();
        }
        else
            dlgBookCreator->raise();
    });
    auto *eqPanel = new DlgEq(ui->cdgGroupBox);
    eqPanel->setObjectName("equalizerPanel");
    eqPanel->setFrequencyLabelsVisible(m_settings.mainWindowVideoSize() != Settings::Small);
    ui->verticalLayout_10->insertWidget(
        ui->verticalLayout_10->indexOf(ui->breakMusicQuickPanel), eqPanel);
    connect(eqPanel, &DlgEq::bmEqBypassChanged, &m_mediaBackendBm, &MediaBackend::setEqBypass);
    connect(eqPanel, &DlgEq::karEqBypassChanged, &m_mediaBackendKar, &MediaBackend::setEqBypass);
    connect(eqPanel, &DlgEq::bmEqLevelChanged, &m_mediaBackendBm, &MediaBackend::setEqLevel);
    connect(eqPanel, &DlgEq::karEqLevelChanged, &m_mediaBackendKar, &MediaBackend::setEqLevel);

    connect(ui->buttonEqualizer, &QToolButton::toggled, this, [this, eqPanel](bool expanded) {
        eqPanel->setVisible(expanded);
        ui->buttonEqualizer->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        m_settings.setEqPanelExpanded(expanded);
    });
    const bool eqExpanded = m_settings.eqPanelExpanded();
    eqPanel->setVisible(eqExpanded);
    ui->buttonEqualizer->setChecked(eqExpanded);
    setupBreakMusicPanel();
    connect(ui->pushButtonIncomingRequests, &QPushButton::clicked, requestsDialog.get(), &DlgRequests::show);
    connect(ui->pushButtonShop, &QPushButton::clicked, dlgSongShop.get(), &DlgSongShop::show);
    connect(ui->actionSong_Shop, &QAction::triggered, dlgSongShop.get(), &DlgSongShop::show);
    connect(ui->tabWidget, &QTabWidget::currentChanged, this, &MainWindow::tabWidgetCurrentChanged);
    connect(ui->sliderBmPosition, &QSlider::sliderPressed, this, &MainWindow::sliderBmPositionPressed);
    connect(ui->sliderBmPosition, &QSlider::sliderReleased, this, &MainWindow::sliderBmPositionReleased);
    connect(ui->lineEditBmSearch, &QLineEdit::textChanged, this, &MainWindow::lineEditBmSearchChanged);
    connect(ui->btnRotUp, &QPushButton::clicked, this, &MainWindow::btnRotUpClicked);
    connect(ui->btnRotTop, &QPushButton::clicked, this, &MainWindow::btnRotTopClicked);
    connect(ui->btnRotDown, &QPushButton::clicked, this, &MainWindow::btnRotDownClicked);
    connect(ui->btnRotBottom, &QPushButton::clicked, this, &MainWindow::btnRotBottomClicked);
    connect(ui->btnQUp, &QPushButton::clicked, this, &MainWindow::btnQUpClicked);
    connect(ui->btnQTop, &QPushButton::clicked, this, &MainWindow::btnQTopClicked);
    connect(ui->btnQDown, &QPushButton::clicked, this, &MainWindow::btnQDownClicked);
    connect(ui->btnQBottom, &QPushButton::clicked, this, &MainWindow::btnQBottomClicked);
    connect(ui->btnPlUp, &QPushButton::clicked, this, &MainWindow::btnPlUpClicked);
    connect(ui->btnPlTop, &QPushButton::clicked, this, &MainWindow::btnPlTopClicked);
    connect(ui->btnPlDown, &QPushButton::clicked, this, &MainWindow::btnPlDownClicked);
    connect(ui->btnPlBottom, &QPushButton::clicked, this, &MainWindow::btnPlBottomClicked);
    connect(ui->btnBmPlRandomize, &QPushButton::clicked, this, &MainWindow::btnBmPlRandomizeClicked);
    connect(ui->actionNow_Playing, &QAction::triggered, this, &MainWindow::actionNowPlayingTriggered);
    connect(ui->actionVideoLarge, &QAction::triggered, this, &MainWindow::actionVideoLargeTriggered);
    connect(ui->actionVideoSmall, &QAction::triggered, this, &MainWindow::actionVideoSmallTriggered);
    connect(ui->actionVideoMedium, &QAction::triggered, this, &MainWindow::actionVideoMediumTriggered);
    connect(ui->actionVideo_Output_2, &QAction::toggled, &m_settings, &Settings::setShowMainWindowVideo);
    connect(ui->actionVideo_Output_2, &QAction::toggled, this, &MainWindow::updateMainWindowVideoPreview);
    connect(ui->actionKaraoke_torture, &QAction::triggered, this, &MainWindow::actionKaraokeTorture);
    connect(ui->actionK_B_torture, &QAction::triggered, this, &MainWindow::actionKAndBTorture);
    connect(ui->actionBurn_in, &QAction::triggered, this, &MainWindow::actionBurnIn);
    connect(ui->actionPreview_burn_in, &QAction::triggered, this, &MainWindow::actionPreviewBurnIn);
    connect(ui->actionMultiplex_Controls, &QAction::toggled, ui->widgetMplxControls, &QWidget::setVisible);
    connect(ui->actionMultiplex_Controls, &QAction::toggled, &m_settings, &Settings::setShowMplxControls);
    connect(ui->actionCDG_Decode_Torture, &QAction::triggered, this, &MainWindow::actionCdgDecodeTorture);
    connect(ui->actionWrite_Gstreamer_pipeline_dot_files, &QAction::triggered, this,
            &MainWindow::writeGstPipelineDiagramToDisk);
    connect(ui->comboBoxSearchType, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &MainWindow::comboBoxSearchTypeIndexChanged);
    connect(ui->actionDocumentation, &QAction::triggered, this, &MainWindow::actionDocumentation);
    connect(ui->btnToggleCdgWindow, &QPushButton::toggled, cdgWindow.get(), &DlgCdg::setVisible);
    connect(ui->tableViewBmPlaylist, &QTableView::customContextMenuRequested, this,
            &MainWindow::tableViewBmPlaylistContextMenu);
    okj::connectHistorySearch(ui->lineEditHistorySearch, nullptr, ui->tableViewHistory,
                              &m_historySongsModel, &m_settings);
    connect(ui->pushButtonHistoryPlay, &QPushButton::clicked, this, &MainWindow::buttonHistoryPlayClicked);
    connect(ui->pushButtonHistoryToQueue, &QPushButton::clicked, this, &MainWindow::buttonHistoryToQueueClicked);
    connect(ui->tableViewHistory, &QTableView::doubleClicked, this, &MainWindow::tableViewHistoryDoubleClicked);
    connect(ui->tableViewHistory, &QTableView::customContextMenuRequested, this,
            &MainWindow::tableViewHistoryContextMenu);
    connect(ui->actionBreak_music_torture, &QAction::triggered, this, &MainWindow::actionBreakMusicTorture);
    connect(ui->actionBurn_in_EOS_Jump, &QAction::triggered, this, &MainWindow::actionBurnInEosJump);
    // Gain changes must preserve fade envelopes, including a pending Stop.
    connect(ui->sliderVolume, &QSlider::valueChanged, &m_mediaBackendKar, &MediaBackend::setVolume);
    connect(ui->sliderBmVolume, &QSlider::valueChanged, &m_mediaBackendBm, &MediaBackend::setVolume);
    connect(ui->tabWidgetQueue, &QTabWidget::currentChanged, this, [this](int current) {
        if (current != 0 && current != 1)
            return;
        // A rapidly skipped tab has not had its layout applied yet. Do not
        // overwrite saved widths with that tab's transient geometry.
        if (!m_queueLayout.isPending()) {
            m_settings.saveColumnWidths(current == 1 ? ui->tableViewQueue : ui->tableViewHistory);
        }
        m_queueLayout.schedule();
    });

}

void MainWindow::setupBreakMusicPanel()
{
    // The hidden tab gives these controls the same native pane frame as EQ.
    ui->breakMusicQuickPage->setBackgroundRole(QPalette::AlternateBase);
    ui->labelQuickBmPlaying->setScrollOnOverflow(true);

    const auto setExpanded = [this](bool expanded) {
        ui->breakMusicQuickPanel->setVisible(expanded);
        ui->buttonBreakMusicPanel->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    };
    const bool expanded = m_settings.breakMusicPanelExpanded();
    setExpanded(expanded);
    ui->buttonBreakMusicPanel->setChecked(expanded);
    connect(ui->buttonBreakMusicPanel, &QToolButton::toggled, this, setExpanded);
    connect(ui->buttonBreakMusicPanel, &QToolButton::toggled,
            &m_settings, &Settings::setBreakMusicPanelExpanded);

    connect(ui->buttonQuickBmPlayPause, &QToolButton::clicked, this, &MainWindow::toggleBreakMusicPlayback);
    connect(ui->buttonQuickBmStop, &QToolButton::clicked, this, &MainWindow::buttonBmStopClicked);
    connect(ui->buttonQuickBmNext, &QToolButton::clicked, this, &MainWindow::buttonBmNextClicked);
    connect(ui->buttonQuickBmCrossfade, &QToolButton::clicked, this, &MainWindow::buttonBmCrossfadeClicked);

    ui->sliderQuickBmVolume->setValue(ui->sliderBmVolume->value());
    connect(ui->sliderQuickBmVolume, &QSlider::valueChanged, ui->sliderBmVolume, &QSlider::setValue);
    connect(ui->sliderBmVolume, &QSlider::valueChanged, ui->sliderQuickBmVolume, &QSlider::setValue);
    ui->checkBoxQuickBmBreak->setChecked(ui->checkBoxBmBreak->isChecked());
    connect(ui->checkBoxQuickBmBreak, &QCheckBox::toggled, ui->checkBoxBmBreak, &QCheckBox::setChecked);
    connect(ui->checkBoxBmBreak, &QCheckBox::toggled, ui->checkBoxQuickBmBreak, &QCheckBox::setChecked);

    connect(&m_tableModelPlaylistSongs, &QAbstractItemModel::modelReset,
            this, &MainWindow::updateBreakMusicControls);
    connect(&m_tableModelPlaylistSongs, &QAbstractItemModel::rowsInserted,
            this, &MainWindow::updateBreakMusicControls);
    connect(&m_tableModelPlaylistSongs, &QAbstractItemModel::rowsRemoved,
            this, &MainWindow::updateBreakMusicControls);
    updateBreakMusicControls();
}

void MainWindow::setupSoundsPanel()
{
    ui->soundsPage->setBackgroundRole(QPalette::AlternateBase);
    m_soundsGrid = new SoundsGrid(ui->soundsPage);
    ui->soundsCollectionLayout->addWidget(m_soundsGrid);
    m_sounds = m_settings.getSfxEntries();
    m_soundsGrid->setEntries(m_sounds);
    ui->btnEditSfx->setEnabled(!m_sounds.isEmpty());
    connect(m_soundsGrid, &SoundsGrid::playRequested, this, &MainWindow::playSound);
    connect(m_soundsGrid, &SoundsGrid::renameRequested, this, &MainWindow::renameSound);
    connect(m_soundsGrid, &SoundsGrid::removeRequested, this, &MainWindow::removeSound);
    connect(m_soundsGrid, &SoundsGrid::moveRequested, this, &MainWindow::moveSound);
    connect(ui->btnAddSfx, &QToolButton::clicked, this, &MainWindow::addSound);
    connect(ui->btnEditSfx, &QToolButton::toggled, this, [this](bool editing) {
        m_soundsGrid->setEditing(editing);
        ui->btnEditSfx->setText(editing ? tr("Done") : tr("Edit"));
    });

    ui->sliderSfxVolume->setValue(m_settings.sfxVolume());
    m_mediaBackendSfx.setVolume(ui->sliderSfxVolume->value());
    connect(ui->sliderSfxVolume, &QSlider::valueChanged, &m_mediaBackendSfx, &MediaBackend::setVolume);

    ui->comboBoxSfxOutput->setPlaceholderText(tr("Finding audio outputs…"));
    ui->comboBoxSfxOutput->setEnabled(false);
    connect(ui->comboBoxSfxOutput, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0)
            return;
        const auto device = DlgSettings::audioOutputAt(ui->comboBoxSfxOutput, index);
        m_settings.setAudioOutputDeviceSfx(device.name, device.id);
        m_mediaBackendSfx.setAudioOutputDevice(device, false);
    });

    const auto setExpanded = [this](bool expanded) {
        ui->soundsPanel->setVisible(expanded);
        ui->buttonSoundsPanel->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        if (expanded && !m_soundOutputProbe && ui->comboBoxSfxOutput->count() == 0)
            refreshSoundOutputs();
        if (!expanded)
            ui->btnEditSfx->setChecked(false);
    };
    const bool expanded = m_settings.showMainWindowSoundClips();
    setExpanded(expanded);
    ui->buttonSoundsPanel->setChecked(expanded);
    connect(ui->buttonSoundsPanel, &QToolButton::toggled, this, setExpanded);
    connect(ui->buttonSoundsPanel, &QToolButton::toggled, &m_settings, &Settings::setShowMainWindowSoundClips);

    ui->sliderSfxPos->setTracking(false);
    ui->sliderSfxPos->setSingleStep(250);
    ui->sliderSfxPos->setPageStep(1000);
    ui->sliderSfxPos->setEnabled(false);
    ui->btnSfxStop->setEnabled(false);
    connect(ui->sliderSfxPos, &QSlider::valueChanged, this, [this](int position) {
        m_mediaBackendSfx.setPosition(position);
    });
    connect(ui->btnSfxStop, &QPushButton::clicked, this, &MainWindow::stopSfxPlayback);
    connect(&m_mediaBackendSfx, &MediaBackend::positionChanged, this, &MainWindow::sfxAudioBackend_positionChanged);
    connect(&m_mediaBackendSfx, &MediaBackend::durationChanged, this, &MainWindow::sfxAudioBackend_durationChanged);
    connect(&m_mediaBackendSfx, &MediaBackend::stateChanged, this, &MainWindow::sfxAudioBackend_stateChanged);
    connect(&m_mediaBackendSfx, &MediaBackend::audioError, this, [this](const QString &message) {
        if (!m_shuttingDown)
            ui->statusBar->showMessage(tr("Sound playback failed: %1").arg(message), 10000);
    });
}

void MainWindow::refreshSoundOutputs()
{
    if (m_soundOutputProbe) {
        m_soundOutputsChangedDuringProbe = true;
        return;
    }

    using Probe = QFutureWatcher<QList<MediaBackend::AudioOutputDevice>>;
    auto *probe = new Probe(this);
    m_soundOutputProbe = probe;
    connect(probe, &Probe::finished, this, [this, probe] {
        m_soundOutputProbe = nullptr;
        probe->deleteLater();
        if (m_shuttingDown)
            return;
        if (std::exchange(m_soundOutputsChangedDuringProbe, false))
            refreshSoundOutputs();
        else
            updateSoundOutputs(probe->result());
    });
    probe->setFuture(QtConcurrent::run([] { return MediaBackend::outputDevices(); }));
}

void MainWindow::updateSoundOutputs(const QList<MediaBackend::AudioOutputDevice> &devices)
{
    DlgSettings::populateAudioOutputs(ui->comboBoxSfxOutput, devices,
        {m_settings.audioOutputDeviceSfxId(), m_settings.audioOutputDeviceSfx()});
    ui->comboBoxSfxOutput->setEnabled(true);
}

void MainWindow::rotationSelectionChanged()
{
    const auto *selection = ui->tableViewRotation->selectionModel();
    const auto rows = selection->selectedRows();
    ui->btnRotTop->setEnabled(!rows.empty());
    ui->btnRotBottom->setEnabled(!rows.empty());
    ui->btnRotUp->setEnabled(rows.size() == 1);
    ui->btnRotDown->setEnabled(rows.size() == 1);

    if (rows.empty()) {
        if (m_qModel.getSingerId() >= 0)
            m_qModel.loadSinger(-1);
        ui->gbxQueue->setTitle(tr("Song Queue"));
        ui->tabWidgetQueue->hide();
        ui->labelNoSinger->show();
        return;
    }

    const auto current = selection->currentIndex();
    const auto index = selection->isSelected(current) ? current : rows.first();
    const auto &singer = m_rotModel.getSinger(index.data(Qt::UserRole).toInt());
    if (m_qModel.getSingerId() != singer.id)
        m_qModel.loadSinger(singer.id);
    if (singer.name != m_historySongsModel.currentSingerName()) {
        ui->lineEditHistorySearch->clear();
        m_historySongsModel.loadSinger(singer.name);
    }
    if (!m_settings.treatAllSingersAsRegs() && !singer.regular)
        ui->tabWidgetQueue->removeTab(1);
    else if (ui->tabWidgetQueue->count() == 1)
        ui->tabWidgetQueue->addTab(m_historyTabWidget, tr("History"));

    ui->gbxQueue->setTitle(tr("Song Queue - %1").arg(singer.name));
    if (ui->tabWidgetQueue->isHidden()) {
        ui->tabWidgetQueue->show();
        ui->labelNoSinger->hide();
        m_queueLayout.schedule();
    }
}

void MainWindow::tableViewPlaylistSelectionChanged() {
    if (m_playlistImporter.isRunning() || ui->tableViewBmPlaylist->selectionModel()->selectedRows().empty()) {
        ui->btnPlBottom->setEnabled(false);
        ui->btnPlDown->setEnabled(false);
        ui->btnPlTop->setEnabled(false);
        ui->btnPlUp->setEnabled(false);
    } else if (ui->tableViewBmPlaylist->selectionModel()->selectedRows().size() == 1) {
        ui->btnPlBottom->setEnabled(true);
        ui->btnPlDown->setEnabled(true);
        ui->btnPlTop->setEnabled(true);
        ui->btnPlUp->setEnabled(true);
    } else {
        ui->btnPlBottom->setEnabled(true);
        ui->btnPlDown->setEnabled(false);
        ui->btnPlTop->setEnabled(true);
        ui->btnPlUp->setEnabled(false);
    }
}

void MainWindow::tableViewQueueSelChanged() {
    if (ui->tableViewQueue->selectionModel()->selectedRows().empty()) {
        ui->btnQBottom->setEnabled(false);
        ui->btnQDown->setEnabled(false);
        ui->btnQTop->setEnabled(false);
        ui->btnQUp->setEnabled(false);
    } else if (ui->tableViewQueue->selectionModel()->selectedRows().size() == 1) {
        ui->btnQBottom->setEnabled(true);
        ui->btnQDown->setEnabled(true);
        ui->btnQTop->setEnabled(true);
        ui->btnQUp->setEnabled(true);
    } else {
        ui->btnQBottom->setEnabled(true);
        ui->btnQDown->setEnabled(false);
        ui->btnQTop->setEnabled(true);
        ui->btnQUp->setEnabled(false);
    }
}

void MainWindow::initDatabaseWorker() {
    m_dbThread = new QThread(this);
    m_dbWorker = new DatabaseWorker(m_database.databaseName());
    m_dbWorker->moveToThread(m_dbThread);

    connect(m_dbThread, &QThread::started, m_dbWorker, &DatabaseWorker::init);
    connect(m_dbThread, &QThread::finished, m_dbWorker, &QObject::deleteLater);

    // Connection: Worker reads -> Models
    connect(m_dbWorker, &DatabaseWorker::rotationLoaded, &m_rotModel, &TableModelRotation::onRotationLoaded);
    connect(m_dbWorker, &DatabaseWorker::rotationLoaded, m_analyticsTab, &AnalyticsTab::refreshRotationReadiness);
    connect(m_dbWorker, &DatabaseWorker::singerPauseFinished, this, [this](int singerId) {
        if (m_singerPausePending == singerId)
            m_singerPausePending = -1;
    });
    connect(m_dbWorker, &DatabaseWorker::queueLoaded, &m_qModel, &TableModelQueueSongs::onQueueLoaded);

    // Connection: Models requests -> Worker reads
    connect(&m_rotModel, &TableModelRotation::requestLoadRotation, m_dbWorker, &DatabaseWorker::loadRotation);
    connect(&m_qModel, &TableModelQueueSongs::requestLoadQueue, m_dbWorker, &DatabaseWorker::loadQueue);

    // Connection: Model writes -> Worker (Rotation)
    connect(&m_rotModel, &TableModelRotation::requestCommitRotation, m_dbWorker, &DatabaseWorker::commitRotation);
    connect(&m_rotModel, &TableModelRotation::requestAddSinger, m_dbWorker, &DatabaseWorker::addSinger);
    connect(&m_rotModel, &TableModelRotation::requestAddSingerWithSong, m_dbWorker, &DatabaseWorker::addSingerWithSong);
    connect(&m_rotModel, &TableModelRotation::requestRenameSinger, m_dbWorker, &DatabaseWorker::renameSinger);
    connect(&m_rotModel, &TableModelRotation::requestSetSingerRegular, m_dbWorker, &DatabaseWorker::setSingerRegular);
    connect(&m_rotModel, &TableModelRotation::requestClearRotation, m_dbWorker, &DatabaseWorker::clearRotation);

    // Connection: Model writes -> Worker (Queue)
    connect(&m_qModel, &TableModelQueueSongs::requestCommitQueue, m_dbWorker, &DatabaseWorker::commitQueue);
    connect(&m_qModel, &TableModelQueueSongs::requestSetQueueSongKey, m_dbWorker, &DatabaseWorker::setQueueSongKey);
    connect(&m_qModel, &TableModelQueueSongs::requestSetQueueSongPlayed, m_dbWorker, &DatabaseWorker::setQueueSongPlayed);
    connect(&m_qModel, &TableModelQueueSongs::requestRemoveAllQueueSongs, m_dbWorker, &DatabaseWorker::removeAllQueueSongs);
    connect(&m_qModel, &TableModelQueueSongs::requestAddSongToQueue, m_dbWorker, &DatabaseWorker::addSongToQueue);
    connect(m_dbWorker, &DatabaseWorker::queueSongTransferFinished, this,
            [this](int sourceSingerId, int destinationSingerId, int queueSongId, bool transferred) {
        m_pendingQueueSongTransfers.remove(queueSongId);
        const int visibleSingerId = m_qModel.getSingerId();
        if (transferred && (visibleSingerId == sourceSingerId || visibleSingerId == destinationSingerId))
            m_qModel.loadSinger(visibleSingerId);
    });

    // Connection: Worker events -> Model slots
    connect(m_dbWorker, &DatabaseWorker::singerAdded, &m_rotModel, &TableModelRotation::onSingerAdded);
    connect(m_dbWorker, &DatabaseWorker::regularSingerSaved, &m_dlgRegularSingers, &DlgRegularSingers::regularsChanged);
    connect(m_dbWorker, &DatabaseWorker::karaokePlayRecorded, this,
            [this](const okj::QueueSong &song, const QString &historySinger, int plays, const QDateTime &playedAt) {
        if (song.dbSongId > 0)
            m_karaokeSongsModel.applySongPlay(song.dbSongId, plays, playedAt);
        if (!historySinger.isEmpty() && historySinger == m_historySongsModel.currentSingerName())
            m_historySongsModel.loadSinger(historySinger);
        if (song.id > 0 && song.singerId == m_qModel.getSingerId())
            m_qModel.loadSinger(song.singerId);
        if (m_analyticsTab->isVisible())
            m_analyticsTab->refresh();
    });

    connect(m_dbWorker, &DatabaseWorker::writeFailed, this, [this](int singerId) {
        m_rotModel.loadData();
        if (singerId < 0 || singerId == m_qModel.getSingerId())
            m_qModel.loadSinger(m_qModel.getSingerId());
    });
    const auto reportDatabaseError = [this](const QString &message) {
        m_logger->error("Database operation failed: {}", message.toStdString());
        QMessageBox::warning(this, tr("Database operation failed"), message);
    };
    connect(m_dbWorker, &DatabaseWorker::errorOccurred, this, reportDatabaseError);
    connect(&m_qModel, &TableModelQueueSongs::databaseWriteError, this, reportDatabaseError);

    m_analyticsCheckpoint.setInterval(60'000);
    connect(&m_analyticsCheckpoint, &QTimer::timeout, m_dbWorker, &DatabaseWorker::checkpointAnalytics);
    m_dbThread->start();
    if (m_analyticsTab->trackingActive())
        m_analyticsCheckpoint.start();
}


void MainWindow::restoreBreakMusicVolume() {
    if (m_mediaBackendKar.outputRecoveryPending())
        return;
    m_mediaBackendBm.setSuppressedForKaraoke(false, m_settings.bmKCrossFade());
}

void MainWindow::cancelMediaPreparation() {
    if (m_mediaPreparationCancelled)
        m_mediaPreparationCancelled->store(true);
    m_mediaPreparationCancelled.reset();
}

bool MainWindow::discardKaraokeStart()
{
    if (!m_startingKaraokePlayback)
        return false;
    m_startingKaraokePlayback.reset();
    m_curArtist.clear();
    m_curTitle.clear();
    m_curSinger.clear();
    setKaraokeNowPlaying(false);
    return true;
}

void MainWindow::setKaraokeNowPlaying(bool hasSong)
{
    const auto title = hasSong && m_curTitle.isEmpty()
        ? QFileInfo(m_karaokeMediaPath).completeBaseName() : m_curTitle;
    ui->labelTitle->setText(hasSong ? title : QString{});
    ui->labelArtist->setText(hasSong ? m_curArtist : QString{});
    ui->labelSinger->setText(hasSong ? m_curSinger : QString{});
    ui->labelSingerHeader->setVisible(hasSong && !m_curSinger.isEmpty());
    ui->nowPlayingTitleStack->setCurrentWidget(hasSong ? ui->labelTitle : ui->labelNowPlayingIdle);
    ui->labelTitle->restartScroll();
    ui->labelArtist->restartScroll();
}

void MainWindow::requestKaraokePlayback(KaraokePlaybackRequest request, InterruptionWarning warning)
{
    if (m_shuttingDown || request.song.path.isEmpty() || m_pendingQueueSongTransfers.contains(request.song.id) ||
        (request.trackSong && request.song.singerId > 0 && (request.song.singerId == m_singerPausePending ||
                                      !m_rotModel.getSinger(request.song.singerId).isValid())))
        return;

    if (m_karaokeInterruptionPrompt)
        m_karaokeInterruptionPrompt->close();
    const auto state = m_mediaBackendKar.state();
    const bool warn = !m_startingKaraokePlayback && warning != InterruptionWarning::Never &&
                      (state == MediaBackend::PlayingState ||
                       (warning == InterruptionWarning::PlayingOrPaused && state == MediaBackend::PausedState));
    if (!m_pendingKaraokePlayback && warn && m_settings.showSongInterruptionWarning()) {
        auto *dialog = new QMessageBox(QMessageBox::Warning, tr("Interrupt karaoke"),
                                       tr("Interrupt the current karaoke song?"),
                                       QMessageBox::Yes | QMessageBox::Cancel, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setDefaultButton(QMessageBox::Cancel);
        dialog->setInformativeText(tr("If you continue, the current song will be stopped."));
        auto *checkbox = new QCheckBox(tr("Show this warning in the future"));
        checkbox->setChecked(true);
        dialog->setCheckBox(checkbox);
        connect(checkbox, &QCheckBox::toggled, &m_settings, &Settings::setShowSongInterruptionWarning);
        connect(dialog, &QMessageBox::finished, this, [this, dialog, request](int answer) {
            if (m_karaokeInterruptionPrompt != dialog)
                return;
            m_karaokeInterruptionPrompt.clear();
            if (answer == QMessageBox::Yes)
                requestKaraokePlayback(request, InterruptionWarning::Never);
        });
        m_karaokeInterruptionPrompt = dialog;
        dialog->open();
        return;
    }

    cancelMediaPreparation();
    const bool wasStarting = discardKaraokeStart();
    setNormalizationKaraokeBusy(true);
    const bool crossfade = m_settings.bmKCrossFade();
    if (crossfade && m_settings.karaokeIntroTimedFade())
        request.breakMusicSilenceMs = m_settings.karaokeIntroSilenceSeconds() * 1000;
    else
        m_mediaBackendBm.setSuppressedForKaraoke(true, crossfade);
    audioRecorder.cancelPendingRecording();
    m_timerKaraokeAA.stop();
    updateAutoplayStatus();
    cdgWindow->showAlert(false);
    if (m_pendingKaraokePlayback) {
        m_pendingKaraokePlayback = std::move(request);
    } else if (!wasStarting && m_mediaBackendKar.isPlaybackStopped()) {
        startKaraokePlayback(request);
    } else {
        m_pendingKaraokePlayback = std::move(request);
        // Store the request before Stop, which may complete synchronously.
        m_mediaBackendKar.stop(wasStarting);
    }
}

void MainWindow::continueKaraokePlayback()
{
    if (!m_karaokeStopReady || !m_pendingKaraokePlayback || m_shuttingDown)
        return;

    m_karaokeStopReady = false;
    auto request = std::exchange(m_pendingKaraokePlayback, std::nullopt);
    if (m_settings.rotationAltSortOrder()) {
        const auto completed = m_rotModel.getSinger(m_rotModel.currentSinger());
        if (completed.isValid())
            m_rotModel.singerMove(completed.position, static_cast<int>(m_rotModel.singerCount() - 1));
        m_rotModel.setCurrentSinger(-1);
        m_rotDelegate.setCurrentSinger(-1);
        m_rotModel.setCurRemainSecs(0);
    }
    startKaraokePlayback(*request);
}

void MainWindow::requestRotationSong(const okj::RotationSinger &singer, InterruptionWarning warning, bool selectSinger)
{
    const auto path = singer.nextSongPath();
    requestKaraokePlayback({
        .song = {.id = singer.nextSongQueueId(), .singerId = singer.id,
                 .dbSongId = m_karaokeSongsModel.getIdForPath(path), .keyChange = singer.nextSongKeyChg(),
                 .artist = singer.nextSongArtist(), .title = singer.nextSongTitle(),
                 .songId = singer.nextSongSongId(), .path = path},
        .selectSinger = selectSinger
    }, warning);
}

bool MainWindow::prepareKaraokeSelection(KaraokePlaybackRequest &request)
{
    if (!request.trackSong)
        return true;

    auto &song = request.song;
    const auto &singer = m_rotModel.getSinger(song.singerId);
    if (song.id > 0 && !singer.isValid())
        return false;
    if (song.id > 0) {
        // The queue could change during the fade or while the file is prepared.
        QSqlQuery query;
        query.prepare("SELECT dbsongs.path, queuesongs.keychg, dbsongs.songid FROM queuesongs "
                      "JOIN dbsongs ON dbsongs.songid = queuesongs.song "
                      "WHERE queuesongs.qsongid = ? AND queuesongs.singer = ?");
        query.addBindValue(song.id);
        query.addBindValue(song.singerId);
        if (!query.exec() || !query.next() || query.value(0).toString() != song.path)
            return false;
        song.keyChange = query.value(1).toInt();
        song.dbSongId = query.value(2).toInt();
    }

    m_curSinger = singer.name;
    m_curArtist = song.artist;
    m_curTitle = song.title;
    setKaraokeNowPlaying(true);
    m_mediaBackendKar.setPitchShift(song.keyChange);
    return true;
}

void MainWindow::recordKaraokeStart(const KaraokePlaybackRequest &request)
{
    const auto previousEndedAt = std::exchange(m_analyticsPreviousEndedAt, QDateTime{});
    const auto gapMs = m_analyticsGapTimer.isValid() ? std::optional{m_analyticsGapTimer.elapsed()}
                                                    : std::nullopt;
    m_analyticsGapTimer.invalidate();
    m_analyticsTrackPlaying = request.trackSong && m_analyticsTab->trackingActive();
    if (!request.trackSong)
        return;

    const auto &song = request.song;
    const auto singer = m_rotModel.getSinger(song.singerId);
    const bool saveHistory = singer.isValid() && (m_settings.treatAllSingersAsRegs() || singer.regular)
        && song.artist != "--Dropped Song--";
    const auto historySinger = saveHistory ? singer.name : QString{};
    const auto playedAt = QDateTime::currentDateTime();
    QMetaObject::invokeMethod(m_dbWorker, [worker = m_dbWorker, song, historySinger, playedAt, gapMs, previousEndedAt] {
        worker->recordKaraokePlay(song, historySinger, playedAt, gapMs, previousEndedAt);
    }, Qt::QueuedConnection);
    m_rotModel.setCurrentSinger(singer.id);
    m_rotDelegate.setCurrentSinger(singer.id);
    if (singer.isValid()) {
        if (m_settings.rotationAltSortOrder() && singer.position != 0)
            m_rotModel.singerMove(singer.position, 0);
        if (request.selectSinger) {
            ui->tableViewRotation->clearSelection();
            ui->tableViewRotation->selectRow(m_rotModel.getSinger(singer.id).position);
        }
        m_rotationDisplay->setCurrentSinger(singer.id, singer.name);
    }
}

void MainWindow::startKaraokePlayback(const KaraokePlaybackRequest &request)
{
    m_kAASkip = false;
    if (request.breakMusicSilenceMs)
        m_mediaBackendBm.setSuppressedForKaraoke(false, true);
    const auto filename = request.song.path;
    m_karaokeMediaPath = filename;
    const auto cancelled = std::make_shared<std::atomic_bool>(false);
    m_mediaPreparationCancelled = cancelled;
    m_preparingSingerId = request.song.singerId;
    m_preparingQueueSongId = request.song.id;
    auto *watcher = new QFutureWatcher<PreparedKaraokeMedia>(this);
    connect(watcher, &QFutureWatcher<PreparedKaraokeMedia>::finished, this,
            [this, watcher, cancelled, selection = request]() mutable {
        const auto prepared = watcher->result();
        watcher->deleteLater();
        if (cancelled->load() || m_shuttingDown)
            return;
        m_logger->info("{} Karaoke media preparation took {}ms", m_loggingPrefix, prepared.elapsedMs);
        if (!prepared.error.isEmpty()) {
            if (prepared.sourceFileError)
                m_libraryTab->recordPlaybackFailure(selection.song.dbSongId, selection.song.path);
            m_mediaPreparationCancelled.reset();
            setNormalizationKaraokeBusy(false);
            restoreBreakMusicVolume();
            m_timerTest.stop();
            QMessageBox::warning(this, tr("Bad karaoke file"), prepared.error, QMessageBox::Ok);
            return;
        }
        if (!prepared.cdgFile.isEmpty())
            m_mediaBackendKar.setMediaCdg(prepared.cdgFile, prepared.audioFile, prepared.sourceGainKey,
                                          prepared.directory, prepared.cdgLastDrawMs, prepared.verifiedTailMs);
        else
            m_mediaBackendKar.setMedia(prepared.audioFile);
        // Binding media can emit a synchronous error before play is requested.
        if (cancelled->load())
            return;
        m_mediaPreparationCancelled.reset();
        if (!prepareKaraokeSelection(selection)) {
            setNormalizationKaraokeBusy(false);
            restoreBreakMusicVolume();
            return;
        }
        if (selection.breakMusicSilenceMs)
            m_mediaBackendKar.scheduleKaraokeIntroFade(prepared.audioOnsetMs.value_or(0), *selection.breakMusicSilenceMs,
                                                      m_settings.audioUseFaderBm());
        m_startingKaraokePlayback = std::move(selection);
        m_mediaBackendKar.play();
        if (m_mediaBackendKar.outputRecoveryPending() || (!m_startingKaraokePlayback && !m_karaokePlaybackActive))
            return;
        m_mediaBackendKar.fadeInImmediate();
        m_mediaBackendKar.setTempo(ui->spinBoxTempo->value());
    });
    watcher->setFuture(QtConcurrent::run([filename, cancelled, probeIntro = request.breakMusicSilenceMs.has_value(),
                                          probeTail = m_settings.audioDetectSilence()] {
        QElapsedTimer timer;
        timer.start();
        PreparedKaraokeMedia prepared;
        if (filename.endsWith(".zip", Qt::CaseInsensitive))
            prepared = prepareKaraokeZip(filename, cancelled);
        else if (filename.endsWith(".cdg", Qt::CaseInsensitive))
            prepared = prepareKaraokePair(filename, cancelled);
        else
            prepared = prepareKaraokeVideo(filename, cancelled);
        if (probeIntro && prepared.error.isEmpty())
            prepared.audioOnsetMs = findKaraokeAudioOnset(prepared.audioFile, *cancelled);
        if (probeTail && prepared.error.isEmpty() && !prepared.cdgFile.isEmpty())
            prepared.verifiedTailMs = findQuietKaraokeTail(prepared.audioFile, *cancelled);
        prepared.elapsedMs = timer.elapsed();
        return prepared;
    }));
}

void MainWindow::play(const QString &karaokeFilePath)
{
    requestKaraokePlayback({.song = {.path = karaokeFilePath}, .trackSong = false},
                           InterruptionWarning::Never);
}

void MainWindow::cancelKaraokePlayback()
{
    if (m_karaokeInterruptionPrompt)
        m_karaokeInterruptionPrompt->close();
    m_pendingKaraokePlayback.reset();
    m_karaokeStopReady = false;
    cancelMediaPreparation();
    discardKaraokeStart();
}

MainWindow::~MainWindow() {
    m_shuttingDown = true;
#ifdef OPENKJ_HAVE_TRACK_KEY
    m_trackKeyDialog.reset();
#endif
    m_analyticsCheckpoint.stop();
    delete std::exchange(m_libraryTab, nullptr);
    stopLibraryNormalization();
    audioRecorder.stop();
    bmDbDialog->cancelUpdate();
    m_playlistImporter.cancel();
    cancelKaraokePlayback();
    m_mediaBackendKar.stop(true);
    m_mediaBackendBm.stop(true);
    stopSfxPlayback();
    m_normalizationPool.waitForDone();
    if (m_dbThread) {
        // Save confirmed plays already queued on the worker before stopping its event loop.
        if (m_dbThread->isRunning())
            QMetaObject::invokeMethod(m_dbWorker, [] {}, Qt::BlockingQueuedConnection);
        m_dbThread->quit();
        m_dbThread->wait();
    }
    cdgWindow->stopTicker();
#ifdef _MSC_VER
    timeEndPeriod(1);
#endif
    m_lazyDurationUpdater->stopWork();
    m_settings.bmSetVolume(ui->sliderBmVolume->value());
    m_settings.setAudioVolume(ui->sliderVolume->value());
    m_settings.setSfxVolume(ui->sliderSfxVolume->value());
    m_logger->info("{} Saving volumes - K: {} BM: {} SFX: {}", m_loggingPrefix,
                   m_settings.audioVolume(), m_settings.bmVolume(), m_settings.sfxVolume());
    m_logger->info("{} Saving window and widget sizing and positioning info", m_loggingPrefix);
    m_settings.saveSplitterState(ui->splitter);
    m_settings.saveSplitterState(ui->splitter_2);
    m_settings.saveSplitterState(ui->splitter_3);
    m_settings.saveColumnWidths(ui->tableViewDB);
    m_settings.saveColumnWidths(ui->tableViewRotation);
    m_settings.saveWindowState(requestsDialog.get());
    m_settings.saveWindowState(dlgSongShop.get());
    m_settings.saveWindowState(dbDialog.get());
    m_settings.saveWindowState(this);
    m_settings.saveSplitterState(ui->splitterBm);
    m_settings.saveColumnWidths(ui->tableViewBmDb);
    m_settings.saveColumnWidths(ui->tableViewBmPlaylist);
    m_settings.bmSetPlaylistIndex(ui->comboBoxBmPlaylists->currentIndex());
    m_settings.sync();
    m_logger->info("{} Program shutdown complete", m_loggingPrefix);
}

void MainWindow::search() {
    ui->tableViewDB->scrollToTop();
    m_karaokeSongsModel.search(ui->lineEdit->text());
}

void MainWindow::refreshLibrarySong(int songId) {
    const bool refreshed = m_karaokeSongsModel.refreshSong(songId);
    requestsDialog->refreshLibrarySong(songId);
    if (refreshed && m_settings.dbLazyLoadDurations() && m_karaokeSongsModel.getSong(songId).duration < 1)
        m_lazyDurationUpdater->getSongDuration(m_karaokeSongsModel.getPath(songId));
}

void MainWindow::databaseUpdated() {
    if (m_analyticsTab->isVisible())
        m_analyticsTab->refresh();
    m_karaokeSongsModel.loadData();
    search();
    autosizeViews();
    m_settings.restoreColumnWidths(ui->tableViewDB);
    requestsDialog->databaseUpdateComplete();
}

void MainWindow::restartLazyDurationScan() {
    // The request dialog owns a second library model. Wait for both read jobs
    // before starting writes; keep this wait asynchronous as well.
    if (m_karaokeSongsModel.isLoading() || (requestsDialog && requestsDialog->isLibraryLoading())) {
        m_timerLazyDurationStart.start();
        return;
    }
    m_lazyDurationUpdater->stopWork();
    m_lazyDurationUpdater = std::make_unique<LazyDurationUpdateController>(this);
    m_durationScanState = DurationScanState::Idle;
    m_durationScanError.clear();
    connectDurationScanStatus();
    connect(m_lazyDurationUpdater.get(), &LazyDurationUpdateController::gotDuration, &m_karaokeSongsModel,
            &TableModelKaraokeSongs::setSongDuration);
    connect(m_lazyDurationUpdater.get(), &LazyDurationUpdateController::gotDuration, requestsDialog.get(),
            &DlgRequests::setSongDuration);
    connect(m_lazyDurationUpdater.get(), &LazyDurationUpdateController::durationBatchCommitted, this,
            [this](const QStringList &paths) {
        for (int row = 0; row < m_rotModel.rowCount({}); ++row) {
            const auto &singer = m_rotModel.getSingerAtPosition(row);
            if (paths.contains(singer.nextSongPath())) {
                m_rotModel.loadData();
                break;
            }
        }
    });
    if (m_settings.dbLazyLoadDurations())
        m_lazyDurationUpdater->getDurations();
    else
        startLibraryNormalization();
    updateDatabaseStatus();
}

void MainWindow::databaseCleared() {
    if (m_analyticsTab->isVisible())
        m_analyticsTab->refresh();
    m_lazyDurationUpdater->stopWork();
    m_karaokeSongsModel.loadData();
    requestsDialog->databaseUpdateComplete();
    m_rotModel.loadData();
    m_qModel.loadSinger(-1);
    ui->tableViewQueue->reset();
    autosizeViews();
    rotationDataChanged();


}

void MainWindow::buttonStopClicked() {
    if (m_mediaBackendKar.state() == MediaBackend::PlayingState) {
        if (m_settings.showSongPauseStopWarning()) {
            QMessageBox msgBox(this);
            auto *cb = new QCheckBox("Show warning on pause/stop in the future");
            cb->setChecked(m_settings.showSongPauseStopWarning());
            msgBox.setIcon(QMessageBox::Warning);
            msgBox.setText("Stop currently playing karaoke song?");
            msgBox.setInformativeText(
                    "There is currently a karaoke song playing.  If you continue, the current song will be stopped.  Are you sure?");
            QPushButton *yesButton = msgBox.addButton(QMessageBox::Yes);
            msgBox.addButton(QMessageBox::Cancel);
            msgBox.setCheckBox(cb);
            connect(cb, &QCheckBox::toggled, &m_settings, &Settings::setShowSongPauseStopWarning);
            msgBox.exec();
            if (msgBox.clickedButton() != yesButton) {
                return;
            }
        }
    }
    stopKaraokePlayback();
}

void MainWindow::stopKaraokePlayback()
{
    const bool wasPreparing = bool(m_mediaPreparationCancelled);
    cancelKaraokePlayback();
    if (wasPreparing || !m_karaokePlaybackActive)
        setKaraokeNowPlaying(false);
    m_kAASkip = true;
    m_timerKaraokeAA.stop();
    updateAutoplayStatus();
    cdgWindow->showAlert(false);
    audioRecorder.stop();
    if (m_settings.bmKCrossFade())
        restoreBreakMusicVolume();
    m_mediaBackendKar.stop();
}

void MainWindow::buttonPauseClicked() {
    if (m_pendingKaraokePlayback || m_startingKaraokePlayback || m_mediaBackendKar.outputRecoveryPending())
        return;
    if (m_mediaBackendKar.state() == MediaBackend::PausedState) {
        m_mediaBackendKar.play();
    } else if (m_mediaBackendKar.state() == MediaBackend::PlayingState) {
        if (m_settings.showSongPauseStopWarning()) {
            QMessageBox msgBox(this);
            auto *cb = new QCheckBox("Show warning on pause/stop in the future");
            cb->setChecked(m_settings.showSongPauseStopWarning());
            msgBox.setIcon(QMessageBox::Warning);
            msgBox.setText("Pause currently playing karaoke song?");
            msgBox.setInformativeText(
                    "There is currently a karaoke song playing.  If you continue, the current song will be paused.  Are you sure?");
            QPushButton *yesButton = msgBox.addButton(QMessageBox::Yes);
            msgBox.addButton(QMessageBox::Cancel);
            msgBox.setCheckBox(cb);
            connect(cb, &QCheckBox::toggled, &m_settings, &Settings::setShowSongPauseStopWarning);
            msgBox.exec();
            if (msgBox.clickedButton() != yesButton) {
                return;
            }
        }
        m_mediaBackendKar.pause();
    }
}

void MainWindow::tableViewDbDoubleClicked(const QModelIndex &index) {
    if (!index.isValid())
        return;
    auto song = qvariant_cast<std::shared_ptr<okj::KaraokeSong>>(index.data(Qt::UserRole));
    if (m_settings.dbDoubleClickAddsSong()) {
        auto addSongDlg = new DlgAddSong(m_rotModel, m_qModel, song->id, this);
        connect(addSongDlg, &DlgAddSong::newSingerAdded, [&](auto pos) {
            ui->tableViewRotation->selectRow(pos);
            ui->lineEdit->setFocus();
        });
        addSongDlg->setModal(true);
        addSongDlg->show();
        return;
    }
    if (m_qModel.getSingerId() >= 0 && ui->tableViewRotation->selectionModel()->hasSelection()) {
        m_qModel.songAddSlot(song->id, m_qModel.getSingerId());
        updateRotationDuration();
    } else {
        QMessageBox msgBox;
        msgBox.setText("No singer selected.  You must select a singer before you can double-click to add to a queue.");
        msgBox.exec();
    }
}

void MainWindow::tableViewRotationDoubleClicked(const QModelIndex &index)
{
    if (index.isValid() && index.column() <= 3)
        requestRotationSong(m_rotModel.getSinger(index.data(Qt::UserRole).toInt()), InterruptionWarning::Playing, true);
}

bool MainWindow::confirmSingerRemoval(QWidget *parent)
{
    if (!m_settings.showSingerRemovalWarning())
        return true;

    QMessageBox warning(QMessageBox::Warning, tr("Remove Singer"),
                        tr("Are you sure you want to remove this singer?"),
                        QMessageBox::Yes | QMessageBox::Cancel, parent);
    warning.setInformativeText(tr("Unless this singer is a tracked regular, you will lose their queue."));
    auto *showAgain = new QCheckBox(tr("Show this warning in the future"));
    showAgain->setChecked(true);
    warning.setCheckBox(showAgain);
    connect(showAgain, &QCheckBox::toggled, &m_settings, &Settings::setShowSingerRemovalWarning);
    return warning.exec() == QMessageBox::Yes;
}

void MainWindow::tableViewRotationClicked(const QModelIndex &index) {
    if (index.isValid() && index.column() == TableModelRotation::COL_PAUSE) {
        setSingerPaused(index.data(Qt::UserRole).toInt(), true);
        return;
    }
    if (index.column() == TableModelRotation::COL_DELETE) {
        const int singerId = index.data(Qt::UserRole).toInt();
        if (!confirmSingerRemoval(this) || !m_rotModel.getSinger(singerId).isValid())
            return;
        m_logger->info("{} Singer id selected: {}", m_loggingPrefix, singerId);
        m_qModel.loadSinger(-1);
        if (m_rotModel.currentSinger() == singerId) {
            m_rotModel.setCurrentSinger(-1);
            m_rotDelegate.setCurrentSinger(-1);
        }
        m_rotModel.singerDelete(singerId);
        ui->tableViewRotation->clearSelection();
        ui->tableViewQueue->clearSelection();
        return;

    }
    if (index.column() == TableModelRotation::COL_REGULAR) {
        const int singerId = index.data(Qt::UserRole).toInt();
        const auto &singer = m_rotModel.getSinger(singerId);
        if (!singer.isValid())
            return;
        if (!singer.regular) {
            const auto name = singer.name;
            if (m_rotModel.historySingerExists(name)) {
                auto answer = QMessageBox::question(this,
                                                    "A regular singer with this name already exists!",
                                                    "There is already a regular singer saved with this name. Would you like to load "
                                                    "the matching regular singer's history for this singer?",
                                                    QMessageBox::StandardButtons(
                                                            QMessageBox::Yes | QMessageBox::Cancel),
                                                    QMessageBox::Cancel
                );
                if (answer == QMessageBox::Yes && m_rotModel.getSinger(singerId).isValid() &&
                    m_rotModel.getSinger(singerId).name == name)
                    m_rotModel.singerMakeRegular(singerId);
            } else
                m_rotModel.singerMakeRegular(singerId);
        } else {
            QMessageBox msgBox(this);
            msgBox.setText("Are you sure you want to disable regular tracking for this singer?");
            msgBox.setInformativeText(
                    "Doing so will not remove the regular singer entry, but it will prevent any changes made to the singer's queue from being saved to the regular singer until the regular singer is either reloaded or the rotation singer is re-merged with the regular singer.");
            QPushButton *yesButton = msgBox.addButton(QMessageBox::Yes);
            msgBox.addButton(QMessageBox::Cancel);
            msgBox.exec();
            if (msgBox.clickedButton() == yesButton) {
                m_rotModel.singerDisableRegularTracking(singerId);
            }
        }
    }
}

void MainWindow::tableViewQueueDoubleClicked(const QModelIndex &index)
{
    if (index.isValid())
        requestKaraokePlayback({.song = qvariant_cast<okj::QueueSong>(index.data(Qt::UserRole)), .selectSinger = true},
                               InterruptionWarning::Playing);
}

void MainWindow::actionExportRegularsTriggered() {
    auto exportDlg = new DlgRegularExport(m_karaokeSongsModel, this);
    exportDlg->setModal(true);
    exportDlg->show();
}

void MainWindow::actionImportRegularsTriggered() {
    auto iDialog = new DlgRegularImport(this);
    connect(iDialog, &DlgRegularImport::historyImported, this, [this]() {
        m_dlgRegularSingers.refreshVenueFilter();
        m_dlgRegularSingers.regularsChanged();
        m_rotModel.refreshVenueTags();
        m_historySongsModel.loadSinger(m_historySongsModel.currentSingerName());
    });
    iDialog->setModal(true);
    iDialog->show();
}

void MainWindow::actionSettingsTriggered() {
    openSettings(nullptr);
}

void MainWindow::openSettings(MediaBackend *output) {
    auto settingsDialog = new DlgSettings(m_mediaBackendKar, m_mediaBackendBm, m_songbookApi, this);
    settingsDialog->setModal(true);

    connect(settingsDialog, &DlgSettings::videoOffsetChanged, [&](auto offsetMs) {
        m_mediaBackendKar.setVideoOffset(offsetMs);
        m_mediaBackendBm.setVideoOffset(offsetMs);
    });
    connect(settingsDialog, &DlgSettings::requestServerEnableChanged, ui->pushButtonIncomingRequests,
            &QPushButton::setVisible);
    connect(settingsDialog, &DlgSettings::rotationShowNextSongChanged, [&]() { autosizeRotationCols(); });
    connect(settingsDialog, &DlgSettings::rotationDurationSettingsModified, this, [this] {
        m_rotModel.invalidateWaitEstimates();
        updateRotationDuration();
    });
    connect(settingsDialog, &QObject::destroyed, &m_rotModel, &TableModelRotation::invalidateWaitEstimates);
    connect(settingsDialog, &DlgSettings::requestServerIntervalChanged, &m_songbookApi, &OKJSongbookAPI::setInterval);
    connect(settingsDialog, &DlgSettings::shortcutsChanged, this, &MainWindow::shortcutsUpdated);

    connect(settingsDialog, &DlgSettings::treatAllSingersAsRegsChanged, this, &MainWindow::treatAllSingersAsRegsChanged);
    connect(settingsDialog, &DlgSettings::videoRenderingChanged, this, [this] {
        const QWidget *windows[] = {this, cdgWindow.get(), m_rotationDisplay.get()};
        for (const auto *window : windows) {
            for (auto *display : window->findChildren<VideoDisplay *>())
                display->update();
        }
    });
    connect(settingsDialog, &DlgSettings::karaokeAutoAdvanceChanged, ui->actionAutoplay_mode, &QAction::setChecked);
    connect(settingsDialog, &DlgSettings::recordingMixLevelsChanged, &audioRecorder, &AudioRecorder::setMixLevels);
    connect(settingsDialog, &DlgSettings::audioOutputRoutingChanged, this, [this] {
        emit audioOutputSelectionChanged();
        const QStringList activeOutputs{m_mediaBackendKar.activeAudioOutputDevice(),
                                        m_mediaBackendBm.activeAudioOutputDevice()};
        for (auto *preview : findChildren<DlgVideoPreview *>())
            preview->validateAudioOutput(activeOutputs);
    });
    const auto setLibraryNormalizationEnabled = [this](bool enabled) {
        if (enabled)
            startLibraryNormalization();
        else
            stopLibraryNormalization();
        updateDatabaseStatus();
    };
    connect(settingsDialog, &DlgSettings::backgroundNormalizationScanChanged, this, setLibraryNormalizationEnabled);
    connect(settingsDialog, &DlgSettings::karaokeNormalizationChanged, this,
            [this, setLibraryNormalizationEnabled](bool enabled) {
        updateNormalizationStatus(enabled);
        setLibraryNormalizationEnabled(enabled);
    });
    connect(settingsDialog, &DlgSettings::audioUseFaderChanged, &m_mediaBackendKar, &MediaBackend::setUseFader);
    connect(settingsDialog, &DlgSettings::audioSilenceDetectChanged, &m_mediaBackendKar,
            &MediaBackend::setUseSilenceDetection);
    connect(settingsDialog, &DlgSettings::audioUseFaderChangedBm, &m_mediaBackendBm, &MediaBackend::setUseFader);
    connect(settingsDialog, &DlgSettings::breakMusicCrossfadeChanged, this, [this](double seconds) {
        m_mediaBackendBm.setBreakMusicCrossfadeSeconds(seconds);
        updateBreakMusicControls();
    });
    connect(settingsDialog, &DlgSettings::applicationFontChanged, &m_itemDelegatePlSongs, &ItemDelegatePlaylistSongs::resizeIconsForFont);
    connect(settingsDialog, &DlgSettings::applicationFontChanged, &m_qDelegate, &ItemDelegateQueueSongs::resizeIconsForFont);
    connect(settingsDialog, &DlgSettings::applicationFontChanged, &m_rotDelegate, &ItemDelegateRotation::resizeIconsForFont);
    connect(settingsDialog, &DlgSettings::applicationFontChanged, &m_karaokeSongsModel, &TableModelKaraokeSongs::resizeIconsForFont);
    connect(settingsDialog, &DlgSettings::applicationFontChanged, &m_qModel, &TableModelQueueSongs::setFont);
    connect(settingsDialog, &DlgSettings::applicationFontChanged, &m_historySongsModel, &TableModelHistorySongs::setFont);
    connect(settingsDialog, &DlgSettings::applicationFontChanged, this, &MainWindow::appFontChanged);
    connect(settingsDialog, &DlgSettings::alertBgColorChanged, cdgWindow.get(), &DlgCdg::alertBgColorChanged);
    connect(settingsDialog, &DlgSettings::alertTxtColorChanged, cdgWindow.get(), &DlgCdg::alertTxtColorChanged);
    connect(settingsDialog, &DlgSettings::bgModeChanged, cdgWindow.get(), &DlgCdg::applyBackgroundImageMode);
    connect(settingsDialog, &DlgSettings::bgSlideShowDirChanged, cdgWindow.get(), &DlgCdg::applyBackgroundImageMode);
    connect(settingsDialog, &DlgSettings::cdgBgImageChanged, cdgWindow.get(), &DlgCdg::applyBackgroundImageMode);
    connect(settingsDialog, &DlgSettings::cdgIdleLogoChanged, cdgWindow.get(), &DlgCdg::applyIdleLogo);
    connect(settingsDialog, &DlgSettings::cdgIdleLogoAppearanceChanged, cdgWindow.get(), &DlgCdg::applyIdleLogoAppearance);
    connect(settingsDialog, &DlgSettings::cdgOffsetsChanged, cdgWindow.get(), &DlgCdg::cdgOffsetsChanged);
    connect(settingsDialog, &DlgSettings::cdgRemainBgColorChanged, cdgWindow->durationWidget(), &TransparentWidget::setBackgroundColor);
    connect(settingsDialog, &DlgSettings::cdgRemainEnabledChanged, cdgWindow->durationWidget(), &TransparentWidget::setVisible);
    connect(settingsDialog, &DlgSettings::cdgRemainFontChanged, cdgWindow->durationWidget(), &TransparentWidget::setTextFont);
    connect(settingsDialog, &DlgSettings::cdgRemainTextColorChanged, cdgWindow->durationWidget(), &TransparentWidget::setTextColor);
    connect(settingsDialog, &DlgSettings::durationPositionReset, cdgWindow->durationWidget(), &TransparentWidget::resetPosition);
    connect(settingsDialog, &DlgSettings::karaokeAAAlertFontChanged, cdgWindow.get(), &DlgCdg::alertFontChanged);
    connect(settingsDialog, &DlgSettings::slideShowIntervalChanged, cdgWindow.get(), &DlgCdg::setSlideshowInterval);
    connect(settingsDialog, &DlgSettings::tickerBgColorChanged, cdgWindow.get(), &DlgCdg::tickerBgColorChanged);
    connect(settingsDialog, &DlgSettings::tickerEnableChanged, cdgWindow.get(), &DlgCdg::tickerEnableChanged);
    connect(settingsDialog, &DlgSettings::tickerEnableChanged, this, &MainWindow::rotationDataChanged);
    connect(settingsDialog, &DlgSettings::tickerFontChanged, cdgWindow.get(), &DlgCdg::tickerFontChanged);
    connect(settingsDialog, &DlgSettings::tickerSpeedChanged, cdgWindow.get(), &DlgCdg::tickerSpeedChanged);
    connect(settingsDialog, &DlgSettings::tickerTextColorChanged, cdgWindow.get(), &DlgCdg::tickerTextColorChanged);
    connect(settingsDialog, &DlgSettings::tickerOutputModeChanged, this, &MainWindow::rotationDataChanged);
    connect(settingsDialog, &DlgSettings::rotationDisplaySettingsChanged,
            m_rotationDisplay.get(), &RotationDisplay::applySettings);
    connect(settingsDialog, &DlgSettings::tickerCustomStringChanged, this, &MainWindow::rotationDataChanged);
    connect(settingsDialog, &DlgSettings::shortcutsChanged, this, &MainWindow::shortcutsUpdated);

    settingsDialog->show();
    if (output)
        settingsDialog->focusAudioOutput(output == &m_mediaBackendBm);
}

void MainWindow::songDroppedOnSinger(const int &singerId, const int &songId, const int &dropRow) {
    if (!m_rotModel.index(dropRow, TableModelRotation::COL_ID).isValid())
        return;
    // Append before selecting the row, which requests the destination queue.
    m_qModel.songAddSlot(songId, singerId);
    ui->tableViewRotation->selectRow(dropRow);
}

void MainWindow::tableViewQueueClicked(const QModelIndex &index) {
    if (!index.isValid() || !m_qModel.isQueueReady())
        return;
    const int songId = index.sibling(index.row(), TableModelQueueSongs::COL_ID).data().toInt();
    if (index.column() == TableModelQueueSongs::COL_PATH) {
        if ((m_settings.showQueueRemovalWarning()) &&
            (!m_qModel.getPlayed(songId))) {
            QMessageBox msgBox(this);
            auto *cb = new QCheckBox("Show this warning in the future");
            cb->setChecked(m_settings.showQueueRemovalWarning());
            msgBox.setIcon(QMessageBox::Warning);
            msgBox.setText("Removing un-played song from queue");
            msgBox.setInformativeText("This song has not been played yet, are you sure you want to remove it?");
            QPushButton *yesButton = msgBox.addButton(QMessageBox::Yes);
            msgBox.addButton(QMessageBox::Cancel);
            msgBox.setCheckBox(cb);
            connect(cb, &QCheckBox::toggled, &m_settings, &Settings::setShowQueueRemovalWarning);
            msgBox.exec();
            if (msgBox.clickedButton() == yesButton) {
                m_qModel.remove(songId);
            }
        } else {
            m_qModel.remove(songId);
        }
    }
}

void MainWindow::clearRotation() {
    if (m_testMode) {
        m_settings.setCurrentRotationPosition(-1);
        m_rotModel.clearRotation();
        m_rotDelegate.setCurrentSinger(-1);
        m_qModel.loadSinger(-1);
        return;
    }
    QMessageBox msgBox;
    msgBox.setText("Are you sure?");
    msgBox.setInformativeText(tr("This will clear all active and paused singers and their queues. This cannot be undone."));
    msgBox.setIcon(QMessageBox::Warning);
    msgBox.addButton(QMessageBox::Cancel);
    QPushButton *yesButton = msgBox.addButton(QMessageBox::Yes);
    msgBox.exec();
    if (msgBox.clickedButton() == yesButton) {
        m_settings.setCurrentRotationPosition(-1);
        m_rotModel.clearRotation();
        m_rotDelegate.setCurrentSinger(-1);
        m_qModel.loadSinger(-1);
    }
}

void MainWindow::clearSingerQueue() {
    if (m_testMode) {
        m_qModel.removeAll();
        return;
    }
    QMessageBox msgBox;
    msgBox.setText("Are you sure?");
    msgBox.setInformativeText(
            "This action will clear all queued songs for the selected singer.  If the singer is a regular singer, it will delete their saved regular songs as well! This operation can not be undone.");
    msgBox.setIcon(QMessageBox::Warning);
    msgBox.addButton(QMessageBox::Cancel);
    QPushButton *yesButton = msgBox.addButton(QMessageBox::Yes);
    msgBox.exec();
    if (msgBox.clickedButton() == yesButton) {
        m_qModel.removeAll();
    }
}

void MainWindow::spinBoxKeyValueChanged(const int &arg1) {
    m_mediaBackendKar.setPitchShift(arg1);
    if (arg1 > 0)
        ui->spinBoxKey->setPrefix("+");
    else
        ui->spinBoxKey->setPrefix("");
    QTimer::singleShot(20, [&]() {
        ui->spinBoxKey->findChild<QLineEdit *>()->deselect();
    });
}

void MainWindow::karaokeMediaBackend_positionChanged(const qint64 &position) {
    if (m_mediaBackendKar.state() == MediaBackend::PlayingState) {
        if (!m_sliderPositionPressed) {
            ui->sliderProgress->setMaximum((int) m_mediaBackendKar.duration());
            ui->sliderProgress->setValue((int) position);
        }
        ui->labelElapsedTime->setText(MediaBackend::msToMMSS(position));
        ui->labelRemainTime->setText(MediaBackend::msToMMSS(m_mediaBackendKar.duration() - position));
        m_rotModel.setCurRemainSecs((int) (m_mediaBackendKar.duration() - position) / 1000);
    }
}

void MainWindow::karaokeMediaBackend_durationChanged(const qint64 &duration) {
    ui->labelTotalTime->setText(MediaBackend::msToMMSS(duration));
}

void MainWindow::karaokeMediaBackend_stateChanged(const MediaBackend::State &state) {
    if (m_shuttingDown)
        return;
    if (state == MediaBackend::PlayingState && !m_karaokePlaybackActive && !m_startingKaraokePlayback)
        return;
    if (state == MediaBackend::StoppedState) {
        m_rotModel.setPlaybackActive(false);
        m_rotModel.setCurRemainSecs(0);
        m_rotationDisplay->setCurrentSinger(-1, {});
        m_playingQueueSongId = -1;
        m_analyticsTab->setPlayingQueueId(0);
        audioRecorder.stop();
        if (discardKaraokeStart() && !m_pendingKaraokePlayback)
            restoreBreakMusicVolume();
        m_logger->info("{} MainWindow - audio backend state is now STOPPED", m_loggingPrefix);
        // Duration queries can reset the label before a terminal state arrives.
        // Process each real playback stop once; ignore startup/cleanup messages.
        if (!m_karaokePlaybackActive)
            return;
        m_karaokePlaybackActive = false;
        if (std::exchange(m_analyticsTrackPlaying, false)) {
            m_analyticsPreviousEndedAt = QDateTime::currentDateTime();
            m_analyticsGapTimer.start();
        }
        m_logger->info("{} KAudio entered StoppedState", m_loggingPrefix);
        setKaraokeNowPlaying(false);
        ui->labelElapsedTime->setText("0:00");
        ui->labelRemainTime->setText("0:00");
        ui->labelTotalTime->setText("0:00");
        ui->sliderProgress->setValue(0);
        ui->spinBoxTempo->setValue(100);
        ui->spinBoxKey->setValue(0);
        ui->pushButtonKeyDn->setEnabled(false);
        ui->pushButtonKeyUp->setEnabled(false);
        ui->pushButtonTempoDn->setEnabled(false);
        ui->pushButtonTempoUp->setEnabled(false);
        if (m_pendingKaraokePlayback)
            return;
        restoreBreakMusicVolume();
        if (m_settings.rotationAltSortOrder()) {
            const auto completedSinger = m_rotModel.getSinger(m_rotModel.currentSinger());
            if (completedSinger.isValid())
                m_rotModel.singerMove(completedSinger.position, static_cast<int>(m_rotModel.singerCount() - 1));
            m_rotModel.setCurrentSinger(-1);
            m_rotDelegate.setCurrentSinger(-1);
            ui->tableViewRotation->clearSelection();
            if (m_rotModel.singerCount() > 0)
                ui->tableViewRotation->selectRow(0);
            m_rotModel.setCurRemainSecs(0);
        }
        if (m_settings.karaokeAutoAdvance()) {
            m_logger->info("{}  - Karaoke Autoplay is enabled", m_loggingPrefix);
            if (m_kAASkip) {
                m_kAASkip = false;
                m_logger->info("{}  - Karaoke Autoplay set to skip, bailing out", m_loggingPrefix);
            } else {
                if (!updateKaraokeAutoAdvanceTarget())
                    m_logger->info("{} KaraokeAA - No more songs to play, giving up", m_loggingPrefix);
                else {
                    const auto nextSinger = m_rotModel.getSinger(m_kAANextSinger);
                    m_logger->info("{} KaraokeAA - Will play: {} - {}", m_loggingPrefix,
                                   nextSinger.name.toStdString(), m_kAANextSongPath.toStdString());
                    m_logger->info("{} KaraokeAA - Starting {} second timer", m_loggingPrefix,
                                   m_settings.karaokeAATimeout());
                    m_timerKaraokeAA.start(m_settings.karaokeAATimeout() * 1000);
                    updateAutoplayStatus();
                    cdgWindow->setCountdownSecs(m_settings.karaokeAATimeout());
                    cdgWindow->showAlert(true);
                }
            }
        }
    }
    if (state == MediaBackend::EndOfMediaState) {
        m_logger->info("{} KAudio entered EndOfMediaState", m_loggingPrefix);
        audioRecorder.stop();
//        ipcClient->send_MessageToServer(KhIPCClient::CMD_FADE_IN);
        //m_mediaBackendBm.setVideoEnabled(true);
        m_mediaBackendKar.stop(true);
        if (!m_pendingKaraokePlayback)
            restoreBreakMusicVolume();
    }
    if (state == MediaBackend::PausedState) {
        m_logger->info("{} KAudio entered PausedState", m_loggingPrefix);
        audioRecorder.pause();
    }
    if (state == MediaBackend::PlayingState) {
        const bool resumed = std::exchange(m_karaokePlaybackActive, true);
        m_rotModel.setCurRemainSecs(qMax<qint64>(0, m_mediaBackendKar.duration() - m_mediaBackendKar.position()) / 1000);
        m_rotModel.setPlaybackActive(true);
        if (auto started = std::exchange(m_startingKaraokePlayback, std::nullopt)) {
            m_playingQueueSongId = started->song.id;
            m_analyticsTab->setPlayingQueueId(m_playingQueueSongId);
            recordKaraokeStart(*started);
        }
        if (resumed)
            audioRecorder.unpause();
        else if (!m_pendingKaraokePlayback)
            audioRecorder.record(m_curSinger, m_curArtist, m_curTitle);
        m_logger->info("{} KAudio entered PlayingState", m_loggingPrefix);
        //m_mediaBackendBm.setVideoEnabled(false);
        ui->pushButtonKeyUp->setEnabled(true);
        ui->pushButtonKeyDn->setEnabled(true);
        ui->pushButtonTempoDn->setEnabled(true);
        ui->pushButtonTempoUp->setEnabled(true);
    }
    if (state == MediaBackend::UnknownState) {
        m_logger->info("{} KAudio entered UnknownState", m_loggingPrefix);
    }
    rotationDataChanged();
}

void MainWindow::sfxAudioBackend_positionChanged(const qint64 &position)
{
    if (ui->sliderSfxPos->isSliderDown())
        return;
    const QSignalBlocker blocker(ui->sliderSfxPos);
    ui->sliderSfxPos->setValue(static_cast<int>(std::clamp<qint64>(position, 0, ui->sliderSfxPos->maximum())));
}

void MainWindow::sfxAudioBackend_durationChanged(const qint64 &duration)
{
    const QSignalBlocker blocker(ui->sliderSfxPos);
    const int maximum = static_cast<int>(std::clamp<qint64>(duration, 0, std::numeric_limits<int>::max()));
    ui->sliderSfxPos->setMaximum(maximum);
    ui->sliderSfxPos->setEnabled(maximum > 0 && m_playingSoundRow >= 0);
}

void MainWindow::sfxAudioBackend_stateChanged(const MediaBackend::State &state)
{
    if (state == MediaBackend::EndOfMediaState) {
        stopSfxPlayback();
    } else if (state == MediaBackend::StoppedState || state == MediaBackend::UnknownState) {
        m_playingSoundRow = -1;
        m_soundsGrid->setPlayingRow(-1);
        ui->btnSfxStop->setEnabled(false);
        sfxAudioBackend_durationChanged(0);
    } else if (state == MediaBackend::PlayingState) {
        sfxAudioBackend_durationChanged(m_mediaBackendSfx.duration());
    }
}

void MainWindow::hasActiveVideoChanged() {
    // Each backend owns its frames. A change in routing only switches visibility.
    if (m_timerKaraokeAA.isActive() && m_settings.karaokeAAAlertEnabled())
        return;
    if (m_bmHasActiveVideo && !m_kHasActiveVideo) {
        cdgWindow->getVideoDisplay()->hide();
        cdgWindow->getVideoDisplayBm()->show();
    } else {
        cdgWindow->getVideoDisplay()->show();
        cdgWindow->getVideoDisplayBm()->hide();
    }
    updateMainWindowVideoPreview(m_settings.showMainWindowVideo());
}

void MainWindow::updateMainWindowVideoPreview(bool visible)
{
    const bool showBreakMusic = m_bmHasActiveVideo && !m_kHasActiveVideo;
    ui->videoPreview->setVisible(visible && !showBreakMusic);
    ui->videoPreviewBm->setVisible(visible && showBreakMusic);
}

void MainWindow::rotationDataChanged() {
    if (m_shuttingDown)
        return;
    const auto pausedCount = m_rotModel.pausedSingers().size();
    const auto pausedLabel = tr("Paused singers (%1)").arg(pausedCount);
    ui->buttonPausedSingers->setToolTip(pausedLabel);
    ui->buttonPausedSingers->setAccessibleName(pausedLabel);
    if (m_timerKaraokeAA.isActive()) {
        if (!updateKaraokeAutoAdvanceTarget()) {
            m_timerKaraokeAA.stop();
            cdgWindow->showAlert(false);
        }
        updateAutoplayStatus();
    }
    m_logger->trace("{} [{}] Called", m_loggingPrefix, __func__);
    auto st = std::chrono::high_resolution_clock::now();
    if (m_settings.rotationShowNextSong())
        autosizeRotationCols();
    updateRotationDuration();
    QString sep = "•";
    requestsDialog->rotationChanged();
    m_labelSingerCount.setText(tr("Singers: %1 (%2 paused)").arg(m_rotModel.singerCount()).arg(pausedCount));
    QString tickerText;
    if (m_settings.tickerCustomString() != "") {
        tickerText += m_settings.tickerCustomString() + " " + sep + " ";
        QString cs = m_rotModel.getSinger(m_rotModel.currentSinger()).name;
        int nsPos;
        if (cs == "") {
            cs = m_rotModel.getSingerAtPosition(0).name;
            if (cs == "")
                cs = "[nobody]";
            nsPos = 0;
        } else
            nsPos = m_rotModel.getSinger(m_rotModel.currentSinger()).position;
        QString ns = "[nobody]";
        if (m_rotModel.singerCount() > 0) {
            if (nsPos + 1 < m_rotModel.singerCount())
                nsPos++;
            else
                nsPos = 0;
            ns = m_rotModel.getSingerAtPosition(nsPos).name;
        }
        tickerText.replace("%cs", cs);
        tickerText.replace("%ns", ns);
        tickerText.replace("%rc", QString::number(m_rotModel.singerCount()));
        const bool hasSong = ui->nowPlayingTitleStack->currentWidget() == ui->labelTitle;
        const auto noSong = QStringLiteral("None");
        const auto &artist = hasSong ? m_curArtist : noSong;
        const auto &title = hasSong ? m_curTitle : noSong;
        tickerText.replace("%curSong", hasSong ? artist + " - " + title : noSong);
        tickerText.replace("%m_curArtist", artist);
        tickerText.replace("%m_curTitle", title);
        tickerText.replace("%m_curSinger", cs);
        tickerText.replace("%nextSinger", ns);

    }
    if (m_settings.tickerShowRotationInfo()) {
        tickerText += "Singers: ";
        tickerText += QString::number(m_rotModel.singerCount());
        tickerText += " " + sep + " Current: ";
        int displayPos;
        QString curSingerName = m_rotModel.getSinger(m_rotModel.currentSinger()).name;
        if (m_rotModel.currentSinger() < 0)
            curSingerName = "None";
        if (curSingerName != "") {
            tickerText += curSingerName;
            displayPos = m_rotModel.getSinger(m_rotModel.currentSinger()).position;
        } else {
            tickerText += "None ";
            displayPos = -1;
        }
        int listSize;
        if (m_settings.tickerFullRotation() || (m_rotModel.singerCount() < m_settings.tickerShowNumSingers())) {
            if (curSingerName == "")
                listSize = static_cast<int>(m_rotModel.singerCount());
            else
                listSize = static_cast<int>(m_rotModel.singerCount() - 1);
            if (listSize > 0)
                tickerText += " " + sep + " Upcoming: ";
        } else {
            listSize = m_settings.tickerShowNumSingers();
            tickerText += " " + sep + " Next ";
            tickerText += QString::number(m_settings.tickerShowNumSingers());
            tickerText += " Singers: ";
        }
        for (int i = 0; i < listSize; i++) {
            if (displayPos + 1 < m_rotModel.singerCount())
                displayPos++;
            else
                displayPos = 0;
            tickerText += QString::number(i + 1);
            tickerText += ") ";
            tickerText += m_rotModel.getSingerAtPosition(displayPos).name;
            if (i < listSize - 1)
                tickerText += " ";
        }
    }
    cdgWindow->setTickerText(tickerText);

    m_logger->trace("{} [{}] finished in {}ms",
                    m_loggingPrefix,
                    __func__,
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::high_resolution_clock::now() - st).count()
    );
}

void MainWindow::silenceDetectedKar() {
    m_logger->info("{} Karaoke music silence detected", m_loggingPrefix);
    m_mediaBackendKar.rawStop();
    if (!m_pendingKaraokePlayback)
        restoreBreakMusicVolume();
}

void MainWindow::tableViewDBContextMenuRequested(const QPoint &pos) {
    const auto index = ui->tableViewDB->indexAt(pos);
    if (!index.isValid())
        return;
    const auto song = qvariant_cast<std::shared_ptr<okj::KaraokeSong>>(index.data(Qt::UserRole));
    if (!song)
        return;
    QMenu contextMenu(this);
    addSingerDestinationMenu(contextMenu, tr("Add to Singer"), [this, songId = song->id](int singerId) {
        m_qModel.appendSongForSinger(songId, singerId);
    });
    contextMenu.addAction("Preview", [&]() {
        previewKaraokeSong(song->path);
    });
#ifdef OPENKJ_HAVE_TRACK_KEY
    addEstimateKeyAction(contextMenu, song->path, song->artist, song->title);
#endif
    contextMenu.addSeparator();
    contextMenu.addAction("Edit", [&] () { editSong(song); });
    contextMenu.addAction("Mark bad", [&] () { markSongBad(song); });
    contextMenu.exec(QCursor::pos());
}

#ifdef OPENKJ_HAVE_TRACK_KEY
void MainWindow::addEstimateKeyAction(QMenu &menu, const QString &path, const QString &artist, const QString &title)
{
    auto *action = menu.addAction(tr("Estimate Key"), this, [this, path, artist, title] {
        if (!m_trackKeyDialog)
            m_trackKeyDialog = std::make_unique<DlgTrackKey>(m_database.databaseName(), this);
        m_trackKeyDialog->estimate(path, artist, title);
    });
    action->setEnabled(!path.isEmpty());
}
#endif

void MainWindow::tableViewRotationContextMenuRequested(const QPoint &pos) {
    QModelIndex index = ui->tableViewRotation->indexAt(pos);
    if (index.isValid()) {
        m_rtClickRotationSingerId = index.data(Qt::UserRole).toInt();
        QMenu contextMenu(this);
        if (ui->tableViewRotation->selectionModel()->selectedRows().size() > 1) {
            contextMenu.addAction("Delete", &m_scutDeleteSinger, &QShortcut::activated);
        } else {
            contextMenu.addAction("Rename", this, &MainWindow::renameSinger);
            const int singerId = m_rtClickRotationSingerId;
            auto *pause = contextMenu.addAction(tr("Pause Singer"), this, [this, singerId] {
                setSingerPaused(singerId, true);
            });
            pause->setEnabled(canPauseSinger(singerId));
            contextMenu.addAction("Set as top of rotation", [&]() {
                m_rotModel.setRotationTopSingerId(m_rtClickRotationSingerId);
            });
        }
        contextMenu.exec(QCursor::pos());
    }
}

bool MainWindow::canPauseSinger(int singerId) const
{
    return singerId > 0 && m_singerPausePending < 0 && m_rotModel.getSinger(singerId).isValid() &&
           !(m_karaokePlaybackActive && m_rotModel.currentSinger() == singerId) &&
           !(m_mediaPreparationCancelled && m_preparingSingerId == singerId) &&
           !(m_startingKaraokePlayback && m_startingKaraokePlayback->song.singerId == singerId) &&
           !(m_pendingKaraokePlayback && m_pendingKaraokePlayback->song.singerId == singerId);
}

void MainWindow::setSingerPaused(int singerId, bool paused, bool upNext)
{
    if (m_singerPausePending >= 0 || (paused && !canPauseSinger(singerId)))
        return;

    const int anchorId = paused ? -1 : m_rotModel.resumeAfterSingerId(upNext);
    m_singerPausePending = singerId;
    QMetaObject::invokeMethod(m_dbWorker, [worker = m_dbWorker, singerId, paused, anchorId] {
        worker->setSingerPaused(singerId, paused, anchorId);
    }, Qt::QueuedConnection);
}

void MainWindow::showPausedSingers()
{
    if (m_pausedSingersDialog) {
        m_pausedSingersDialog->raise();
        m_pausedSingersDialog->activateWindow();
        return;
    }
    auto *dialog = new QDialog(this);
    m_pausedSingersDialog = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Paused Singers"));
    auto *layout = new QVBoxLayout(dialog);
    auto *list = new QTableWidget(0, 3, dialog);
    list->horizontalHeader()->hide();
    list->verticalHeader()->hide();
    list->setShowGrid(false);
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setSelectionBehavior(QAbstractItemView::SelectRows);
    list->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    list->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    list->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    list->setAccessibleName(tr("Paused singers"));
    auto *empty = new QLabel(tr("No singers are paused."), dialog);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *upNext = new QCheckBox(tr("Up Next"), dialog);
    auto *actions = new QHBoxLayout;
    actions->addWidget(upNext);
    actions->addStretch();
    actions->addWidget(buttons);
    layout->addWidget(list);
    layout->addWidget(empty);
    layout->addLayout(actions);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    const auto refresh = [this, dialog, list, empty, upNext] {
        const auto *current = list->item(list->currentRow(), 0);
        const int selected = current ? current->data(Qt::UserRole).toInt() : -1;
        const QString theme = m_settings.theme() == 1 ? ":/theme/Icons/okjbreeze-dark/actions/16/"
                                                     : ":/theme/Icons/okjbreeze/actions/16/";
        const QIcon playIcon(theme + "media-playback-start.svg");
        const QIcon deleteIcon(theme + "edit-delete.svg");
        const int size = QFontMetrics(m_settings.applicationFont()).height();
        list->setRowCount(0);
        for (const auto &singer : m_rotModel.pausedSingers()) {
            const int row = list->rowCount();
            list->insertRow(row);
            auto *item = new QTableWidgetItem(tr("%1  (%n song(s) remaining)", nullptr, singer.numSongsUnsung())
                                              .arg(singer.name));
            item->setData(Qt::UserRole, singer.id);
            item->setToolTip(item->text());
            list->setItem(row, 0, item);
            if (singer.id == selected)
                list->setCurrentCell(row, 0);

            const auto addAction = [&](int column, const QIcon &icon, const QString &label) {
                auto *button = new QToolButton(list);
                button->setAutoRaise(true);
                button->setIcon(icon);
                button->setIconSize(QSize(size, size));
                button->setMinimumHeight(button->sizeHint().height() + 6);
                button->setToolTip(label);
                button->setAccessibleName(label);
                list->setCellWidget(row, column, button);
                return button;
            };
            auto *resume = addAction(1, playIcon, tr("Resume %1").arg(singer.name));
            auto *remove = addAction(2, deleteIcon, tr("Delete %1").arg(singer.name));
            connect(resume, &QToolButton::clicked, dialog, [this, list, upNext, id = singer.id] {
                setSingerPaused(id, false, upNext->isChecked());
                list->setEnabled(false);
            });
            connect(remove, &QToolButton::clicked, dialog, [this, dialog, list, id = singer.id] {
                if (!confirmSingerRemoval(dialog) || m_singerPausePending >= 0)
                    return;
                m_singerPausePending = id;
                list->setEnabled(false);
                QMetaObject::invokeMethod(m_dbWorker, [worker = m_dbWorker, id] {
                    worker->deletePausedSinger(id);
                }, Qt::QueuedConnection);
            });
        }
        if (list->currentRow() < 0 && list->rowCount())
            list->setCurrentCell(0, 0);
        empty->setVisible(list->rowCount() == 0);
        list->setEnabled(m_singerPausePending < 0);
    };
    connect(&m_rotModel, &TableModelRotation::rotationModified, dialog, refresh);
    connect(m_dbWorker, &DatabaseWorker::singerPauseFinished, dialog, [list] { list->setEnabled(true); });
    refresh();
    dialog->resize(420, 420);
    dialog->show();
}

void MainWindow::renameSinger() {
    bool ok;
    QString currentName = m_rotModel.getSinger(m_rtClickRotationSingerId).name;
    QString name = QInputDialog::getText(this, "Rename singer", "New name:", QLineEdit::Normal, currentName, &ok);
    if (ok && !name.isEmpty()) {
        if ((name.toLower() == currentName.toLower() && name != currentName) || !m_rotModel.singerExists(name)) {
            m_rotModel.singerSetName(m_rtClickRotationSingerId, name);
        } else if (m_rotModel.singerExists(name)) {
            QMessageBox::warning(this, "Singer exists!", "A singer named " + name +
                                                         " already exists. Please choose a unique name and try again. The operation has been cancelled.",
                                 QMessageBox::Ok);
        }

    }
}

void MainWindow::tableViewBmPlaylistContextMenu([[maybe_unused]]const QPoint &pos) {
    QMenu contextMenu(this);
    contextMenu.addAction("Delete", &m_scutDeletePlSong, &QShortcut::activated);
    contextMenu.exec(QCursor::pos());
}

void MainWindow::tableViewQueueContextMenuRequested(const QPoint &pos) {
    int selCount = ui->tableViewQueue->selectionModel()->selectedRows().size();
    if (selCount <= 1) {
        QModelIndex index = ui->tableViewQueue->indexAt(pos);
        if (index.isValid()) {
            const auto song = qvariant_cast<okj::QueueSong>(index.data(Qt::UserRole));
            m_dbRtClickFile = song.path;
            m_rtClickQueueSongId = song.id;
            dlgKeyChange->setActiveSong(m_rtClickQueueSongId);
            QMenu contextMenu(this);
            contextMenu.addAction("Preview", this, [this, path = song.path] {
                previewKaraokeSong(path);
            });
            contextMenu.addSeparator();
#ifdef OPENKJ_HAVE_TRACK_KEY
            addEstimateKeyAction(contextMenu, song.path, song.artist, song.title);
#endif
            contextMenu.addAction("Set Key Change", this, &MainWindow::setKeyChange);
            contextMenu.addAction("Toggle played", this, &MainWindow::toggleQueuePlayed);
            addQueueSongTransferMenu(contextMenu, song);
            contextMenu.addSeparator();
            contextMenu.addAction("Delete", &m_scutDeleteSong, &QShortcut::activated);
            contextMenu.exec(QCursor::pos());
        }
    } else if (selCount > 1) {
        QMenu contextMenu(this);
        contextMenu.addAction("Set Played", this, &MainWindow::setMultiPlayed);
        contextMenu.addAction("Set Unplayed", this, &MainWindow::setMultiUnplayed);
        contextMenu.addSeparator();
        contextMenu.addAction("Delete", &m_scutDeleteSong, &QShortcut::activated);

        contextMenu.exec(QCursor::pos());
    }
}

bool MainWindow::canTransferQueueSong(int queueSongId) const
{
    return queueSongId > 0 && queueSongId != m_playingQueueSongId &&
           !m_pendingQueueSongTransfers.contains(queueSongId) &&
           !(m_mediaPreparationCancelled && m_preparingQueueSongId == queueSongId) &&
           !(m_startingKaraokePlayback && m_startingKaraokePlayback->song.id == queueSongId) &&
           !(m_pendingKaraokePlayback && m_pendingKaraokePlayback->song.id == queueSongId);
}

void MainWindow::addQueueSongTransferMenu(QMenu &menu, const okj::QueueSong &song)
{
    const auto title = tr("Move to Singer");
    if (!canTransferQueueSong(song.id)) {
        menu.addMenu(title)->setEnabled(false);
        return;
    }

    addSingerDestinationMenu(menu, title, [this, sourceId = song.singerId, songId = song.id](int destinationId) {
        if (!canTransferQueueSong(songId))
            return;
        m_pendingQueueSongTransfers.insert(songId);
        QMetaObject::invokeMethod(m_dbWorker, [worker = m_dbWorker, sourceId, destinationId, songId] {
            worker->transferQueueSong(sourceId, destinationId, songId);
        }, Qt::QueuedConnection);
    }, song.singerId);
}

void MainWindow::addSingerDestinationMenu(QMenu &menu, const QString &title,
                                          const std::function<void(int)> &chooseSinger, int excludedSingerId)
{
    auto *destinations = menu.addMenu(title);
    const auto addDestination = [this, &chooseSinger](QMenu &targetMenu, const okj::RotationSinger &singer) {
        auto label = singer.name;
        label.replace(u'&', QStringLiteral("&&"));
        targetMenu.addAction(label, this, [chooseSinger, singerId = singer.id] {
            chooseSinger(singerId);
        });
    };
    for (int row = 0; row < m_rotModel.rowCount({}); ++row) {
        const auto &singer = m_rotModel.getSingerAtPosition(row);
        if (singer.id != excludedSingerId)
            addDestination(*destinations, singer);
    }
    QMenu *paused = nullptr;
    for (const auto &singer : m_rotModel.pausedSingers()) {
        if (singer.id == excludedSingerId)
            continue;
        if (!paused)
            paused = destinations->addMenu(tr("Paused Singers"));
        addDestination(*paused, singer);
    }
    destinations->setEnabled(!destinations->isEmpty());
}

void MainWindow::sliderProgressPressed() {
    m_sliderPositionPressed = true;
}

void MainWindow::sliderProgressReleased() {
    m_mediaBackendKar.setPosition(ui->sliderProgress->value());
    m_sliderPositionPressed = false;
}

void MainWindow::setKeyChange() {
    dlgKeyChange->show();
}

void MainWindow::toggleQueuePlayed() {
    m_qModel.setPlayed(m_rtClickQueueSongId, !m_qModel.getPlayed(m_rtClickQueueSongId));
    updateRotationDuration();
}

void MainWindow::previewKaraokeSong(const QString &path) {
    if (path.isEmpty())
        return;
    auto *videoPreview = new DlgVideoPreview(path, this,
        {m_mediaBackendKar.activeAudioOutputDevice(), m_mediaBackendBm.activeAudioOutputDevice()});
    if (m_testMode)
        videoPreview->setPlaybackTimeLimit(3);
    videoPreview->setAttribute(Qt::WA_DeleteOnClose);
    videoPreview->show();
}

void MainWindow::editSong(const std::shared_ptr<okj::KaraokeSong>& song) {
    const int songId = song->id;
    const QString originalPath = song->path;
    const QString artist = song->artist;
    const QString title = song->title;
    const QString discId = song->songid;
    TableModelKaraokeSourceDirs model;
    const SourceDir sourceDir = model.getDirByPath(originalPath);
    const auto pattern = sourceDir.getPattern();
    const bool showSongId = pattern != SourceDir::AT && pattern != SourceDir::TA;
    const bool allowRename = sourceDir.getIndex() != -1 &&
                             pattern != SourceDir::CUSTOM && pattern != SourceDir::METADATA;
    if (sourceDir.getIndex() == -1) {
        QMessageBox::warning(this, tr("Song folder is not configured"),
                             tr("Add the file's source folder in the database settings to rename it."));
    }

    DlgEditSong dialog(artist, title, discId, showSongId, allowRename, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    okj::SongEdit edit{dialog.artist(), dialog.title(), dialog.songId(), {}};
    if (artist == edit.artist && title == edit.title && discId == edit.discId)
        return;
    if (dialog.renameFile()) {
        switch (pattern) {
        case SourceDir::SAT: edit.filenameBase = edit.discId + " - " + edit.artist + " - " + edit.title; break;
        case SourceDir::STA: edit.filenameBase = edit.discId + " - " + edit.title + " - " + edit.artist; break;
        case SourceDir::ATS: edit.filenameBase = edit.artist + " - " + edit.title + " - " + edit.discId; break;
        case SourceDir::TAS: edit.filenameBase = edit.title + " - " + edit.artist + " - " + edit.discId; break;
        case SourceDir::S_T_A: edit.filenameBase = edit.discId + '_' + edit.title + '_' + edit.artist; break;
        case SourceDir::AT: edit.filenameBase = edit.artist + " - " + edit.title; break;
        case SourceDir::TA: edit.filenameBase = edit.title + " - " + edit.artist; break;
        case SourceDir::CUSTOM:
        case SourceDir::METADATA:
            QMessageBox::warning(this, tr("Unable to rename file"),
                                 tr("This source folder's naming pattern does not support renaming."));
            return;
        }
    }

    bool historyConflict = false;
    const auto error = okj::saveSongEdit(m_database, songId, originalPath, edit, nullptr, &historyConflict);
    if (!error.isEmpty()) {
        m_logger->error("{} Song edit failed: {}", m_loggingPrefix, error.toStdString());
        QMessageBox message(QMessageBox::Warning, tr("Song edit failed"), tr("Could not save the song edit."),
                            QMessageBox::Ok, this);
        message.setTextFormat(Qt::PlainText);
        message.setInformativeText(error);
        message.exec();
        return;
    }

    refreshLibrarySong(songId);
    m_libraryTab->invalidate();
    if (dialog.renameFile()) {
        m_qModel.loadSinger(m_qModel.getSingerId());
        m_rotModel.loadData();
        m_historySongsModel.loadSinger(m_historySongsModel.currentSingerName());
    }
    QString message = tr("The song edit was saved.");
    if (historyConflict)
        message += tr("\n\nSome singers already had history under the new filename. "
                      "Their earlier entries still use the old filename to preserve saved keys and play counts.");
    QMessageBox::information(this, tr("Edit successful"), message);
}

void MainWindow::markSongBad(const std::shared_ptr<okj::KaraokeSong>& song) {
    QMessageBox msgBox(this);
    msgBox.setWindowTitle("Mark song as bad?");
    msgBox.setText("Would you like to mark the song as bad or remove its files?");
    msgBox.setIcon(QMessageBox::Question);
    msgBox.setInformativeText(song->path);
    auto markBadButton = msgBox.addButton(tr("Mark Bad"), QMessageBox::ActionRole);
    auto removeFileButton = msgBox.addButton(tr("Move to Trash…"), QMessageBox::ActionRole);
    msgBox.addButton(QMessageBox::Cancel);
    msgBox.exec();
    if (msgBox.clickedButton() == markBadButton) {
        const auto error = okj::markLibraryTrackBad(m_database, song->id, song->path);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, tr("Could not mark track"), error);
            return;
        }
        refreshLibrarySong(song->id);
        m_libraryTab->invalidate();
        QMessageBox::information(this, tr("Track marked as bad"),
            tr("The track is excluded from karaoke search. You can review and restore it in Library → Problem Files."));
    } else if (msgBox.clickedButton() == removeFileButton) {
        moveLibraryTrackToTrash(song->id, song->path);
    }
}

void MainWindow::moveLibraryTrackToTrash(int songId, QString path)
{
    const auto isInUse = [this, &path] {
        return (path == m_karaokeMediaPath && (m_mediaPreparationCancelled || m_startingKaraokePlayback ||
                    m_karaokePlaybackActive || !m_mediaBackendKar.isPlaybackStopped())) ||
               (m_pendingKaraokePlayback && m_pendingKaraokePlayback->song.path == path);
    };
    const auto showBusy = [this] {
        QMessageBox::information(this, tr("Track in use"), tr("Wait until the track finishes before moving it to the Trash."));
    };
    if (isInUse()) {
        showBusy();
        return;
    }
    const auto paths = okj::songRemovalPaths(path);
    QMessageBox confirm(QMessageBox::Warning, tr("Move track files to Trash"),
        tr("Remove this track from the library and move these files to the Trash? "
           "Any queued or saved regular-singer entries for the track will also be removed. "
           "If Trash is unavailable, the files will be kept under new names in the same folder."),
        QMessageBox::Yes | QMessageBox::Cancel, this);
    confirm.setTextFormat(Qt::PlainText);
    confirm.setInformativeText(paths.join(u'\n'));
    confirm.setDefaultButton(QMessageBox::Cancel);
    if (confirm.exec() != QMessageBox::Yes)
        return;
    if (isInUse()) {
        showBusy();
        return;
    }
    const auto result = okj::removeSongFiles(m_database, songId, path, paths);
    if (!result.error.isEmpty()) {
        QMessageBox error(QMessageBox::Warning, tr("Could not remove song"), result.error, QMessageBox::Ok, this);
        error.setTextFormat(Qt::PlainText);
        error.exec();
        return;
    }
    databaseUpdated();
    m_qModel.loadSinger(m_qModel.getSingerId());
    m_rotModel.loadData();
    if (!result.retainedFiles.isEmpty()) {
        QMessageBox retained(QMessageBox::Information, tr("Song removed from library"),
            tr("Trash was unavailable. The following files were kept for recovery:"),
            QMessageBox::Ok, this);
        retained.setTextFormat(Qt::PlainText);
        retained.setInformativeText(result.retainedFiles.join(u'\n'));
        retained.exec();
    }
}

void MainWindow::karaokeAATimerTimeout() {
    const auto next = m_rotModel.nextSinger();
    if ((m_singerPausePending > 0 && next.id == m_singerPausePending) ||
        m_pendingQueueSongTransfers.contains(next.nextSongQueueId())) {
        m_timerKaraokeAA.start(100);
        return;
    }
    m_logger->info("{} KaraokeAA - timer timeout", m_loggingPrefix);
    m_timerKaraokeAA.stop();
    updateAutoplayStatus();
    cdgWindow->showAlert(false);
    if (m_kAASkip || !m_settings.karaokeAutoAdvance()) {
        m_logger->info("{} KaraokeAA - Countdown cancelled", m_loggingPrefix);
        m_kAASkip = false;
    } else {
        requestRotationSong(next, InterruptionWarning::Never, false);
    }
}

void MainWindow::timerButtonFlashTimeout() {
    static QString normalSS = " \
        QPushButton { \
            border: 2px solid #8f8f91; \
            border-radius: 6px; \
            background-color: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1, stop: 0 #f6f7fa, stop: 1 #dadbde); \
            min-width: 80px; \
            padding-left: 5px; \
            padding-right: 5px; \
            padding-top: 3px; \
            padding-bottom: 3px; \
        } \
        QPushButton:pressed { \
            background-color: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1, stop: 0 #dadbde, stop: 1 #f6f7fa); \
        } \
        QPushButton:flat { \
            border: none; /* no border for a flat push button */ \
        } \
        QPushButton:default { \
            border-color: navy; /* make the default button prominent */ \
        }";

    static QString blinkSS = " \
        QPushButton { \
            border: 2px solid #8f8f91; \
            border-radius: 6px; \
            background-color: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1, stop: 0 #f6f700, stop: 1 #dadb00); \
            min-width: 80px; \
            padding-left: 5px; \
            padding-right: 5px; \
            padding-top: 3px; \
            padding-bottom: 3px; \
        } \
        QPushButton:pressed { \
            background-color: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1, stop: 0 #dadbde, stop: 1 #f6f7fa); \
        } \
        QPushButton:flat { \
            border: none; /* no border for a flat push button */ \
        } \
        QPushButton:default { \
            border-color: navy; /* make the default button prominent */ \
        } \
    ";

    if (requestsDialog->numRequests() > 0) {
        static bool flashed = false;
        if (m_settings.theme() != 0) {
            auto normal = this->palette().button().color();
            auto blink = QColor("yellow");
            auto blinkTxt = QColor("black");
            auto normalTxt = this->palette().buttonText().color();
            auto palette = QPalette(ui->pushButtonIncomingRequests->palette());
            palette.setColor(QPalette::Button, (flashed) ? normal : blink);
            palette.setColor(QPalette::ButtonText, (flashed) ? normalTxt : blinkTxt);
            ui->pushButtonIncomingRequests->setPalette(palette);
            ui->pushButtonIncomingRequests->setText(
                    " Requests (" + QString::number(requestsDialog->numRequests()) + ") ");
            flashed = !flashed;
        } else {
            ui->pushButtonIncomingRequests->setText(
                    " Requests (" + QString::number(requestsDialog->numRequests()) + ") ");
            ui->pushButtonIncomingRequests->setStyleSheet((flashed) ? normalSS : blinkSS);
            flashed = !flashed;
        }
        update();
    } else if (ui->pushButtonIncomingRequests->text() != "Requests") {
        if (m_settings.theme() != 0) {
            ui->pushButtonIncomingRequests->setPalette(this->palette());
            ui->pushButtonIncomingRequests->setText("Requests");
        } else {
            ui->pushButtonIncomingRequests->setStyleSheet(normalSS);
            ui->pushButtonIncomingRequests->setText(" Requests ");
        }
        update();
    }
}

void MainWindow::bmAddPlaylist(const QString &title) {
    if (m_tableModelPlaylists->insertRow(m_tableModelPlaylists->rowCount())) {
        QModelIndex index = m_tableModelPlaylists->index(m_tableModelPlaylists->rowCount() - 1, 1);
        m_tableModelPlaylists->setData(index, title);
        m_tableModelPlaylists->submitAll();
        m_tableModelPlaylists->select();
        ui->comboBoxBmPlaylists->setCurrentIndex(index.row());
    }
}

void MainWindow::bmDbUpdated() {
    if (m_shuttingDown)
        return;
    m_tableModelBreakSongs.loadDatabase();
    ui->actionPlaylistImport->setEnabled(!m_playlistImporter.isRunning());
    ui->actionPlaylistCreateFromFolder->setEnabled(!m_playlistImporter.isRunning());
}

void MainWindow::bmDbCleared() {
    m_playlistImporter.cancel();
    m_logger->info("{} bmDbCleared fired", m_loggingPrefix);
    m_tableModelBreakSongs.loadDatabase();
    bmAddPlaylist("Default");
    ui->comboBoxBmPlaylists->setCurrentIndex(0);
}

void MainWindow::bmMediaStateChanged(const MediaBackend::State &newState) {
    updateBreakMusicControls();
    static MediaBackend::State lastState = MediaBackend::StoppedState;
    if (newState == lastState)
        return;
    lastState = newState;
    switch (newState) {
        case MediaBackend::StoppedState:
            resetBmLabels();
            break;
        case MediaBackend::EndOfMediaState: {
            if (ui->checkBoxBmBreak->isChecked()) {
                ui->checkBoxBmBreak->setChecked(false);
                m_mediaBackendBm.stop(true);
                resetBmLabels();
                return;
            }
            auto plSong = m_tableModelPlaylistSongs.getNextPlSong();
            if (plSong.has_value()) {
                m_mediaBackendBm.setMedia(plSong->get().path);
                m_tableModelPlaylistSongs.setCurrentPosition(m_tableModelPlaylistSongs.getSongPositionById(plSong->get().id));
                m_logger->info("{} Break music auto-advancing to song: {}", m_loggingPrefix,
                               plSong->get().path.toStdString());
                m_mediaBackendBm.stop(true);
                m_mediaBackendBm.play();
            } else {
                m_mediaBackendBm.stop(true);
                resetBmLabels();
            }
            break;
        }
        case MediaBackend::PlayingState: {
            if (const auto current = m_tableModelPlaylistSongs.getCurrentSong()) {
                const auto &song = current->get();
                const auto &title = song.title.isEmpty() ? song.filename : song.title;
                setBmPlayingTitle(song.artist.isEmpty() ? title : song.artist + " - " + title);
            }
            auto plNextSong = m_tableModelPlaylistSongs.getNextPlSong();
            if (!ui->checkBoxBmBreak->isChecked() && plNextSong.has_value())
                ui->labelBmNext->setText(plNextSong->get().artist + " - " + plNextSong->get().title);
            else
                ui->labelBmNext->setText("None - Breaking after current song");
            break;
        }
        case MediaBackend::PausedState:
            break;
        case MediaBackend::UnknownState:
            resetBmLabels();
            break;
    }
}

void MainWindow::bmMediaPositionChanged(const qint64 &position) {
    if (!m_sliderBmPositionPressed) {
        ui->sliderBmPosition->setValue((int) position);
    }
    ui->labelBmPosition->setText(QTime(0, 0, 0, 0).addMSecs((int) position).toString("m:ss"));
    ui->labelBmRemaining->setText(
            QTime(0, 0, 0, 0).addMSecs((int) (m_mediaBackendBm.duration() - position)).toString("m:ss"));
}

void MainWindow::bmMediaDurationChanged(const qint64 &duration) {
    ui->sliderBmPosition->setMaximum((int) duration);
    ui->labelBmDuration->setText(QTime(0, 0, 0, 0).addMSecs((int) duration).toString("m:ss"));
}

void MainWindow::tableViewBmPlaylistClicked(const QModelIndex &index)
{
    if (index.column() == TableModelPlaylistSongs::COL_PATH)
        removeBreakPlaylistRows({index});
}

void MainWindow::removeBreakPlaylistRows(const QModelIndexList &indexes)
{
    if (indexes.isEmpty() || m_playlistImporter.isRunning())
        return;
    QList<int> rows;
    bool containsCurrentSong = false;
    for (const auto &index : indexes) {
        rows.append(index.row());
        containsCurrentSong |= m_tableModelPlaylistSongs.isCurrentlyPlayingSong(index.data(Qt::UserRole).toInt());
    }
    const auto state = m_mediaBackendBm.state();
    if (containsCurrentSong && (state == MediaBackend::PlayingState || state == MediaBackend::PausedState)) {
        QMessageBox::warning(this, tr("Unable to remove"), tr("The current Break Music track cannot be removed while playing or paused."));
        return;
    }
    if (m_tableModelPlaylistSongs.removeSongs(rows) && containsCurrentSong) {
        resetBmLabels();
        checkBoxBmBreakToggled(ui->checkBoxBmBreak->isChecked());
    }
}

void MainWindow::comboBoxBmPlaylistsIndexChanged(const int &index) {
    m_bmCurrentPlaylist = m_tableModelPlaylists->index(index, 0).data().toInt();
    m_tableModelPlaylistSongs.setCurrentPlaylist(m_bmCurrentPlaylist);
    auto nextPlSong = m_tableModelPlaylistSongs.getNextPlSong();
    if (nextPlSong.has_value())
        ui->labelBmNext->setText(nextPlSong->get().artist + " - " + nextPlSong->get().title);
    else
        ui->labelBmNext->setText("None - Breaking after current song");
    ui->tableViewBmPlaylist->clearSelection();
}

void MainWindow::checkBoxBmBreakToggled(const bool &checked)
{
    if (checked) {
        ui->labelBmNext->setText(tr("None - Stopping after current song"));
        return;
    }
    const auto nextSong = m_tableModelPlaylistSongs.getNextPlSong();
    ui->labelBmNext->setText(nextSong ? nextSong->get().artist + " - " + nextSong->get().title
                                     : tr("None - Breaking after current song"));
}

void MainWindow::tableViewBmDbDoubleClicked(const QModelIndex &index)
{
    if (index.isValid() && !m_playlistImporter.isRunning())
        m_tableModelPlaylistSongs.addSong(index.siblingAtColumn(0).data().toInt());
}

void MainWindow::buttonBmStopClicked() {
    m_mediaBackendBm.stop(false);
}

void MainWindow::buttonBmNextClicked() {
    const auto next = m_tableModelPlaylistSongs.getNextPlSong();
    if (next && !m_shuttingDown)
        playBmPlaylistSong(next->get());
}

void MainWindow::toggleBreakMusicPlayback()
{
    if (m_shuttingDown)
        return;
    const auto state = m_mediaBackendBm.state();
    if (state == MediaBackend::PlayingState || state == MediaBackend::PausedState) {
        buttonBmPauseClicked(state == MediaBackend::PlayingState);
        return;
    }
    if (const auto current = m_tableModelPlaylistSongs.getCurrentSong())
        playBmPlaylistSong(current->get());
    else
        buttonBmNextClicked();
}

void MainWindow::playBmPlaylistSong(PlaylistSong song)
{
    // Keep a copy across backend signals that can refresh the playlist.
    m_mediaBackendBm.setMedia(song.path);
    m_tableModelPlaylistSongs.setCurrentPosition(m_tableModelPlaylistSongs.getSongPositionById(song.id));
    ui->buttonBmPause->setChecked(false);
    m_mediaBackendBm.play();
}

void MainWindow::buttonBmCrossfadeClicked() {
    if (m_shuttingDown || m_mediaBackendBm.state() != MediaBackend::PlayingState)
        return;
    const auto durationMs = qRound64(m_settings.breakMusicCrossfadeSeconds() * 1000);
    if (durationMs > 0)
        startNextBmCrossfade(durationMs);
}

void MainWindow::updateBreakMusicControls()
{
    const auto state = m_mediaBackendBm.state();
    const bool playing = state == MediaBackend::PlayingState;
    const bool paused = state == MediaBackend::PausedState;
    const bool active = !m_shuttingDown && (playing || paused);
    const bool hasPlaylistSongs = !m_shuttingDown && m_tableModelPlaylistSongs.rowCount() > 0;
    const bool canCrossfade = !m_shuttingDown && playing &&
                              qRound64(m_settings.breakMusicCrossfadeSeconds() * 1000) > 0;

    ui->buttonBmPause->setChecked(paused);
    ui->buttonBmPause->setEnabled(!m_mediaBackendBm.outputRecoveryPending());
    ui->buttonBmCrossfade->setEnabled(canCrossfade);
    ui->buttonQuickBmPlayPause->setEnabled((active || hasPlaylistSongs) && !m_mediaBackendBm.outputRecoveryPending());
    const auto playPauseIcon = playing ? QStringLiteral("media-playback-pause.svg")
                                       : QStringLiteral("media-playback-start.svg");
    ui->buttonQuickBmPlayPause->setIcon(QIcon(mediaControlIconDirectory(*ui->buttonQuickBmPlayPause) + playPauseIcon));
    const auto playPauseText = playing ? tr("Pause Break Music")
                                      : paused ? tr("Resume Break Music") : tr("Play Break Music");
    ui->buttonQuickBmPlayPause->setToolTip(playPauseText);
    ui->buttonQuickBmPlayPause->setAccessibleName(playPauseText);
    ui->buttonQuickBmStop->setEnabled(active);
    ui->buttonQuickBmNext->setEnabled(hasPlaylistSongs);
    ui->buttonQuickBmCrossfade->setEnabled(canCrossfade && hasPlaylistSongs);
}

void MainWindow::startNextBmCrossfade(qint64 durationMs) {
    const auto next = m_tableModelPlaylistSongs.getNextPlSong();
    if (!next)
        return;
    // Copy before loading: model signals may refresh the playlist.
    const auto song = next->get();
    if (m_mediaBackendBm.crossfadeTo(song.path, durationMs)) {
        m_tableModelPlaylistSongs.setCurrentPosition(m_tableModelPlaylistSongs.getSongPositionById(song.id));
        if (!m_mediaBackendBm.outputRecoveryPending())
            bmMediaStateChanged(MediaBackend::PlayingState);
    }
}

void MainWindow::searchBreakMusic() {
    m_tableModelBreakSongs.search(ui->lineEditBmSearch->text());
}

void MainWindow::tableViewBmPlaylistDoubleClicked(const QModelIndex &index) {
    if (m_mediaBackendBm.state() == MediaBackend::PlayingState || m_mediaBackendBm.state() == MediaBackend::PausedState)
        m_mediaBackendBm.stop(false);
    m_tableModelPlaylistSongs.setCurrentPosition(index.row());
    auto plSong = m_tableModelPlaylistSongs.getCurrentSong();
    if (!plSong.has_value())
        return;
    m_mediaBackendBm.setMedia(plSong->get().path);
    m_mediaBackendBm.play();
}

void MainWindow::buttonBmPauseClicked(const bool &checked) {
    if (m_mediaBackendBm.outputRecoveryPending())
        return;
    if (checked)
        m_mediaBackendBm.pause();
    else
        m_mediaBackendBm.play();
}

bool MainWindow::bmPlaylistExists(const QString &name) {
    for (int i = 0; i < m_tableModelPlaylists->rowCount(); i++) {
        if (m_tableModelPlaylists->index(i, 1).data().toString().toLower() == name.toLower())
            return true;
    }
    return false;
}

void MainWindow::actionDisplayMetadataToggled(const bool &arg1) {
    ui->tableViewBmDb->setColumnHidden(TableModelBreakSongs::COL_ARTIST, !arg1);
    ui->tableViewBmDb->setColumnHidden(TableModelBreakSongs::COL_TITLE, !arg1);
    ui->tableViewBmPlaylist->setColumnHidden(TableModelPlaylistSongs::COL_ARTIST, !arg1);
    ui->tableViewBmPlaylist->setColumnHidden(TableModelPlaylistSongs::COL_TITLE, !arg1);
    m_settings.bmSetShowMetadata(arg1);
    autosizeBmViews();
}

void MainWindow::actionDisplayFilenamesToggled(const bool &arg1) {
    ui->tableViewBmDb->setColumnHidden(TableModelBreakSongs::COL_FILENAME, !arg1);
    ui->tableViewBmPlaylist->setColumnHidden(TableModelPlaylistSongs::COL_FILENAME, !arg1);
    m_settings.bmSetShowFilenames(arg1);
    autosizeBmViews();
}

void MainWindow::actionPlaylistNewTriggered() {
    bool ok;
    QString title = QInputDialog::getText(this, tr("New Playlist"), tr("Playlist title:"), QLineEdit::Normal,
                                          tr("New Playlist"), &ok);
    if (ok && !title.isEmpty()) {
        bmAddPlaylist(title);
    }
}

void MainWindow::actionPlaylistImportTriggered() {
    if (m_playlistImporter.isRunning() || bmDbDialog->isUpdating())
        return;
#ifdef Q_OS_LINUX
    QString importFile = QFileDialog::getOpenFileName(
            this,
            tr("Select playlist to import"),
            QStandardPaths::standardLocations(QStandardPaths::DocumentsLocation).at(0),
            tr("m3u playlist(*.m3u)"),
            nullptr,
            QFileDialog::DontUseNativeDialog
    );
#else
    QString importFile = QFileDialog::getOpenFileName(
            this,
            tr("Select playlist to import"),
            QStandardPaths::standardLocations(QStandardPaths::DocumentsLocation).at(0),
            tr("m3u playlist(*.m3u)"),
            nullptr
    );
#endif
    if (importFile.isEmpty())
        return;
    bool ok = false;
    const auto title = QInputDialog::getText(this, tr("New Playlist"), tr("Playlist title:"),
                                             QLineEdit::Normal, tr("New Playlist"), &ok);
    if (ok && !title.isEmpty())
        startBreakPlaylistImport({.databasePath = m_database.databaseName(), .filename = importFile,
                                  .playlistTitle = title});
}

void MainWindow::actionPlaylistCreateFromFolderTriggered()
{
    if (m_playlistImporter.isRunning() || bmDbDialog->isUpdating())
        return;

    auto startFolder = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    QSqlQuery sources(m_database);
    if (sources.exec("SELECT path FROM bmsrcdirs ORDER BY path LIMIT 1") && sources.next())
        startFolder = sources.value(0).toString();
    sources.finish();

    QFileDialog::Options options = QFileDialog::ShowDirsOnly;
#ifdef Q_OS_LINUX
    options |= QFileDialog::DontUseNativeDialog;
#endif
    const auto folder = QFileDialog::getExistingDirectory(this, tr("Choose a Break Music folder"),
                                                           startFolder, options);
    if (folder.isEmpty())
        return;

    auto folderName = QDir(folder).dirName();
    if (folderName.isEmpty())
        folderName = tr("New Playlist");
    QStringList titles{folderName};
    while (m_tableModelPlaylists->canFetchMore())
        m_tableModelPlaylists->fetchMore();
    for (int row = 0; row < m_tableModelPlaylists->rowCount(); ++row)
        titles.append(m_tableModelPlaylists->index(row, 1).data().toString());
    titles.removeDuplicates();
    bool ok = false;
    const auto title = QInputDialog::getItem(this, tr("Create From Folder"),
        tr("Enter a new playlist name or select a playlist to add to."), titles, 0, true, &ok).trimmed();
    if (ok && !title.isEmpty())
        startBreakPlaylistImport({.databasePath = m_database.databaseName(), .playlistTitle = title,
                                  .libraryFolder = folder});
}

void MainWindow::startBreakPlaylistImport(BreakPlaylistImportRequest request)
{
    if (m_playlistImporter.isRunning() || bmDbDialog->isUpdating())
        return;
    const bool folderImport = !request.libraryFolder.isEmpty();
    QSqlQuery destination(m_database);
    destination.prepare("SELECT playlistid FROM bmplaylists WHERE title=:title COLLATE NOCASE");
    destination.bindValue(":title", request.playlistTitle);
    if (!destination.exec()) {
        QMessageBox::warning(this, tr("Playlist import failed"), destination.lastError().text());
        return;
    }
    if (destination.next())
        request.playlistId = destination.value(0).toInt();
    destination.finish();
    const int selectedAtStart = m_bmCurrentPlaylist;
    auto *progress = new QProgressDialog(folderImport ? tr("Finding tracks in the library…") : tr("Reading playlist…"),
                                         tr("Cancel"), 0, 0, this);
    progress->setWindowTitle(folderImport ? tr("Create From Folder") : tr("Import Playlist"));
    progress->setWindowModality(Qt::NonModal);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    // Wait for the worker's append to reach the model before accepting more edits.
    const QList<QWidget *> widgets{ui->tableViewBmDb, ui->tableViewBmPlaylist,
        ui->btnPlTop, ui->btnPlUp, ui->btnPlDown, ui->btnPlBottom, ui->btnBmPlRandomize, bmDbDialog.get()};
    const QList<QAction *> actions{ui->actionPlaylistImport, ui->actionPlaylistNew,
        ui->actionPlaylistCreateFromFolder, ui->actionPlaylistDelete, ui->actionManage_Break_DB};
    QList<bool> widgetEnabled, actionEnabled;
    for (auto *widget : widgets) {
        widgetEnabled.append(widget->isEnabled());
        widget->setEnabled(false);
    }
    for (auto *action : actions) {
        actionEnabled.append(action->isEnabled());
        action->setEnabled(false);
    }
    connect(progress, &QProgressDialog::canceled, &m_playlistImporter, &BreakPlaylistImporter::cancel);
    connect(&m_playlistImporter, &BreakPlaylistImporter::progressChanged, progress,
            [progress, folderImport](qint64 processed, qint64 total) {
        if (total > 0) {
            const auto limit = std::numeric_limits<int>::max();
            progress->setRange(0, static_cast<int>(std::min<qint64>(total, limit)));
            progress->setValue(static_cast<int>(std::min<qint64>(processed, limit)));
            if (processed == total)
                progress->setLabelText(tr("Saving playlist…"));
            else if (folderImport)
                progress->setLabelText(tr("Adding tracks… %1 of %2").arg(processed).arg(total));
            else
                progress->setLabelText(tr("Reading song metadata… %1 of %2").arg(processed).arg(total));
        }
    });
    connect(&m_playlistImporter, &BreakPlaylistImporter::finished, progress,
            [this, progress, selectedAtStart, folderImport, widgets, actions, widgetEnabled, actionEnabled]
            (const BreakPlaylistImportResult &result) {
        progress->hide();
        progress->deleteLater();
        for (qsizetype index = 0; index < widgets.size(); ++index)
            widgets[index]->setEnabled(widgetEnabled[index]);
        for (qsizetype index = 0; index < actions.size(); ++index)
            actions[index]->setEnabled(actionEnabled[index]);
        tableViewPlaylistSelectionChanged();
        if (m_shuttingDown || result.cancelled)
            return;
        if (!result.error.isEmpty()) {
            QMessageBox::warning(this, tr("Playlist import failed"), result.error);
            return;
        }
        if (folderImport && result.imported == 0) {
            QMessageBox::information(this, tr("Create From Folder"), result.skipped > 0
                ? tr("All matching tracks are already in the playlist.")
                : tr("No tracks from this folder or its subfolders are in the Break Music library. "
                     "Scan the folder in Manage Break DB, then try again."));
            return;
        }
        if (!folderImport)
            m_tableModelBreakSongs.loadDatabase();
        const bool canSwitchPlaylist = !folderImport || m_mediaBackendBm.state() == MediaBackend::StoppedState;
        const int desired = canSwitchPlaylist && m_bmCurrentPlaylist == selectedAtStart
            ? result.playlistId : m_bmCurrentPlaylist;
        int row = -1;
        {
            const QSignalBlocker block(ui->comboBoxBmPlaylists);
            m_tableModelPlaylists->select();
            while (m_tableModelPlaylists->canFetchMore())
                m_tableModelPlaylists->fetchMore();
            for (int index = 0; index < m_tableModelPlaylists->rowCount(); ++index) {
                if (m_tableModelPlaylists->index(index, 0).data().toInt() == desired) {
                    row = index;
                    break;
                }
            }
            if (row < 0 && m_tableModelPlaylists->rowCount() > 0)
                row = 0;
            ui->comboBoxBmPlaylists->setCurrentIndex(row);
        }
        const int selected = m_tableModelPlaylists->index(row, 0).data().toInt();
        if (folderImport && selected == m_bmCurrentPlaylist && selected == result.playlistId) {
            m_tableModelPlaylistSongs.setCurrentPlaylist(selected);
            checkBoxBmBreakToggled(ui->checkBoxBmBreak->isChecked());
        } else if (selected != m_bmCurrentPlaylist || selected == result.playlistId) {
            comboBoxBmPlaylistsIndexChanged(row);
        }
        const auto summary = folderImport ? tr("Added %1 tracks; skipped %2 already in the playlist.")
                                          : tr("Imported %1 songs; skipped %2 unavailable files.");
        statusBar()->showMessage(summary.arg(result.imported).arg(result.skipped), 10000);
    });
    m_playlistImporter.start(request);
    progress->show();
}

void MainWindow::actionPlaylistExportTriggered() {
    QString defaultFilePath = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QDir::separator() +
                              ui->comboBoxBmPlaylists->currentText() + ".m3u";
    m_logger->debug("{} Default save location: {}", m_loggingPrefix, defaultFilePath.toStdString());
#ifdef Q_OS_LINUX
    QString saveFilePath = QFileDialog::getSaveFileName(
            this,
            tr("Select filename to save playlist as"),
            defaultFilePath,
            tr("m3u playlist(*.m3u)"),
            nullptr,
            QFileDialog::DontUseNativeDialog
    );
#else
    QString saveFilePath = QFileDialog::getSaveFileName(
            this,
            tr("Select filename to save playlist as"),
            defaultFilePath,
            tr("m3u playlist(*.m3u)"),
            nullptr
    );
#endif
    if (saveFilePath != "") {
        QFile file(saveFilePath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QMessageBox::warning(this, tr("Error saving file"),
                                 tr("Unable to open selected file for writing.  Please verify that you have the proper permissions to write to that location."),
                                 QMessageBox::Close);
            return;
        }
        QTextStream out(&file);
        for (int i = 0; i < m_tableModelPlaylistSongs.rowCount(); i++) {
            out << m_tableModelPlaylistSongs.index(i, TableModelPlaylistSongs::COL_PATH).data().toString() << "\n";
        }
    }
}

void MainWindow::actionPlaylistDeleteTriggered() {
    const int playlistId = m_tableModelPlaylistSongs.currentPlaylist();
    if (playlistId <= 0 || m_playlistImporter.isRunning() || bmDbDialog->isUpdating())
        return;
    if (QMessageBox::warning(this, tr("Delete Playlist"),
                            tr("Permanently delete the selected break music playlist?"),
                            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    if (m_playlistImporter.isRunning() || bmDbDialog->isUpdating()) {
        QMessageBox::warning(this, tr("Break Music update in progress"),
                             tr("Wait for the current update to finish before deleting the playlist."));
        return;
    }
    const auto error = okj::deleteBreakPlaylist(m_database, playlistId);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Could not delete playlist"), error);
        return;
    }
    if (!m_tableModelPlaylists->select()) {
        QMessageBox::warning(this, tr("Could not refresh playlists"), m_tableModelPlaylists->lastError().text());
        return;
    }
    ui->comboBoxBmPlaylists->setCurrentIndex(0);
    m_tableModelPlaylistSongs.setCurrentPlaylist(m_tableModelPlaylists->index(0, 0).data().toInt());
}

void MainWindow::actionAboutTriggered() {
    QString title;
    QString text;
    QString date = QString::fromLocal8Bit(__DATE__) + " " + QString(__TIME__);
    title = "About OpenKJ";
    text =  "OpenKJ\nVersion: " + QString(OKJ_VERSION_STRING) + " " + QString(OKJ_VERSION_BRANCH);
    text += "\nLicense: GNU GPL v3+";
    text += "\nBuilt: " + date;
    text += "\n\nIncluded library info";
    text += "\n\nQt version: " + QString(QT_VERSION_STR);
    text += "\nLicense: GNU GPL v3";
    text += "\n\nGStreamer version: " + QString(gst_version_string());
    text += "\nLicense: GNU LGPL v2.1";
    text += "\n\nspdlog version: " + QString::number(SPDLOG_VER_MAJOR) + '.' + QString::number(SPDLOG_VER_MINOR) + '.' + QString::number(SPDLOG_VER_PATCH);
    text += "\nLicense: MIT";
    text += "\n\nTagLib version: " + QString::number(TAGLIB_MAJOR_VERSION) + '.' + QString::number(TAGLIB_MINOR_VERSION) + '.' + QString::number(TAGLIB_PATCH_VERSION);
    text += "\nLicense: GNU LGPL v2.1";
    text += "\n\nlibzip version: " + QString(LIBZIP_VERSION);
    text += "\nLicense: BSD-3-Clause";
    QMessageBox::about(this, title, text);
}

void MainWindow::pushButtonMplxLeftToggled(const bool &checked) {
    if (!checked)
        return;
    m_settings.setMplxMode(Multiplex_LeftChannel);
    m_mediaBackendKar.setMplxMode(Multiplex_LeftChannel);

}

void MainWindow::pushButtonMplxBothToggled(const bool &checked) {
    if (!checked)
        return;
    m_settings.setMplxMode(Multiplex_Normal);
    m_mediaBackendKar.setMplxMode(Multiplex_Normal);
}

void MainWindow::pushButtonMplxRightToggled(const bool &checked) {
    if (!checked)
        return;
    m_settings.setMplxMode(Multiplex_RightChannel);
    m_mediaBackendKar.setMplxMode(Multiplex_RightChannel);
}

void MainWindow::lineEditSearchTextChanged(const QString &arg1) {
    if (!m_settings.progressiveSearchEnabled())
        return;
    ui->tableViewDB->scrollToTop();
    static QString lastVal;
    if (arg1.isEmpty() || arg1.trimmed() != lastVal) {
        m_karaokeSongsModel.search(arg1);
        lastVal = arg1.trimmed();
    }
}

void MainWindow::setMultiPlayed() {
    QModelIndexList indexes = ui->tableViewQueue->selectionModel()->selectedIndexes();
    QModelIndex index;

            foreach(index, indexes) {
            if (index.column() == 0) {
                int queueId = index.sibling(index.row(), 0).data().toInt();
                m_logger->info("{} Selected row: {} - queueId: {}", m_loggingPrefix, index.row(), queueId);
                m_qModel.setPlayed(queueId);
            }
        }
}

void MainWindow::setMultiUnplayed() {
    QModelIndexList indexes = ui->tableViewQueue->selectionModel()->selectedIndexes();
    QModelIndex index;

            foreach(index, indexes) {
            if (index.column() == 0) {
                int queueId = index.sibling(index.row(), 0).data().toInt();
                m_logger->info("{} Selected row: {} - queueId: {}", m_loggingPrefix, index.row(), queueId);
                m_qModel.setPlayed(queueId, false);
            }
        }
}

void MainWindow::spinBoxTempoValueChanged(const int &arg1) {
    m_mediaBackendKar.setTempo(arg1);
    QTimer::singleShot(20, [&]() {
        ui->spinBoxTempo->findChild<QLineEdit *>()->deselect();
    });
}

void MainWindow::audioError(const QString &msg) {
    QMessageBox msgBox;
    msgBox.setTextFormat(Qt::PlainText);
    msgBox.setText(tr("Audio playback error: %1").arg(msg));
    msgBox.setIcon(QMessageBox::Warning);
    msgBox.exec();
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (m_mediaBackendKar.state() == MediaBackend::PlayingState) {
        QMessageBox msgBox(this);
        msgBox.setIcon(QMessageBox::Warning);
        msgBox.setText("Are you sure you want to exit?");
        msgBox.setInformativeText(
                "There is currently a karaoke song playing.  If you continue, the current song will be stopped. Are you sure?");
        QPushButton *yesButton = msgBox.addButton(QMessageBox::Yes);
        msgBox.addButton(QMessageBox::Cancel);
        msgBox.exec();
        if (msgBox.clickedButton() != yesButton) {
            event->ignore();
            return;
        }
    }
    m_rotationDisplay->saveForShutdown();
    if (!m_settings.cdgWindowFullscreen())
        m_settings.saveWindowState(cdgWindow.get());
    m_settings.setShowCdgWindow(cdgWindow->isVisible());
    for (auto *dialog : m_dlgRegularSingers.findChildren<DlgRegularHistory *>())
        dialog->close();
#ifdef OPENKJ_HAVE_TRACK_KEY
    if (m_trackKeyDialog)
        m_trackKeyDialog->close();
#endif
    cdgWindow->setVisible(false);
    dlgSongShop->setVisible(false);
    requestsDialog->setVisible(false);
    bmDbDialog->cancelUpdate();
    m_playlistImporter.cancel();
    dbDialog->cancelScan();
    cancelKaraokePlayback();
    audioRecorder.stop();
    event->accept();
}

void MainWindow::songDropNoSingerSel() {
    QMessageBox msgBox;
    msgBox.setText("No singer selected.  You must select a singer before you can add songs to a queue.");
    msgBox.setIcon(QMessageBox::Warning);
    msgBox.exec();
}

void MainWindow::newVersionAvailable(const QString &version, const QUrl &releasePage, bool preview)
{
    auto *notice = new QMessageBox(QMessageBox::Information, tr("OpenKJ update"),
                                   preview ? tr("OpenKJ %1 preview is available.").arg(version)
                                           : tr("OpenKJ %1 is available.").arg(version),
                                   QMessageBox::Close, this);
    notice->setAttribute(Qt::WA_DeleteOnClose);
    notice->setWindowModality(Qt::NonModal);
    auto *viewRelease = notice->addButton(tr("View release"), QMessageBox::ActionRole);
    connect(viewRelease, &QPushButton::clicked, notice, [releasePage] {
        QDesktopServices::openUrl(releasePage);
    });
    notice->show();
}

void MainWindow::filesDroppedOnQueue(const QList<QUrl> &urls, const int &singerId, const int &position) {
            foreach (QUrl url, urls) {
            QString file = url.toLocalFile();
            if (QFile(file).exists()) {
                if (file.endsWith(".zip", Qt::CaseInsensitive)) {
                    MzArchive archive(file);
                    if (!archive.isValidKaraokeFile()) {
                        QMessageBox msgBox;
                        msgBox.setWindowTitle("Invalid karaoke file!");
                        msgBox.setText("Invalid karaoke file dropped on queue");
                        msgBox.setIcon(QMessageBox::Warning);
                        msgBox.setInformativeText(file);
                        msgBox.exec();
                        continue;
                    }
                } else if (file.endsWith(".cdg", Qt::CaseInsensitive)) {
                    if (findMatchingAudioFile(file) == QString()) {
                        QMessageBox msgBox;
                        msgBox.setWindowTitle("Invalid karaoke file!");
                        msgBox.setIcon(QMessageBox::Warning);
                        msgBox.setText("CDG file dropped on queue has no matching audio file");
                        msgBox.setInformativeText(file);
                        msgBox.exec();
                        continue;
                    }
                } else if (!file.endsWith(".mp4", Qt::CaseInsensitive) && !file.endsWith(".mkv", Qt::CaseInsensitive) &&
                           !file.endsWith(".avi", Qt::CaseInsensitive) && !file.endsWith(".m4v", Qt::CaseInsensitive)) {
                    QMessageBox msgBox;
                    msgBox.setWindowTitle("Invalid karaoke file!");
                    msgBox.setText(
                            "Unsupported file type dropped on queue.  Supported file types: mp3+g zip, cdg, mp4, mkv, avi");
                    msgBox.setIcon(QMessageBox::Warning);
                    msgBox.setInformativeText(file);
                    msgBox.exec();
                    continue;
                }
                m_logger->info("{} Karaoke file dropped. Singer: {} Pos: {} Path: {}", m_loggingPrefix, singerId,
                               position, file.toStdString());
                QFileInfo dFileInfo(file);

                okj::KaraokeSong droppedSong{
                        -1,
                        "--Dropped Song--",
                        "--dropped song--",
                        dFileInfo.completeBaseName(),
                        dFileInfo.completeBaseName().toLower(),
                        "!!DROPPED!!",
                        "!!dropped!!",
                        0,
                        dFileInfo.fileName(),
                        file,
                        "",
                        0,
                        QDateTime()
                };
                int songId = m_karaokeSongsModel.addSong(droppedSong);
                m_logger->info("{} addSong returned songid: {}", m_loggingPrefix, songId);
                if (songId == -1)
                    continue;
                if (singerId == m_qModel.getSingerId() && m_qModel.isQueueReady())
                    m_qModel.insert(songId, position);
            }
        }
}

void MainWindow::appFontChanged(const QFont &font) {
    QApplication::setFont(font);
    ui->actionAbout->setFont(font);
    auto smallerFont = font;
    smallerFont.setPointSize(font.pointSize() - 2);
    auto smallerFontBold = smallerFont;
    smallerFontBold.setBold(true);
    auto titleFont = font;
    titleFont.setWeight(QFont::DemiBold);
    ui->labelTotal->setFont(smallerFont);
    ui->labelTotalTime->setFont(smallerFont);
    ui->labelElapsed->setFont(smallerFont);
    ui->labelElapsedTime->setFont(smallerFont);
    ui->labelRemain->setFont(smallerFont);
    ui->labelRemainTime->setFont(smallerFont);
    ui->labelNowPlayingIdle->setFont(smallerFont);
    ui->labelArtist->setFont(smallerFont);
    ui->labelTitle->setFont(titleFont);
    ui->labelSingerHeader->setFont(smallerFontBold);
    ui->labelSinger->setFont(smallerFont);

    setFont(font);
    const int searchHeight = std::max(ui->lineEdit->sizeHint().height(), ui->comboBoxSearchType->sizeHint().height());
    ui->pushButton->setFixedHeight(searchHeight);

    QFontMetrics fm(m_settings.applicationFont());
    int cvwWidth = std::max(300, fm.horizontalAdvance("Total: 00:00  Current:00:00  Remain: 00:00"));
    m_logger->info("{} Resizing videoPreview to width: {}", m_loggingPrefix, cvwWidth);
    QSize mcbSize(fm.height(), fm.height());
    if (mcbSize.width() < 32) {
        mcbSize.setWidth(32);
        mcbSize.setHeight(32);
    }
    ui->buttonBmStop->resize(mcbSize);
    ui->buttonBmNext->resize(mcbSize);
    ui->buttonBmCrossfade->resize(mcbSize);
    ui->buttonBmPause->resize(mcbSize);
    ui->buttonBmStop->setIconSize(mcbSize);
    ui->buttonBmNext->setIconSize(mcbSize);
    ui->buttonBmCrossfade->setIconSize(mcbSize);
    ui->buttonBmPause->setIconSize(mcbSize);
    autosizeViews();
}

void MainWindow::autosizeRotationCols() {
    if (m_settings.rotationShowNextSong()) {
        ui->tableViewRotation->showColumn(TableModelRotation::COL_NEXT_SONG);
        ui->tableViewRotation->horizontalHeader()->setSectionResizeMode(TableModelRotation::COL_NAME,
                                                                        QHeaderView::Interactive);
        ui->tableViewRotation->horizontalHeader()->setSectionResizeMode(TableModelRotation::COL_NEXT_SONG,
                                                                        QHeaderView::Stretch);
    } else {
        ui->tableViewRotation->horizontalHeader()->setSectionResizeMode(TableModelRotation::COL_NAME,
                                                                        QHeaderView::Stretch);
        ui->tableViewRotation->hideColumn(TableModelRotation::COL_NEXT_SONG);
    }
}

void MainWindow::autosizeViews() {
    autosizeKaraokeDbCols();
    autosizeRotationCols();
    autosizeQueueCols();
    autosizeHistoryCols();
}

void MainWindow::autosizeKaraokeDbCols() const
{
    auto *header = ui->tableViewDB->horizontalHeader();

    // Give metadata columns predictable widths.
    // These remain manually resizable.
    struct ColumnWidth {
        int column;
        int width;
    };

    const ColumnWidth fixedColumns[] = {
        {TableModelKaraokeSongs::COL_SONGID,   145},
        {TableModelKaraokeSongs::COL_DURATION,  75},
        {TableModelKaraokeSongs::COL_PLAYS,     75},
        {TableModelKaraokeSongs::COL_LASTPLAY, 170}
    };

    for (const auto &entry : fixedColumns) {
        header->setSectionResizeMode(
            entry.column,
            QHeaderView::Interactive
        );

        header->resizeSection(
            entry.column,
            entry.width
        );
    }

    // Let artist and title share the remaining space, but remain resizable by the user.
    okj::sizeFlexibleColumns(
        ui->tableViewDB,
        TableModelKaraokeSongs::COL_ARTIST,
        TableModelKaraokeSongs::COL_TITLE
    );
}

void MainWindow::applyQueueTabLayout()
{
    if (m_shuttingDown || !ui->tabWidgetQueue->isVisible())
        return;
    if (ui->tabWidgetQueue->currentIndex() == 1) {
        autosizeHistoryCols();
        m_settings.restoreColumnWidths(ui->tableViewHistory);
    } else if (ui->tabWidgetQueue->currentIndex() == 0) {
        autosizeQueueCols();
        m_settings.restoreColumnWidths(ui->tableViewQueue);
    }
}

void MainWindow::autosizeQueueCols()
{
    auto *table = ui->tableViewQueue;
    auto *header = table->horizontalHeader();

    const int fontHeight =
        QFontMetrics(m_settings.applicationFont()).height();

    // Path/status icon column.
    header->setSectionResizeMode(
        TableModelQueueSongs::COL_PATH,
        QHeaderView::Fixed
    );
    header->resizeSection(
        TableModelQueueSongs::COL_PATH,
        fontHeight * 2
    );

    // Predictable widths, even when the queue is empty.
    header->setSectionResizeMode(
        TableModelQueueSongs::COL_SONGID,
        QHeaderView::Interactive
    );
    header->resizeSection(
        TableModelQueueSongs::COL_SONGID, 115
    );

    header->setSectionResizeMode(
        TableModelQueueSongs::COL_DURATION,
        QHeaderView::Interactive
    );
    header->resizeSection(
        TableModelQueueSongs::COL_DURATION, 90
    );

    header->setSectionResizeMode(
        TableModelQueueSongs::COL_KEY,
        QHeaderView::Interactive
    );
    header->resizeSection(
        TableModelQueueSongs::COL_KEY, 65
    );

    // Let artist and title share the remaining space, but remain resizable by the user.
    okj::sizeFlexibleColumns(
        ui->tableViewQueue,
        TableModelQueueSongs::COL_ARTIST,
        TableModelQueueSongs::COL_TITLE
    );
}

void MainWindow::autosizeHistoryCols()
{
    okj::sizeHistoryColumns(ui->tableViewHistory);
}

void MainWindow::autosizeBmViews() {

    int fH = QFontMetrics(m_settings.applicationFont()).height();
    int iconWidth = fH + fH;
    int durationColSize = QFontMetrics(m_settings.applicationFont()).horizontalAdvance("Duration") + fH;
    // 4 = filename 1 = metadata artist 2 = metadata title

    int artistColSize = 0;
    int titleColSize = 0;
    int fileNameColSize = 0;
    int remainingSpace = ui->tableViewBmDb->width() - durationColSize - 15;
    if (m_settings.bmShowMetadata() && m_settings.bmShowFilenames()) {
        artistColSize = (int) ((float) remainingSpace * .25);
        titleColSize = (int) ((float) remainingSpace * .25);
        fileNameColSize = (int) ((float) remainingSpace * .5);
    } else if (m_settings.bmShowMetadata()) {
        artistColSize = (int) ((float) remainingSpace * .5);
        titleColSize = (int) ((float) remainingSpace * .5);
    } else if (m_settings.bmShowFilenames()) {
        fileNameColSize = remainingSpace;
    }
    ui->tableViewBmDb->horizontalHeader()->resizeSection(TableModelBreakSongs::COL_ARTIST, artistColSize);
    ui->tableViewBmDb->horizontalHeader()->resizeSection(TableModelBreakSongs::COL_TITLE, titleColSize);
    ui->tableViewBmDb->horizontalHeader()->resizeSection(TableModelBreakSongs::COL_FILENAME, fileNameColSize);
    ui->tableViewBmDb->horizontalHeader()->setSectionResizeMode(TableModelBreakSongs::COL_DURATION, QHeaderView::Fixed);
    ui->tableViewBmDb->horizontalHeader()->resizeSection(TableModelBreakSongs::COL_DURATION, durationColSize);


    remainingSpace = ui->tableViewBmPlaylist->width() - durationColSize - (iconWidth * 2) - 15;
    if (m_settings.bmShowMetadata() && m_settings.bmShowFilenames()) {
        artistColSize = (int) ((float) remainingSpace * .25);
        titleColSize = (int) ((float) remainingSpace * .25);
        fileNameColSize = (int) ((float) remainingSpace * .5);
    } else if (m_settings.bmShowMetadata()) {
        artistColSize = (int) ((float) remainingSpace * .5);
        titleColSize = (int) ((float) remainingSpace * .5);
    } else if (m_settings.bmShowFilenames()) {
        fileNameColSize = remainingSpace;
    }
    ui->tableViewBmPlaylist->horizontalHeader()->resizeSection(TableModelPlaylistSongs::COL_ARTIST, artistColSize);
    ui->tableViewBmPlaylist->horizontalHeader()->resizeSection(TableModelPlaylistSongs::COL_TITLE, titleColSize);
    ui->tableViewBmPlaylist->horizontalHeader()->resizeSection(TableModelPlaylistSongs::COL_FILENAME, fileNameColSize);
    ui->tableViewBmPlaylist->horizontalHeader()->resizeSection(TableModelPlaylistSongs::COL_DURATION, durationColSize);
    ui->tableViewBmPlaylist->horizontalHeader()->setSectionResizeMode(TableModelPlaylistSongs::COL_ID,
                                                                      QHeaderView::Fixed);
    ui->tableViewBmPlaylist->horizontalHeader()->resizeSection(TableModelPlaylistSongs::COL_ID, iconWidth);
    ui->tableViewBmPlaylist->horizontalHeader()->setSectionResizeMode(TableModelPlaylistSongs::COL_PATH,
                                                                      QHeaderView::Fixed);
    ui->tableViewBmPlaylist->horizontalHeader()->resizeSection(TableModelPlaylistSongs::COL_PATH, iconWidth);
}

void MainWindow::resizeEvent(QResizeEvent *event) {
    if (!m_initialUiSetupDone)
        return;
    QMainWindow::resizeEvent(event);
    autosizeViews();
    autosizeBmViews();
    if (ui->tabWidget->currentWidget() == ui->tabKaraoke) {
        autosizeViews();
        m_bNeedAutoSize = true;
        m_kNeedAutoSize = false;
    }
    if (ui->tabWidget->currentWidget() == ui->tab_2) {
        autosizeBmViews();
        m_bNeedAutoSize = false;
        m_kNeedAutoSize = true;
    } else if (ui->tabWidget->currentWidget() == m_libraryTab ||
               ui->tabWidget->currentWidget() == m_analyticsTab) {
        m_bNeedAutoSize = true;
        m_kNeedAutoSize = true;
    }
    m_settings.saveWindowState(this);
}

void MainWindow::tabWidgetCurrentChanged(const int &index) {
    if (m_shuttingDown)
        return;
    auto *page = ui->tabWidget->widget(index);
    if (page == m_analyticsTab)
        m_analyticsTab->refresh();
    if (m_bNeedAutoSize && page == ui->tab_2) {
        autosizeBmViews();
        m_bNeedAutoSize = false;
    }
    if (m_kNeedAutoSize && page == ui->tabKaraoke) {
        autosizeViews();
        m_kNeedAutoSize = false;
    }
}

void MainWindow::bmDatabaseAboutToUpdate() {
    // Scanning adds library rows only; keep the current playlist and playback intact.
    while (m_tableModelPlaylists->canFetchMore())
        m_tableModelPlaylists->fetchMore();
    ui->actionPlaylistImport->setEnabled(false);
    ui->actionPlaylistCreateFromFolder->setEnabled(false);
}

void MainWindow::sliderBmPositionPressed() {
    m_logger->trace("{} BM slider down", m_loggingPrefix);
    m_sliderBmPositionPressed = true;
}

void MainWindow::sliderBmPositionReleased() {
    m_mediaBackendBm.setPosition(ui->sliderBmPosition->value());
    m_sliderBmPositionPressed = false;
    m_logger->trace("{} BM slider up.  Position: {}", m_loggingPrefix, ui->sliderBmPosition->value());
}

void MainWindow::playSound(int row)
{
    if (row < 0 || row >= m_sounds.size())
        return;
    const auto &sound = m_sounds.at(row);
    const QFileInfo file(sound.path);
    if (!file.isFile() || !file.isReadable()) {
        ui->statusBar->showMessage(tr("Sound file is unavailable: %1").arg(sound.name), 10000);
        return;
    }
    m_mediaBackendSfx.setMedia(sound.path);
    m_playingSoundRow = row;
    m_soundsGrid->setPlayingRow(row);
    ui->btnSfxStop->setEnabled(true);
    m_mediaBackendSfx.play();
}

void MainWindow::addSound()
{
    QFileDialog::Options options;
#ifdef Q_OS_LINUX
    options |= QFileDialog::DontUseNativeDialog;
#endif
    const auto path = QFileDialog::getOpenFileName(this, tr("Add Sound"),
        QStandardPaths::writableLocation(QStandardPaths::MusicLocation),
        tr("Audio files (*.mp3 *.ogg *.wav *.wma)"), nullptr, options);
    if (path.isEmpty())
        return;

    bool accepted = false;
    const auto name = QInputDialog::getText(this, tr("Name Sound"), tr("Sound name:"), QLineEdit::Normal,
                                          QFileInfo(path).completeBaseName(), &accepted).trimmed();
    if (!accepted || name.isEmpty())
        return;

    SfxEntry sound;
    sound.name = name;
    sound.path = path;
    m_sounds.append(sound);
    saveSounds();
}

void MainWindow::stopSfxPlayback()
{
    m_mediaBackendSfx.stop(true);
}

void MainWindow::renameSound(int row)
{
    if (row < 0 || row >= m_sounds.size())
        return;
    const auto previousName = m_sounds.at(row).name;
    bool accepted = false;
    const auto name = QInputDialog::getText(this, tr("Rename Sound"), tr("Sound name:"), QLineEdit::Normal,
                                          previousName, &accepted).trimmed();
    if (!accepted || name.isEmpty() || name == previousName)
        return;
    m_sounds[row].name = name;
    saveSounds();
}

void MainWindow::removeSound(int row)
{
    if (row < 0 || row >= m_sounds.size())
        return;
    if (row == m_playingSoundRow)
        stopSfxPlayback();
    else if (row < m_playingSoundRow)
        --m_playingSoundRow;
    m_sounds.removeAt(row);
    saveSounds();
}

void MainWindow::moveSound(int from, int to)
{
    if (from < 0 || from >= m_sounds.size() || to < 0 || to >= m_sounds.size() || from == to)
        return;
    if (m_playingSoundRow == from)
        m_playingSoundRow = to;
    else if (from < m_playingSoundRow && m_playingSoundRow <= to)
        --m_playingSoundRow;
    else if (to <= m_playingSoundRow && m_playingSoundRow < from)
        ++m_playingSoundRow;
    m_sounds.move(from, to);
    saveSounds();
}

void MainWindow::saveSounds()
{
    m_settings.setSfxEntries(m_sounds);
    m_soundsGrid->setEntries(m_sounds);
    m_soundsGrid->setPlayingRow(m_playingSoundRow);
    if (m_sounds.isEmpty())
        ui->btnEditSfx->setChecked(false);
    ui->btnEditSfx->setEnabled(!m_sounds.isEmpty());
}

void MainWindow::showAlert(const QString &title, const QString &message) {
    QMessageBox msgBox;
    msgBox.setWindowTitle(title);
    msgBox.setText(message);
    msgBox.exec();
}

void MainWindow::connectDurationScanStatus() {
    connect(m_lazyDurationUpdater.get(), &LazyDurationUpdateController::scanStarted, this, [this] {
        stopLibraryNormalization();
        m_durationScanState = DurationScanState::Selecting;
        m_durationScanError.clear();
        m_durationProcessed = m_durationTotal = m_durationUpdated = m_durationMissing = m_durationFailed = 0;
        updateDatabaseStatus();
    });
    connect(m_lazyDurationUpdater.get(), &LazyDurationUpdateController::scanProgress, this,
            [this](qint64 processed, qint64 total, qint64 updated, qint64 missing, qint64 failed) {
        m_durationScanState = DurationScanState::Scanning;
        m_durationProcessed = processed;
        m_durationTotal = total;
        m_durationUpdated = updated;
        m_durationMissing = missing;
        m_durationFailed = failed;
        updateDatabaseStatus();
    });
    connect(m_lazyDurationUpdater.get(), &LazyDurationUpdateController::scanFinished, this,
            [this](bool cancelled, const QString &error) {
        m_durationScanError = error;
        m_durationScanState = !error.isEmpty() ? DurationScanState::Failed :
            cancelled ? DurationScanState::Stopped : DurationScanState::Idle;
        if (!cancelled && error.isEmpty())
            startLibraryNormalization();
        updateDatabaseStatus();
    });
}

void MainWindow::startLibraryNormalization()
{
    if (m_shuttingDown || m_libraryLoadFailed || m_libraryNormalizationControl ||
        !m_settings.normalizeKaraokeAudio() || !m_settings.dbScanNormalization() || m_timerLazyDurationStart.isActive() ||
        m_karaokeSongsModel.isLoading() || (requestsDialog && requestsDialog->isLibraryLoading()) ||
        m_durationScanState == DurationScanState::Selecting || m_durationScanState == DurationScanState::Scanning)
        return;

    const auto control = std::make_shared<okj::LibraryNormalizationControl>();
    control->setPaused(m_normalizationKaraokeBusy);
    m_libraryNormalizationControl = control;
    m_normalizationSelecting = true;
    m_normalizationRemaining = 0;
    m_normalizationResult = {};
    auto *watcher = new QFutureWatcher<okj::LibraryNormalizationResult>(this);
    const auto updateProgress = [this, watcher, control] {
        if (m_libraryNormalizationControl != control || watcher->progressMaximum() <= 0)
            return;
        m_normalizationSelecting = false;
        m_normalizationRemaining = watcher->progressMaximum() - watcher->progressValue();
        updateDatabaseStatus();
    };
    connect(watcher, &QFutureWatcherBase::progressRangeChanged, this, updateProgress);
    connect(watcher, &QFutureWatcherBase::progressValueChanged, this, updateProgress);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, control] {
        watcher->deleteLater();
        if (m_libraryNormalizationControl != control)
            return;
        m_libraryNormalizationControl.reset();
        if (watcher->future().resultCount()) {
            m_normalizationResult = watcher->result();
            const auto &scan = m_normalizationResult;
            if (!scan.error.isEmpty()) {
                m_logger->warn("Library normalization scan failed: {}", scan.error.toStdString());
            } else {
                m_logger->info("Library normalization finished: saved={}, cached={}, unavailable={}, changed={}, "
                               "decodeFailed={}, timedOut={}, cacheFailures={}",
                               scan.saved, scan.cached, scan.unavailable, scan.changed,
                               scan.failed, scan.timedOut, scan.cacheFailures);
            }
        }
        updateDatabaseStatus();
    });
    watcher->setFuture(QtConcurrent::run(&m_normalizationPool, okj::scanLibraryTrackGains,
                                        m_database.databaseName(), control, okj::trackGainCacheGeneration()));
}

void MainWindow::stopLibraryNormalization()
{
    if (m_libraryNormalizationControl) {
        m_libraryNormalizationControl->cancel();
        m_libraryNormalizationControl.reset();
    }
    m_normalizationResult = {};
}

void MainWindow::setNormalizationKaraokeBusy(bool busy)
{
    m_normalizationKaraokeBusy = busy;
    if (m_libraryNormalizationControl)
        m_libraryNormalizationControl->setPaused(busy);
    updateDatabaseStatus();
}

void MainWindow::updateDatabaseStatus() {
    if (m_shuttingDown)
        return;
    const auto summary = tr("Duration scan: %1 of %2 checked; %3 updated, %4 inaccessible, %5 failed.")
        .arg(QLocale().toString(m_durationProcessed), QLocale().toString(m_durationTotal),
             QLocale().toString(m_durationUpdated), QLocale().toString(m_durationMissing), QLocale().toString(m_durationFailed));
    QString stage;
    if (m_karaokeSongsModel.isLoading() || (requestsDialog && requestsDialog->isLibraryLoading())) {
        m_labelDatabaseStatus.setText(tr("Database: Loading library…"));
        m_labelDatabaseStatus.setToolTip(tr("Loading the song library in the background."));
    } else if (m_libraryLoadFailed) {
        m_labelDatabaseStatus.setText(tr("Database: Load failed"));
        m_labelDatabaseStatus.setToolTip(tr("The song library could not be loaded. See the log for details."));
    } else if (m_libraryNormalizationControl) {
        stage = tr("Stage: Normalization |");
        m_labelDatabaseStatus.setText(m_normalizationKaraokeBusy ? tr("Database: Paused for karaoke") :
            m_normalizationSelecting ? tr("Database: Finding tracks…") :
            tr("Database: %1 remaining to check").arg(QLocale().toString(qMax(qint64(0), m_normalizationRemaining))));
        m_labelDatabaseStatus.setToolTip(tr("Checking karaoke tracks and saving audio levels for tracks that need analysis."));
    } else if (!m_normalizationResult.error.isEmpty()) {
        m_labelDatabaseStatus.setText(tr("Database: Normalization scan failed"));
        m_labelDatabaseStatus.setToolTip(m_normalizationResult.error);
    } else {
        if (m_durationScanState == DurationScanState::Selecting || m_durationScanState == DurationScanState::Scanning)
            stage = tr("Stage: Durations |");
        switch (m_durationScanState) {
        case DurationScanState::Selecting:
            m_labelDatabaseStatus.setText(tr("Database: Finding missing durations…"));
            break;
        case DurationScanState::Scanning:
            m_labelDatabaseStatus.setText(tr("Database: %1 remaining").arg(QLocale().toString(qMax(qint64(0), m_durationTotal - m_durationProcessed))));
            break;
        case DurationScanState::Stopped:
            m_labelDatabaseStatus.setText(tr("Database: Duration scan stopped"));
            break;
        case DurationScanState::Failed:
            m_labelDatabaseStatus.setText(tr("Database: Duration scan failed"));
            break;
        case DurationScanState::Idle:
            m_labelDatabaseStatus.setText(m_normalizationResult.unavailable || m_normalizationResult.changed ||
                m_normalizationResult.failed || m_normalizationResult.timedOut ||
                m_normalizationResult.cacheFailures ? tr("Database: Normalization incomplete") : tr("Database: Ready"));
            break;
        }
        auto details = m_durationScanError.isEmpty() ? summary : m_durationScanError + "\n" + summary;
        const auto &scan = m_normalizationResult;
        if (scan.saved || scan.cached || scan.unavailable || scan.changed || scan.failed || scan.timedOut || scan.cacheFailures) {
            details += "\n" + tr("Normalization: %L1 saved, %L2 already cached, %L3 unavailable, %L4 changed during scan, "
                                 "%L5 could not decode, %L6 timed out, %L7 cache writes failed.")
                .arg(scan.saved).arg(scan.cached).arg(scan.unavailable).arg(scan.changed)
                .arg(scan.failed).arg(scan.timedOut).arg(scan.cacheFailures);
        }
        m_labelDatabaseStatus.setToolTip(details);
    }
    m_labelDatabaseStage.setText(stage);
    m_labelDatabaseStage.setVisible(!stage.isEmpty());
}

bool MainWindow::updateKaraokeAutoAdvanceTarget() {
    const auto singer = m_rotModel.nextSinger();
    m_kAANextSinger = singer.isValid() ? singer.id : -1;
    m_kAANextSongPath = singer.isValid() ? singer.nextSongPath() : QString();
    cdgWindow->setNextSinger(singer.isValid() ? singer.name : QString());
    cdgWindow->setNextSong(singer.isValid() ? singer.nextSongArtistTitle() : QString());
    return singer.isValid();
}

void MainWindow::updateAutoplayStatus() {
    if (!m_settings.karaokeAutoAdvance()) {
        m_labelAutoplayStatus.setText(tr(" Autoplay: Off"));
        m_labelAutoplayStatus.setToolTip(tr("Enable Autoplay mode from the Karaoke menu to advance through the rotation."));
    } else if (m_timerKaraokeAA.isActive()) {
        const int seconds = (qMax(0, m_timerKaraokeAA.remainingTime()) + 999) / 1000;
        const auto countdown = QString("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QChar('0'));
        m_labelAutoplayStatus.setText(tr(" Autoplay: %1").arg(countdown));
        const auto &singer = m_rotModel.getSinger(m_kAANextSinger);
        m_labelAutoplayStatus.setToolTip(tr("Next: %1 — %2").arg(singer.name, singer.nextSongArtistTitle()));
    } else {
        m_labelAutoplayStatus.setText(tr(" Autoplay: On"));
        m_labelAutoplayStatus.setToolTip(tr("The next-song countdown starts when the current song finishes."));
    }
}

void MainWindow::updateNormalizationStatus(bool enabled)
{
    m_labelNormalizationStatus.setText(enabled ? tr(" Normalization: On") : tr(" Normalization: Off"));
}

void MainWindow::updateRotationDuration() {
    QString text;
    int secs = m_rotModel.rotationDuration();
    if (secs > 0) {
        int hours = 0;
        int minutes = secs / 60;
        int seconds = secs % 60;
        if (seconds > 0)
            minutes++;
        if (minutes > 60) {
            hours = minutes / 60;
            minutes = minutes % 60;
            if (hours > 1)
                text = " Rotation Duration: " + QString::number(hours) + " hours " + QString::number(minutes) + " min";
            else
                text = " Rotation Duration: " + QString::number(hours) + " hour " + QString::number(minutes) + " min";
        } else
            text = " Rotation Duration: " + QString::number(minutes) + " min";
    } else
        text = " Rotation Duration: 0 min";
    m_labelRotationDuration.setText(text);
    m_rotationDisplay->updateSummary(secs);
}

void MainWindow::lineEditBmSearchChanged(const QString &arg1) {
    if (!m_settings.progressiveSearchEnabled())
        return;
    static QString lastVal;
    if (arg1.trimmed() != lastVal) {
        m_tableModelBreakSongs.search(arg1);
        lastVal = arg1.trimmed();
    }
}

void MainWindow::btnRotTopClicked() {
    auto indexes = ui->tableViewRotation->selectionModel()->selectedRows();
    std::vector<int> singerIds;
    std::for_each(indexes.begin(), indexes.end(), [&](QModelIndex index) {
        singerIds.emplace_back(index.data(Qt::UserRole).toInt());
    });
    std::for_each(singerIds.rbegin(), singerIds.rend(), [&](auto singerId) {
        m_rotModel.singerMove(m_rotModel.getSinger(singerId).position, 0);
    });
    auto topLeft = ui->tableViewRotation->model()->index(0, 0);
    auto bottomRight = ui->tableViewRotation->model()->index((int) singerIds.size() - 1, m_rotModel.columnCount(QModelIndex()) - 1);
    ui->tableViewRotation->clearSelection();
    ui->tableViewRotation->selectionModel()->select(QItemSelection(topLeft, bottomRight), QItemSelectionModel::Select);
    rotationDataChanged();
}

void MainWindow::btnRotUpClicked() {
    if (ui->tableViewRotation->selectionModel()->selectedRows().count() < 1)
        return;
    int curPos = ui->tableViewRotation->selectionModel()->selectedRows().at(0).row();
    if (curPos == 0)
        return;
    m_rotModel.singerMove(curPos, curPos - 1);
    ui->tableViewRotation->selectRow(curPos - 1);
    rotationDataChanged();
}

void MainWindow::btnRotDownClicked() {
    if (ui->tableViewRotation->selectionModel()->selectedRows().count() < 1)
        return;
    int curPos = ui->tableViewRotation->selectionModel()->selectedRows().at(0).row();
    if (curPos == m_rotModel.singerCount() - 1)
        return;
    m_rotModel.singerMove(curPos, curPos + 1);
    ui->tableViewRotation->selectRow(curPos + 1);
    rotationDataChanged();
}

void MainWindow::btnRotBottomClicked() {
    auto indexes = ui->tableViewRotation->selectionModel()->selectedRows();
    std::vector<int> singerIds;
    std::for_each(indexes.begin(), indexes.end(), [&](QModelIndex index) {
        singerIds.emplace_back(index.data(Qt::UserRole).toInt());
    });
    std::for_each(singerIds.begin(), singerIds.end(), [&](auto singerId) {
        m_rotModel.singerMove(m_rotModel.getSinger(singerId).position, m_rotModel.singerCount() - 1);
    });
    auto topLeft = ui->tableViewRotation->model()->index((int) (m_rotModel.singerCount() - singerIds.size()), 0);
    auto bottomRight = ui->tableViewRotation->model()->index(static_cast<int>(m_rotModel.singerCount() - 1), m_rotModel.columnCount(QModelIndex()) - 1);
    ui->tableViewRotation->clearSelection();
    ui->tableViewRotation->selectionModel()->select(QItemSelection(topLeft, bottomRight), QItemSelectionModel::Select);
    rotationDataChanged();
}

void MainWindow::btnQTopClicked() {
    auto indexes = ui->tableViewQueue->selectionModel()->selectedRows();
    std::vector<int> songIds;
    std::for_each(indexes.begin(), indexes.end(), [&](QModelIndex index) {
        songIds.emplace_back(index.data().toInt());
    });
    std::for_each(songIds.rbegin(), songIds.rend(), [&](auto songId) {
        m_qModel.moveSongId(songId, 0);
    });
    auto topLeft = ui->tableViewQueue->model()->index(0, 0);
    auto bottomRight = ui->tableViewQueue->model()->index((int) songIds.size() - 1, m_qModel.columnCount() - 1);
    ui->tableViewQueue->clearSelection();
    ui->tableViewQueue->selectionModel()->select(QItemSelection(topLeft, bottomRight), QItemSelectionModel::Select);
    rotationDataChanged();
}

void MainWindow::btnQUpClicked() {
    if (ui->tableViewQueue->selectionModel()->selectedRows().count() < 1)
        return;
    int curPos = ui->tableViewQueue->selectionModel()->selectedRows().at(0).row();
    if (curPos == 0)
        return;
    m_qModel.move(curPos, curPos - 1);
    ui->tableViewQueue->selectRow(curPos - 1);
    rotationDataChanged();
}

void MainWindow::btnQDownClicked() {
    if (ui->tableViewQueue->selectionModel()->selectedRows().count() < 1)
        return;
    int curPos = ui->tableViewQueue->selectionModel()->selectedRows().at(0).row();
    if (curPos == ui->tableViewQueue->model()->rowCount() - 1)
        return;
    m_qModel.move(curPos, curPos + 1);
    ui->tableViewQueue->selectRow(curPos + 1);
    rotationDataChanged();
}

void MainWindow::btnQBottomClicked() {
    auto indexes = ui->tableViewQueue->selectionModel()->selectedRows();
    std::vector<int> songIds;
    std::for_each(indexes.begin(), indexes.end(), [&](QModelIndex index) {
        songIds.emplace_back(index.data().toInt());
    });
    std::for_each(songIds.begin(), songIds.end(), [&](auto songId) {
        m_qModel.moveSongId(songId, m_qModel.rowCount() - 1);
    });
    auto topLeft = ui->tableViewQueue->model()->index((int) (m_qModel.rowCount() - songIds.size()), 0);
    auto bottomRight = ui->tableViewQueue->model()->index(m_qModel.rowCount() - 1, m_qModel.columnCount() - 1);
    ui->tableViewQueue->clearSelection();
    ui->tableViewQueue->selectionModel()->select(QItemSelection(topLeft, bottomRight), QItemSelectionModel::Select);
    rotationDataChanged();
}

void MainWindow::btnBmPlRandomizeClicked()
{
    if (!m_playlistImporter.isRunning() && m_tableModelPlaylistSongs.rowCount() >= 2)
        m_tableModelPlaylistSongs.randomizePlaylist();
}

void MainWindow::moveSelectedBreakPlaylistRows(int beforeRow)
{
    if (m_playlistImporter.isRunning())
        return;
    QList<int> rows;
    for (const auto &index : ui->tableViewBmPlaylist->selectionModel()->selectedRows())
        rows.append(index.row());
    m_tableModelPlaylistSongs.moveSongs(rows, beforeRow);
}

void MainWindow::btnPlTopClicked()
{
    moveSelectedBreakPlaylistRows(0);
}

void MainWindow::btnPlUpClicked()
{
    const auto rows = ui->tableViewBmPlaylist->selectionModel()->selectedRows();
    if (rows.size() == 1 && rows.first().row() > 0)
        moveSelectedBreakPlaylistRows(rows.first().row() - 1);
}

void MainWindow::btnPlDownClicked()
{
    const auto rows = ui->tableViewBmPlaylist->selectionModel()->selectedRows();
    if (rows.size() == 1 && rows.first().row() < m_tableModelPlaylistSongs.rowCount() - 1)
        moveSelectedBreakPlaylistRows(rows.first().row() + 2);
}

void MainWindow::btnPlBottomClicked()
{
    moveSelectedBreakPlaylistRows(m_tableModelPlaylistSongs.rowCount());
}

void MainWindow::actionNowPlayingTriggered(const bool &checked) {
    ui->nowPlayingCaption->setVisible(checked);
    m_settings.setShowMainWindowNowPlaying(checked);
}

void MainWindow::actionVideoSmallTriggered() {
    ui->videoPreview->setMinimumSize(QSize(256, 144));
    ui->videoPreview->setMaximumSize(QSize(256, 144));
    ui->videoPreviewBm->setMinimumSize(QSize(256, 144));
    ui->videoPreviewBm->setMaximumSize(QSize(256, 144));
    ui->mediaFrame->setMaximumWidth(300);
    ui->mediaFrame->setMinimumWidth(300);
    m_settings.setMainWindowVideoSize(Settings::Small);
    m_soundsGrid->setColumnCount(2);
    if (auto *eqPanel = findChild<DlgEq *>(QStringLiteral("equalizerPanel")))
        eqPanel->setFrequencyLabelsVisible(false);
    QTimer::singleShot(15, [&]() { autosizeViews(); });
}

void MainWindow::actionVideoMediumTriggered() {
    ui->videoPreview->setMinimumSize(QSize(384, 216));
    ui->videoPreview->setMaximumSize(QSize(384, 216));
    ui->videoPreviewBm->setMinimumSize(QSize(384, 216));
    ui->videoPreviewBm->setMaximumSize(QSize(384, 216));
    ui->mediaFrame->setMaximumWidth(430);
    ui->mediaFrame->setMinimumWidth(430);
    m_settings.setMainWindowVideoSize(Settings::Medium);
    m_soundsGrid->setColumnCount(3);
    if (auto *eqPanel = findChild<DlgEq *>(QStringLiteral("equalizerPanel")))
        eqPanel->setFrequencyLabelsVisible(true);
    QTimer::singleShot(15, [&]() { autosizeViews(); });
}

void MainWindow::actionVideoLargeTriggered() {
    ui->videoPreview->setMinimumSize(QSize(512, 288));
    ui->videoPreview->setMaximumSize(QSize(512, 288));
    ui->videoPreviewBm->setMinimumSize(QSize(512, 288));
    ui->videoPreviewBm->setMaximumSize(QSize(512, 288));
    ui->mediaFrame->setMaximumWidth(560);
    ui->mediaFrame->setMinimumWidth(560);
    m_settings.setMainWindowVideoSize(Settings::Large);
    m_soundsGrid->setColumnCount(4);
    if (auto *eqPanel = findChild<DlgEq *>(QStringLiteral("equalizerPanel")))
        eqPanel->setFrequencyLabelsVisible(true);
    QTimer::singleShot(15, [&]() { autosizeViews(); });
}

void MainWindow::actionKaraokeTorture() {
    connect(&m_timerTest, &QTimer::timeout, [&]() {
        QApplication::beep();
        static int runs = 0;
        m_logger->info("{} Karaoke torture test timer timeout", m_loggingPrefix);
        m_logger->info("{} num songs in db: {}", m_loggingPrefix, m_karaokeSongsModel.rowCount(QModelIndex()));
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        auto dist = std::uniform_int_distribution<int>(0, m_karaokeSongsModel.rowCount(QModelIndex()) - 1);
        int randomNum = dist(rng);
        randomNum = 1;
        m_logger->info("{} randomNum: {}", m_loggingPrefix, randomNum);
        ui->tableViewDB->selectRow(randomNum);
        ui->tableViewDB->scrollTo(ui->tableViewDB->selectionModel()->selectedRows().at(0));
        play(m_karaokeSongsModel.getPath(
                     ui->tableViewDB->selectionModel()->selectedRows(TableModelKaraokeSongs::COL_ID).at(0).data().toInt()));
        ui->labelSinger->setText("Torture run (" + QString::number(++runs) + ")");
    });
    m_timerTest.start(4000);
}

void MainWindow::actionKAndBTorture() {
    connect(&m_timerTest, &QTimer::timeout, [&]() {
        QApplication::beep();
        static bool playing = false;
        static int runs = 0;
        if (playing) {
            buttonStopClicked();
            playing = false;
            ui->labelSinger->setText("Torture run (" + QString::number(runs) + ")");
            return;
        }
        m_logger->info("{} Karaoke torture test timer timeout", m_loggingPrefix);
        m_logger->info("{} num songs in db: {}", m_loggingPrefix, m_karaokeSongsModel.rowCount(QModelIndex()));
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        int randomNum = 0;
        if (m_karaokeSongsModel.rowCount(QModelIndex()) > 0) {
            auto dist = std::uniform_int_distribution<int>(0, m_karaokeSongsModel.rowCount(QModelIndex()) - 1);
            randomNum = dist(rng);
        }
        m_logger->info("{} randomNum: {}", m_loggingPrefix, randomNum);
        ui->tableViewDB->selectRow(randomNum);
        ui->tableViewDB->scrollTo(ui->tableViewDB->selectionModel()->selectedRows().at(0));
        play(ui->tableViewDB->selectionModel()->selectedRows(5).at(0).data().toString());
        ui->labelSinger->setText("Torture run (" + QString::number(++runs) + ")");
        playing = true;
    });
    m_timerTest.start(2000);
}

void MainWindow::actionBurnIn() {
    m_testMode = true;
    emit ui->buttonClearRotation->clicked();
    for (auto i = 0; i < 21; i++) {
        auto singerName = "Test Singer " + QString::number(i);
        m_rotModel.singerAdd(singerName);
    }
    connect(&m_timerTest, &QTimer::timeout, [&]() {
        QApplication::beep();
        static bool playing = false;
        static int runs = 0;
        if (playing) {
            buttonStopClicked();
            playing = false;
            ui->labelSinger->setText("Torture run (" + QString::number(runs) + ")");
            return;
        }
        auto dist = std::uniform_int_distribution<int>(0, 19);
        m_rotModel.singerMove(dist(rng), dist(rng));
        ui->tableViewRotation->selectRow(dist(rng));
        int randomNum{0};
        if (m_karaokeSongsModel.rowCount(QModelIndex()) > 1) {
            dist = std::uniform_int_distribution<int>(0, m_karaokeSongsModel.rowCount(QModelIndex()) - 1);
            randomNum = dist(rng);
        }
        m_logger->info("{} randomNum: {}", m_loggingPrefix, randomNum);
        ui->tableViewDB->selectRow(randomNum);
        ui->tableViewDB->scrollTo(ui->tableViewDB->selectionModel()->selectedRows().at(0));
        emit ui->tableViewDB->doubleClicked(ui->tableViewDB->selectionModel()->selectedRows().at(0));
        ui->tableViewQueue->selectRow(m_qModel.rowCount() - 1);
        ui->tableViewQueue->scrollTo(ui->tableViewQueue->selectionModel()->selectedRows().at(0));
        if (m_qModel.rowCount() > 2) {
            dist = std::uniform_int_distribution<int>(0, m_qModel.rowCount() - 1);
            int newPos = dist(rng);
            m_qModel.move(m_qModel.rowCount() - 1, newPos);
            ui->tableViewQueue->selectRow(newPos);
            ui->tableViewQueue->scrollTo(ui->tableViewQueue->selectionModel()->selectedRows().at(0));
        }
        auto idx = ui->tableViewQueue->selectionModel()->selectedRows().at(0);
        emit ui->tableViewQueue->doubleClicked(idx);
        ui->tableViewQueue->selectRow(idx.row());
        playing = true;
        m_logger->info("{} Burn in test cycle: {}", m_loggingPrefix, ++runs);
    });
    m_timerTest.start(3000);
}

void MainWindow::actionPreviewBurnIn() {
    m_testMode = true;
    connect(&m_timerTest, &QTimer::timeout, [&]() {
        QApplication::beep();
        static bool playing = false;
        static int runs = 0;
        ui->labelSinger->setText("Preview burn-in run (" + QString::number(runs) + ")");
        int randomNum{0};
        if (m_karaokeSongsModel.rowCount(QModelIndex()) > 1)
        {
            auto dist = std::uniform_int_distribution<int>(0, m_karaokeSongsModel.rowCount(QModelIndex()) - 1);
            randomNum = dist(rng);
        }
        m_logger->info("{} randomNum: {}", m_loggingPrefix, randomNum);
        ui->tableViewDB->selectRow(randomNum);
        ui->tableViewDB->scrollTo(ui->tableViewDB->selectionModel()->selectedRows().at(0));
        auto selRow = ui->tableViewDB->selectionModel()->selectedRows().at(0);
        int songId = selRow.sibling(selRow.row(), TableModelKaraokeSongs::COL_ID).data().toInt();
        previewKaraokeSong(m_karaokeSongsModel.getPath(songId));
        m_logger->info("{} Preview burn-in test cycle: {}", m_loggingPrefix, ++runs);
    });
    m_timerTest.start(3250);
}

void MainWindow::actionCdgDecodeTorture() {
    connect(&m_timerTest, &QTimer::timeout, [&]() {
        QApplication::beep();
        static int runs = 0;
        m_logger->info("{} Karaoke torture test timer timeout", m_loggingPrefix);
        m_logger->info("{} num songs in db: {}", m_loggingPrefix, m_karaokeSongsModel.rowCount(QModelIndex()));
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        ui->tableViewDB->scrollToBottom();
        int randomNum{0};
        if (m_karaokeSongsModel.rowCount(QModelIndex()) > 0)
        {
            auto dist = std::uniform_int_distribution<int>(0, m_karaokeSongsModel.rowCount(QModelIndex()) - 1);
            randomNum = dist(rng);
        }
        m_logger->info("{} randomNum: {}", m_loggingPrefix, randomNum);
        ui->tableViewDB->selectRow(randomNum);
        ui->tableViewDB->scrollTo(ui->tableViewDB->selectionModel()->selectedRows().at(0));
        QString karaokeFilePath = ui->tableViewDB->selectionModel()->selectedRows(5).at(0).data().toString();
        if (!karaokeFilePath.endsWith("zip", Qt::CaseInsensitive) &&
            !karaokeFilePath.endsWith("cdg", Qt::CaseInsensitive)) {
            return;
        }
        play(karaokeFilePath);
        ui->labelSinger->setText("Torture run (" + QString::number(++runs) + ")");
    });
    m_timerTest.start(2000);
}

void MainWindow::writeGstPipelineDiagramToDisk() {
    QString outputFolder = QStandardPaths::standardLocations(QStandardPaths::PicturesLocation).at(0);
    m_mediaBackendKar.writePipelinesGraphToFile(outputFolder);
    m_mediaBackendBm.writePipelinesGraphToFile(outputFolder);
    m_mediaBackendSfx.writePipelinesGraphToFile(outputFolder);
}

void MainWindow::comboBoxSearchTypeIndexChanged(int index) {
    switch (index) {
        case 1:
            m_karaokeSongsModel.setSearchType(TableModelKaraokeSongs::SEARCH_TYPE_ARTIST);
            break;
        case 2:
            m_karaokeSongsModel.setSearchType(TableModelKaraokeSongs::SEARCH_TYPE_TITLE);
            break;
        default:
            m_karaokeSongsModel.setSearchType(TableModelKaraokeSongs::SEARCH_TYPE_ALL);
            break;
    }
}

void MainWindow::actionDocumentation() {
    QDesktopServices::openUrl(QUrl("https://docs.openkj.org"));
}

void MainWindow::buttonHistoryPlayClicked()
{
    const auto rows = ui->tableViewHistory->selectionModel()->selectedRows();
    if (rows.isEmpty())
        return;
    const auto index = rows.first();
    const auto path = index.siblingAtColumn(TableModelHistorySongs::PATH).data().toString();
    const auto singer = m_rotModel.getSingerByName(m_historySongsModel.currentSingerName());
    requestKaraokePlayback({
        .song = {.id = -1, .singerId = singer.id, .dbSongId = m_karaokeSongsModel.getIdForPath(path),
                 .keyChange = index.siblingAtColumn(TableModelHistorySongs::KEY_CHANGE).data().toInt(),
                 .artist = index.siblingAtColumn(TableModelHistorySongs::ARTIST).data().toString(),
                 .title = index.siblingAtColumn(TableModelHistorySongs::TITLE).data().toString(),
                 .songId = index.siblingAtColumn(TableModelHistorySongs::SONGID).data().toString(), .path = path}
    }, InterruptionWarning::Playing);
}

void MainWindow::buttonHistoryToQueueClicked() {
    const auto selRows = ui->tableViewHistory->selectionModel()->selectedRows();
    if (selRows.empty())
        return;

    struct SelectedSong {
        QString path;
        int key;
    };
    QList<SelectedSong> songs;
    songs.reserve(selRows.size());
    for (const auto &index : selRows)
        songs.append({index.siblingAtColumn(TableModelHistorySongs::PATH).data().toString(),
                      index.siblingAtColumn(TableModelHistorySongs::KEY_CHANGE).data().toInt()});
    const int singerId = m_rotModel.getSingerByName(m_historySongsModel.currentSingerName()).id;
    for (const auto &[path, key] : songs) {
        const int dbSongId = m_karaokeSongsModel.getIdForPath(path);
        if (dbSongId == -1) {
            QMessageBox::warning(this,
                                 "Unable to add history song",
                                 "Unable to find a matching song in the database for the selected "
                                 "history song.  This usually happens when a file that was once in "
                                 "OpenKJ's database has been removed or renamed outside of OpenKJ\n\n"
                                 "Song: " + path
            );
            continue;
        }
        m_qModel.songAddSlot(dbSongId, singerId, key);
    }
    ui->tableViewHistory->clearSelection();
    ui->tabWidgetQueue->setCurrentIndex(0);
}

void MainWindow::tableViewHistoryDoubleClicked([[maybe_unused]]const QModelIndex &index) {
    switch (ui->comboBoxHistoryDblClick->currentIndex()) {
        case 0:
            buttonHistoryToQueueClicked();
            break;
        case 1:
            buttonHistoryPlayClicked();
            break;
    }
}

void MainWindow::tableViewHistoryContextMenu(const QPoint &pos) {
    const auto rows = ui->tableViewHistory->selectionModel()->selectedRows(TableModelHistorySongs::SONG_ID);
    const auto selCount = rows.size();
    if (selCount == 1) {
        QModelIndex index = ui->tableViewHistory->indexAt(pos);
        if (index.isValid()) {
            QMenu contextMenu(this);
            const auto path = index.siblingAtColumn(TableModelHistorySongs::PATH).data().toString();
            const int songId = index.siblingAtColumn(TableModelHistorySongs::SONG_ID).data().toInt();
            contextMenu.addAction("Preview", [this, path]() {
                previewKaraokeSong(path);
            });
            contextMenu.addAction("Play", this, &MainWindow::buttonHistoryPlayClicked);
            contextMenu.addAction("Add to queue", this, &MainWindow::buttonHistoryToQueueClicked);
            contextMenu.addSeparator();
            contextMenu.addAction("Delete", [this, songId]() {
                QMessageBox msgBox;
                msgBox.setText("Delete song from singer history?");
                msgBox.setIcon(QMessageBox::Warning);
                msgBox.setInformativeText("Are you sure you want to remove this song from the singer's history?");
                msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
                msgBox.setDefaultButton(QMessageBox::Cancel);
                int ret = msgBox.exec();
                if (ret == QMessageBox::Cancel)
                    return;
                m_historySongsModel.deleteSong(songId);
                ui->tableViewHistory->clearSelection();
            });
            contextMenu.exec(QCursor::pos());
        }
    } else if (selCount > 1) {
        QMenu contextMenu(this);
        contextMenu.addAction("Add to queue", this, &MainWindow::buttonHistoryToQueueClicked);
        contextMenu.addSeparator();
        QList<int> songIds;
        songIds.reserve(rows.size());
        for (const auto &row : rows)
            songIds.append(row.data().toInt());
        contextMenu.addAction("Delete", [this, songIds]() {
            QMessageBox msgBox;
            msgBox.setText("Delete songs from singer history?");
            msgBox.setIcon(QMessageBox::Warning);
            msgBox.setInformativeText("Are you sure you want to remove these songs from the singer's history?");
            msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
            msgBox.setDefaultButton(QMessageBox::Cancel);
            int ret = msgBox.exec();
            if (ret == QMessageBox::Cancel)
                return;
            for (int songId : songIds)
                m_historySongsModel.deleteSong(songId);
            ui->tableViewHistory->clearSelection();
        });

        contextMenu.exec(QCursor::pos());
    }
}

void MainWindow::actionBreakMusicTorture() {
    m_tableModelPlaylists->select();
    bmAddPlaylist("torture");
    m_tableModelPlaylists->select();
    ui->comboBoxBmPlaylists->setCurrentText("torture");
    ui->tableViewBmDb->selectAll();
    auto mimeData = m_tableModelBreakSongs.mimeData(ui->tableViewBmDb->selectionModel()->selectedIndexes());
    auto throwaway = m_tableModelPlaylistSongs.dropMimeData(mimeData, Qt::CopyAction, 0, 3, QModelIndex());

    connect(&m_timerTest, &QTimer::timeout, [&]() {
        QApplication::beep();
        static int runs = 0;
        m_logger->info("{} Karaoke torture test timer timeout", m_loggingPrefix);
        ui->tableViewBmPlaylist->selectRow(0);
        tableViewBmPlaylistDoubleClicked(ui->tableViewBmPlaylist->selectionModel()->selectedRows().at(0));
        m_logger->info("{} test runs: {}", m_loggingPrefix, ++runs);
    });
    m_timerTest.start(2000);
}

void MainWindow::tableViewBmDbClicked([[maybe_unused]]const QModelIndex &index) {
#ifdef Q_OS_WIN
    ui->tableViewBmPlaylist->setAttribute(Qt::WA_AcceptDrops, false);
    ui->tableViewBmPlaylist->setAttribute(Qt::WA_AcceptDrops, true);
#endif
}

void MainWindow::setBmPlayingTitle(const QString &title)
{
    ui->labelBmPlaying->setText(title);
    ui->labelQuickBmPlaying->setText(title);
}

void MainWindow::resetBmLabels() {
    setBmPlayingTitle(tr("None"));
    ui->labelBmNext->setText("None");
    ui->labelBmDuration->setText("00:00");
    ui->labelBmRemaining->setText("00:00");
    ui->labelBmPosition->setText("00:00");
    ui->sliderBmPosition->setValue(0);
}

void MainWindow::actionBurnInEosJump() {
    m_testMode = true;
    emit ui->buttonClearRotation->clicked();
    for (auto i = 0; i < 21; i++) {
        auto singerName = "Test Singer " + QString::number(i);
        m_rotModel.singerAdd(singerName);
        // m_rotModel.regularDelete(singerName);
    }
    connect(&m_timerTest, &QTimer::timeout, [&]() {
        QApplication::beep();
        static bool playing = false;
        static int runs = 0;
        auto dist = std::uniform_int_distribution<int>(0, 19);
        m_rotModel.singerMove(dist(rng), dist(rng));
        ui->tableViewRotation->selectRow(dist(rng));
        int randomNum{0};
        if (m_karaokeSongsModel.rowCount(QModelIndex()) > 1)
        {
            dist = std::uniform_int_distribution<int>(0, m_karaokeSongsModel.rowCount(QModelIndex()) - 1);
            randomNum = dist(rng);
        }
        m_logger->info("{} randomNum: {}", m_loggingPrefix, randomNum);
        ui->tableViewDB->selectRow(randomNum);
        ui->tableViewDB->scrollTo(ui->tableViewDB->selectionModel()->selectedRows().at(0));
        emit ui->tableViewDB->doubleClicked(ui->tableViewDB->selectionModel()->selectedRows().at(0));
        ui->tableViewQueue->selectRow(m_qModel.rowCount() - 1);
        ui->tableViewQueue->scrollTo(ui->tableViewQueue->selectionModel()->selectedRows().at(0));
        if (m_qModel.rowCount() > 2) {
            dist = std::uniform_int_distribution<int>(0, m_qModel.rowCount() - 1);
            int newPos = dist(rng);
            m_qModel.move(m_qModel.rowCount() - 1, newPos);
            ui->tableViewQueue->selectRow(newPos);
            ui->tableViewQueue->scrollTo(ui->tableViewQueue->selectionModel()->selectedRows().at(0));
        }
        auto idx = ui->tableViewQueue->selectionModel()->selectedRows().at(0);
        emit ui->tableViewQueue->doubleClicked(idx);
        ui->tableViewQueue->selectRow(idx.row());
        playing = true;
        QTimer::singleShot(500, [&]() {
            auto duration = m_mediaBackendKar.duration();
            auto jumpPoint = duration - 10000;
            m_mediaBackendKar.setPosition(jumpPoint);
        });
        m_logger->info("{} Burn in test cycle: {}", m_loggingPrefix, ++runs);
        ui->labelSinger->setText("Torture run (" + QString::number(runs) + ")");
    });
    m_timerTest.start(13000);
}

void MainWindow::showAddSingerDialog() {
    auto dlgAddSinger = findChild<DlgAddSinger *>(QString(), Qt::FindDirectChildrenOnly);
    if (dlgAddSinger == nullptr)
    {
        dlgAddSinger = new DlgAddSinger(m_rotModel, this);
        connect(dlgAddSinger, &DlgAddSinger::finished, dlgAddSinger, &DlgAddSinger::deleteLater);
        connect(dlgAddSinger, &DlgAddSinger::newSingerAdded, [&](auto pos) {
            ui->tableViewRotation->selectRow(pos);
            ui->lineEdit->setFocus();
        });
        dlgAddSinger->show();
    } else
        dlgAddSinger->raise();
}


