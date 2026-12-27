/*
 * Copyright (c) 2013-2019 Thomas Isaac Lightburn
 *
 *
 * This file is part of OpenKJ.
 *
 * OpenKJ is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "dlgsettings.h"
#include "ui_dlgsettings.h"
#include <QGuiApplication>
#include <QFontDialog>
#include <QColorDialog>
#include <QFileDialog>
#include <QImageReader>
#include <QStandardPaths>
#include <QMessageBox>
#include <QSqlQuery>
#include <QtSql>
#include <QXmlStreamWriter>
#include <QNetworkReply>
#include <QAuthenticator>
#include <QKeySequenceEdit>
#include "audiorecorder.h"
#include <QTimer>
#include <QScreen>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QHash>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>
#include <initializer_list>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <QMediaDevices>

namespace {

QString browseDisplayImage(QWidget *parent, const QString &title, const QString &currentPath, bool allowVideo = false)
{
    const auto directory = currentPath.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)
        : QFileInfo(currentPath).absolutePath();
    QStringList patterns;
    for (const auto &format : QImageReader::supportedImageFormats())
        patterns.append(QStringLiteral("*.%1").arg(QString::fromLatin1(format)));
    if (allowVideo)
        patterns.append({"*.mp4", "*.mov", "*.m4v"});
    const auto filter = allowVideo ? DlgSettings::tr("Images and videos (%1)") : DlgSettings::tr("Images (%1)");
    const auto path = QFileDialog::getOpenFileName(parent, title, directory, filter.arg(patterns.join(' ')));
    if (!path.isEmpty() && !(allowVideo && VideoDisplay::isBackgroundVideo(path)) && QImageReader(path).read().isNull()) {
        QMessageBox::warning(parent, DlgSettings::tr("Image load error"), DlgSettings::tr("Could not open the selected image."));
        return {};
    }
    return path;
}

} // namespace

DlgSettings::DlgSettings(MediaBackend &AudioBackend, MediaBackend &BmAudioBackend, OKJSongbookAPI &songbookAPI,
                         QWidget *parent) :
        QDialog(parent),
        kAudioBackend(AudioBackend),
        bmAudioBackend(BmAudioBackend),
        songbookApi(songbookAPI),
        ui(new Ui::DlgSettings) {
    m_logger = spdlog::get("logger");
    m_pageSetupDone = false;
    networkManager = new QNetworkAccessManager(this);
    ui->setupUi(this);
    const int singerDisplayIndex = ui->tabWidgetMain->indexOf(ui->tabWidgetPage2);
    const QString singerDisplayTitle = ui->tabWidgetMain->tabText(singerDisplayIndex);
    ui->tabWidgetMain->removeTab(singerDisplayIndex);
    ui->displayTabs->addTab(ui->tabWidgetPage2, singerDisplayTitle);
    // Let the tab pane paint the background behind the scrollable controls.
    ui->scrollArea->viewport()->setAutoFillBackground(false);
    ui->scrollAreaWidgetContents->setAutoFillBackground(false);
    ui->scrollArea_2->viewport()->setAutoFillBackground(false);
    ui->scrollAreaWidgetContents_2->setAutoFillBackground(false);
    m_settings.restoreWindowState(this);
    ui->checkBoxHardwareAccel->setChecked(m_settings.hardwareAccelEnabled());
    setFont(m_settings.applicationFont());
#ifdef Q_OS_MACOS
    ui->checkBoxHardwareAccel->setHidden(true);
#endif
    ui->comboBoxConsoleLogLevel->addItems(
            {
                    "Disabled",
                    "Critical",
                    "Error",
                    "Warning",
                    "Info",
                    "Debug",
                    "Trace"
            }
    );
    ui->comboBoxFileLogLevel->addItems(
            {
                    "Disabled",
                    "Critical",
                    "Error",
                    "Warning",
                    "Info",
                    "Debug",
                    "Trace"
            }
    );
    ui->comboBoxConsoleLogLevel->setCurrentIndex(m_settings.getConsoleLogLevel());
    ui->comboBoxFileLogLevel->setCurrentIndex(m_settings.getFileLogLevel());
    if (!m_logger || m_logger->sinks().size() < 2) {
        auto *notice = new QLabel(tr("Restart OpenKJ to enable file logging."), ui->groupBox_7);
        notice->setWordWrap(true);
        ui->verticalLayout_3->addWidget(notice);
    }
    connect(ui->comboBoxConsoleLogLevel, qOverload<int>(&QComboBox::currentIndexChanged), this, &DlgSettings::comboBoxConsoleLogLevelChanged);
    connect(ui->comboBoxFileLogLevel, qOverload<int>(&QComboBox::currentIndexChanged), this, &DlgSettings::comboBoxFileLogLevelChanged);
    ui->tabWidgetMain->setCurrentIndex(0);
    ui->checkBoxDbSkipValidation->setChecked(m_settings.dbSkipValidation());
    ui->checkBoxLazyLoadDurations->setChecked(m_settings.dbLazyLoadDurations());
    ui->checkBoxScanNormalization->setChecked(m_settings.dbScanNormalization());
    ui->checkBoxMonitorDirs->setChecked(m_settings.dbDirectoryWatchEnabled());
    ui->groupBoxShowDuration->setChecked(m_settings.cdgRemainEnabled());
    ui->cbxRotShowNextSong->setChecked(m_settings.rotationShowNextSong());
    ui->checkBoxCdgPrescaling->setChecked(m_settings.cdgPrescalingEnabled());
    ui->checkBoxCurrentSingerTop->setChecked(m_settings.rotationAltSortOrder());
    ui->checkBoxNormalizeKaraoke->setChecked(m_settings.normalizeKaraokeAudio());
    ui->checkBoxNormalizeBreakMusic->setChecked(m_settings.normalizeBreakMusicAudio());
    connect(ui->checkBoxNormalizeKaraoke, &QCheckBox::toggled, this, [this](bool enabled) {
        m_settings.setNormalizeKaraokeAudio(enabled);
        kAudioBackend.setAudioNormalizationEnabled(enabled);
        emit karaokeNormalizationChanged(enabled);
    });
    connect(ui->checkBoxNormalizeBreakMusic, &QCheckBox::toggled, this, [this](bool enabled) {
        m_settings.setNormalizeBreakMusicAudio(enabled);
        bmAudioBackend.setAudioNormalizationEnabled(enabled);
    });
    const auto outputHint = tr("Changes apply after stopping and starting playback. "
                               "Only Default follows the system output.");
    ui->comboBoxKAudioDevices->setToolTip(outputHint);
    ui->comboBoxBAudioDevices->setToolTip(outputHint);
    ui->checkBoxShowAddDlgOnDbDblclk->setChecked(m_settings.dbDoubleClickAddsSong());
    ui->checkBoxBreakOutputFollowsKaraoke->setChecked(m_settings.audioOutputBmFollowsKaraoke());
    ui->comboBoxPreviewAudioDevices->setToolTip(tr("Output changes apply when you open a preview."));
    ui->checkBoxPreviewStartsMuted->setChecked(m_settings.previewStartsMuted());
    refreshAudioOutputs();
    auto *mediaDevices = new QMediaDevices(this);
    connect(mediaDevices, &QMediaDevices::audioOutputsChanged, this, &DlgSettings::refreshAudioOutputs);
    ui->checkBoxProgressiveSearch->setChecked(m_settings.progressiveSearchEnabled());
    ui->horizontalSliderTickerSpeed->setValue(m_settings.tickerSpeed());
    QString ss = ui->pushButtonTextColor->styleSheet();
    QColor clr = m_settings.tickerTextColor();
    ss.replace("0,0,0", QString(QString::number(clr.red()) + "," + QString::number(clr.green()) + "," +
                                QString::number(clr.blue())));
    ui->pushButtonTextColor->setStyleSheet(ss);
    ss = ui->pushButtonBgColor->styleSheet();
    clr = m_settings.tickerBgColor();
    ss.replace("0,0,0", QString(QString::number(clr.red()) + "," + QString::number(clr.green()) + "," +
                                QString::number(clr.blue())));
    ui->pushButtonBgColor->setStyleSheet(ss);
    ss = ui->btnAlertTxtColor->styleSheet();
    clr = m_settings.alertTxtColor();
    ss.replace("0,0,0", QString(QString::number(clr.red()) + "," + QString::number(clr.green()) + "," +
                                QString::number(clr.blue())));
    ui->btnAlertTxtColor->setStyleSheet(ss);
    ss = ui->btnAlertBgColor->styleSheet();
    clr = m_settings.alertBgColor();
    ss.replace("0,0,0", QString(QString::number(clr.red()) + "," + QString::number(clr.green()) + "," +
                                QString::number(clr.blue())));
    ui->btnAlertBgColor->setStyleSheet(ss);

    ss = ui->btnDurationFontColor->styleSheet();
    clr = m_settings.cdgRemainTextColor();
    ss.replace("0,0,0", QString(QString::number(clr.red()) + "," + QString::number(clr.green()) + "," +
                                QString::number(clr.blue())));
    ui->btnDurationFontColor->setStyleSheet(ss);

    ss = ui->btnDurationBgColor->styleSheet();
    clr = m_settings.cdgRemainBgColor();
    ss.replace("0,0,0", QString(QString::number(clr.red()) + "," + QString::number(clr.green()) + "," +
                                QString::number(clr.blue())));
    ui->btnDurationBgColor->setStyleSheet(ss);

    if (m_settings.tickerFullRotation())
        ui->radioButtonFullRotation->setChecked(true);
    else
        ui->radioButtonPartialRotation->setChecked(true);
    ui->spinBoxTickerSingers->setValue(m_settings.tickerShowNumSingers());
    ui->groupBoxRequestServer->setChecked(m_settings.requestServerEnabled());
    ui->lineEditUrl->setText(m_settings.requestServerUrl());
    ui->lineEditApiKey->setText(m_settings.requestServerApiKey());
    ui->checkBoxIgnoreCertErrors->setChecked(m_settings.requestServerIgnoreCertErrors());
    if (m_settings.bgMode() == Settings::BG_MODE_SLIDESHOW)
        ui->rbSlideshow->setChecked(true);
    else
        ui->rbBgImage->setChecked(true);
    ui->lineEditCdgBackground->setText(m_settings.cdgDisplayBackgroundImage());
    ui->lineEditSlideshowDir->setText(m_settings.bgSlideShowDir());
    const auto updateBackgroundControls = [this] {
        const bool slideshow = ui->rbSlideshow->isChecked();
        ui->lineEditCdgBackground->setEnabled(!slideshow);
        ui->pushButtonBrowse->setEnabled(!slideshow);
        ui->pushButtonClearBgImg->setEnabled(!slideshow && !ui->lineEditCdgBackground->text().isEmpty());
        ui->lineEditSlideshowDir->setEnabled(slideshow);
        ui->pushButtonSlideshowBrowse->setEnabled(slideshow);
        ui->labelSlideshowInterval->setEnabled(slideshow);
        ui->spinBoxSlideshowInterval->setEnabled(slideshow);
    };
    updateBackgroundControls();
    connect(ui->rbSlideshow, &QRadioButton::toggled, this, [this, updateBackgroundControls](bool slideshow) {
        const auto mode = slideshow ? Settings::BG_MODE_SLIDESHOW : Settings::BG_MODE_IMAGE;
        m_settings.setBgMode(mode);
        updateBackgroundControls();
        emit bgModeChanged(mode);
    });
    connect(ui->lineEditCdgBackground, &QLineEdit::textChanged, this, updateBackgroundControls);
    const auto showIdleLogoPath = [this](const QString &path) {
        const bool hasLogo = !path.isEmpty();
        ui->lineEditCdgIdleLogo->setText(path);
        ui->lineEditCdgIdleLogo->setToolTip(path);
        ui->pushButtonClearCdgIdleLogo->setEnabled(hasLogo);
        ui->labelCdgIdleLogoSize->setEnabled(hasLogo);
        ui->spinBoxCdgIdleLogoSize->setEnabled(hasLogo);
        ui->checkBoxCdgIdleLogoShadow->setEnabled(hasLogo);
    };
    showIdleLogoPath(m_settings.cdgDisplayIdleLogo());
    const auto setIdleLogoPath = [this, showIdleLogoPath](const QString &path) {
        m_settings.setCdgDisplayIdleLogo(path);
        showIdleLogoPath(path);
        emit cdgIdleLogoChanged();
    };
    connect(ui->pushButtonBrowseCdgIdleLogo, &QPushButton::clicked, this, [this, setIdleLogoPath] {
        const auto path = browseDisplayImage(this, tr("Select Singer Display logo"), m_settings.cdgDisplayIdleLogo());
        if (!path.isEmpty())
            setIdleLogoPath(path);
    });
    connect(ui->pushButtonClearCdgIdleLogo, &QPushButton::clicked, this, [setIdleLogoPath] { setIdleLogoPath({}); });
    ui->spinBoxCdgIdleLogoSize->setValue(m_settings.cdgDisplayIdleLogoSize());
    ui->checkBoxCdgIdleLogoShadow->setChecked(m_settings.cdgDisplayIdleLogoShadow());
    connect(ui->spinBoxCdgIdleLogoSize, qOverload<int>(&QSpinBox::valueChanged), this, [this](int percent) {
        m_settings.setCdgDisplayIdleLogoSize(percent);
        emit cdgIdleLogoAppearanceChanged();
    });
    connect(ui->checkBoxCdgIdleLogoShadow, &QCheckBox::toggled, this, [this](bool enabled) {
        m_settings.setCdgDisplayIdleLogoShadow(enabled);
        emit cdgIdleLogoAppearanceChanged();
    });
    ui->checkBoxFader->setChecked(m_settings.audioUseFader());
    ui->checkBoxDownmix->setChecked(m_settings.audioDownmix());
    ui->checkBoxSilenceDetection->setChecked(m_settings.audioDetectSilence());
    ui->checkBoxFaderBm->setChecked(m_settings.audioUseFaderBm());
    ui->checkBoxDownmixBm->setChecked(m_settings.audioDownmixBm());
    ui->doubleSpinBoxBreakMusicCrossfade->setValue(m_settings.breakMusicCrossfadeSeconds());
    ui->spinBoxInterval->setValue(m_settings.requestServerInterval());
    ui->spinBoxSystemId->setMaximum(songbookApi.entitledSystemCount());
    ui->spinBoxSystemId->setValue(m_settings.systemId());
    ui->spinBoxCdgOffsetTop->setValue(m_settings.cdgOffsetTop());
    ui->spinBoxCdgOffsetBottom->setValue(m_settings.cdgOffsetBottom());
    ui->spinBoxCdgOffsetLeft->setValue(m_settings.cdgOffsetLeft());
    ui->spinBoxCdgOffsetRight->setValue(m_settings.cdgOffsetRight());
    ui->spinBoxSlideshowInterval->setValue(m_settings.slideShowInterval());

    AudioRecorder recorder;
    QStringList inputs = recorder.getDeviceList();
    QStringList codecs = recorder.getCodecs();
    ui->groupBoxRecording->setChecked(m_settings.recordingEnabled());
    ui->comboBoxDevice->addItems(inputs);
    ui->comboBoxCodec->addItems(codecs);
    QString recordingInput = m_settings.recordingInput();
    if (recordingInput == "undefined")
        ui->comboBoxDevice->setCurrentIndex(0);
    else
        ui->comboBoxDevice->setCurrentIndex(ui->comboBoxDevice->findText(m_settings.recordingInput()));
    QString recordingCodec = m_settings.recordingCodec();
    if (recordingCodec == "undefined")
        ui->comboBoxCodec->setCurrentIndex(1);
    else
        ui->comboBoxCodec->setCurrentIndex(ui->comboBoxCodec->findText(m_settings.recordingCodec()));
    ui->comboBoxRecordingSource->addItem(tr("Board / input only"));
#ifdef Q_OS_MACOS
    ui->comboBoxRecordingSource->addItem(tr("OpenKJ mix"));
    ui->comboBoxRecordingSource->setCurrentIndex(m_settings.recordingUsesOpenKjMix() ? 1 : 0);
#endif
    ui->spinBoxRecordingMic->setValue(m_settings.recordingMicLevel());
    ui->spinBoxRecordingMusic->setValue(m_settings.recordingMusicLevel());
    const auto showMixLevels = [this](int source) {
        const bool mixing = source == 1;
        ui->labelRecordingMic->setVisible(mixing);
        ui->labelRecordingMusic->setVisible(mixing);
        ui->spinBoxRecordingMic->setVisible(mixing);
        ui->spinBoxRecordingMusic->setVisible(mixing);
    };
    showMixLevels(ui->comboBoxRecordingSource->currentIndex());
    connect(ui->comboBoxRecordingSource, &QComboBox::currentIndexChanged, this, [this, showMixLevels](int source) {
        m_settings.setRecordingUsesOpenKjMix(source == 1);
        showMixLevels(source);
    });
    const auto updateMixLevels = [this](int) {
        const int mic = ui->spinBoxRecordingMic->value();
        const int music = ui->spinBoxRecordingMusic->value();
        m_settings.setRecordingMixLevels(mic, music);
        emit recordingMixLevelsChanged(mic, music);
    };
    connect(ui->spinBoxRecordingMic, &QSpinBox::valueChanged, this, updateMixLevels);
    connect(ui->spinBoxRecordingMusic, &QSpinBox::valueChanged, this, updateMixLevels);
    ui->comboBoxUpdateBranch->addItem(tr("Regular releases"));
    ui->comboBoxUpdateBranch->addItem(tr("Include previews"));
    ui->cbxTheme->addItem("OS Native");
    ui->cbxTheme->addItem("Fusion Dark");
    ui->cbxTheme->addItem("Fusion Light");
    ui->cbxTheme->setCurrentIndex(m_settings.theme());
    ui->lineEditOutputDir->setText(m_settings.recordingOutputDir());
    ui->cbxTickerShowRotationInfo->setChecked(m_settings.tickerShowRotationInfo());
    ui->groupBoxTicker->setChecked(m_settings.tickerEnabled());
    const auto updateTickerRotationControls = [this] {
        const bool showRotation = ui->groupBoxTicker->isChecked() && ui->cbxTickerShowRotationInfo->isChecked();
        const bool showCount = showRotation && ui->radioButtonPartialRotation->isChecked();
        ui->radioButtonFullRotation->setEnabled(showRotation);
        ui->radioButtonPartialRotation->setEnabled(showRotation);
        ui->spinBoxTickerSingers->setEnabled(showCount);
        ui->labelTickerSingers->setEnabled(showCount);
    };
    updateTickerRotationControls();
    connect(ui->groupBoxTicker, &QGroupBox::toggled, this, updateTickerRotationControls);
    connect(ui->cbxTickerShowRotationInfo, &QCheckBox::toggled, this, updateTickerRotationControls);
    connect(ui->radioButtonPartialRotation, &QRadioButton::toggled, this, updateTickerRotationControls);
    ui->lineEditTickerMessage->setText(m_settings.tickerCustomString());
    ui->fontComboBox->setFont(m_settings.applicationFont());
    ui->spinBoxAppFontSize->setValue(m_settings.applicationFont().pointSize());
    ui->checkBoxIncludeEmptySingers->setChecked(!m_settings.estimationSkipEmptySingers());
    ui->spinBoxDefaultPadTime->setValue(m_settings.estimationSingerPad());
    ui->spinBoxDefaultSongDuration->setValue(m_settings.estimationEmptySongLength());
    ui->checkBoxDisplayCurrentRotationPosition->setChecked(m_settings.rotationDisplayPosition());
    ui->spinBoxAADelay->setValue(m_settings.karaokeAATimeout());
    ui->checkBoxKAA->setChecked(m_settings.karaokeAutoAdvance());
    ui->checkBoxShowKAAAlert->setChecked(m_settings.karaokeAAAlertEnabled());
    ui->cbxQueueRemovalWarning->setChecked(m_settings.showQueueRemovalWarning());
    ui->cbxSingerRemovalWarning->setChecked(m_settings.showSingerRemovalWarning());
    ui->cbxSongInterruptionWarning->setChecked(m_settings.showSongInterruptionWarning());
    ui->cbxBmAutostart->setChecked(m_settings.bmAutoStart());
    ui->cbxIgnoreApos->setChecked(m_settings.ignoreAposInSearch());
    ui->spinBoxVideoOffset->setValue(m_settings.videoOffsetMs());
    ui->cbxStopPauseWarning->setChecked(m_settings.showSongPauseStopWarning());
    ui->cbxCheckUpdates->setChecked(m_settings.checkUpdates());
    ui->comboBoxUpdateBranch->setCurrentIndex(m_settings.updatesBranch());
    ui->lineEditDownloadsDir->setText(m_settings.storeDownloadDir());
    ui->lineEditLogDir->setText(m_settings.logDir());
    ui->checkBoxEnforceAspectRatio->setChecked(m_settings.enforceAspectRatio());
    ui->checkBoxTreatAllSingersAsRegs->setChecked(m_settings.treatAllSingersAsRegs());
    ui->cbxCrossFade->setChecked(m_settings.bmKCrossFade());
    ui->checkBoxKaraokeIntroTimedFade->setChecked(m_settings.karaokeIntroTimedFade());
    ui->spinBoxKaraokeIntroSilence->setValue(m_settings.karaokeIntroSilenceSeconds());
    const auto updateKaraokeIntroControls = [this] {
        const bool canTimeFade = ui->cbxCrossFade->isChecked();
        const bool canSetSilence = canTimeFade && ui->checkBoxKaraokeIntroTimedFade->isChecked();
        ui->checkBoxKaraokeIntroTimedFade->setEnabled(canTimeFade);
        ui->labelKaraokeIntroSilence->setEnabled(canSetSilence);
        ui->spinBoxKaraokeIntroSilence->setEnabled(canSetSilence);
    };
    updateKaraokeIntroControls();
    setupRotationDisplayPage();
    adjustSize();
    tickerFontChanged();
    tickerBgColorChanged();
    tickerTextColorChanged();
    tickerOutputModeChanged();
    tickerCustomStringChanged();
    tickerSpeedChanged();
    connect(ui->checkBoxTreatAllSingersAsRegs, &QCheckBox::toggled, this, &DlgSettings::treatAllSingersAsRegsChanged);
    connect(ui->checkBoxEnforceAspectRatio, &QCheckBox::toggled, this, [this](bool checked) {
        m_settings.setEnforceAspectRatio(checked);
        emit videoRenderingChanged();
    });
    connect(ui->checkBoxCdgPrescaling, &QCheckBox::toggled, this, [this](bool checked) {
        m_settings.setCdgPrescalingEnabled(checked);
        emit videoRenderingChanged();
    });
    connect(ui->spinBoxCdgOffsetTop, qOverload<int>(&QSpinBox::valueChanged), &m_settings, &Settings::setCdgOffsetTop);
    connect(ui->spinBoxCdgOffsetTop, qOverload<int>(&QSpinBox::valueChanged), this, &DlgSettings::cdgOffsetsChanged);
    connect(ui->spinBoxCdgOffsetBottom, qOverload<int>(&QSpinBox::valueChanged), &m_settings,
            &Settings::setCdgOffsetBottom);
    connect(ui->spinBoxCdgOffsetBottom, qOverload<int>(&QSpinBox::valueChanged), this, &DlgSettings::cdgOffsetsChanged);
    connect(ui->spinBoxCdgOffsetLeft, qOverload<int>(&QSpinBox::valueChanged), &m_settings,
            &Settings::setCdgOffsetLeft);
    connect(ui->spinBoxCdgOffsetLeft, qOverload<int>(&QSpinBox::valueChanged), this, &DlgSettings::cdgOffsetsChanged);
    connect(ui->spinBoxCdgOffsetRight, qOverload<int>(&QSpinBox::valueChanged), &m_settings,
            &Settings::setCdgOffsetRight);
    connect(ui->spinBoxCdgOffsetRight, qOverload<int>(&QSpinBox::valueChanged), this, &DlgSettings::cdgOffsetsChanged);
    connect(ui->spinBoxVideoOffset, qOverload<int>(&QSpinBox::valueChanged), &m_settings, &Settings::setVideoOffsetMs);
    connect(ui->spinBoxVideoOffset, qOverload<int>(&QSpinBox::valueChanged), this, &DlgSettings::videoOffsetChanged);
    connect(ui->spinBoxSlideshowInterval, qOverload<int>(&QSpinBox::valueChanged), &m_settings,
            &Settings::setSlideShowInterval);
    connect(ui->spinBoxSlideshowInterval, qOverload<int>(&QSpinBox::valueChanged), this,
            &DlgSettings::slideShowIntervalChanged);
    connect(ui->checkBoxKAA, &QCheckBox::toggled, this, &DlgSettings::karaokeAutoAdvanceChanged);
    connect(&m_settings, &Settings::showQueueRemovalWarningChanged, ui->cbxQueueRemovalWarning, &QCheckBox::setChecked);
    connect(&m_settings, &Settings::showSingerRemovalWarningChanged, ui->cbxSingerRemovalWarning,
            &QCheckBox::setChecked);
    connect(&m_settings, &Settings::showSongInterruptionWarningChanged, ui->cbxSongInterruptionWarning,
            &QCheckBox::setChecked);
    connect(&m_settings, &Settings::showSongStopPauseWarningChanged, ui->cbxStopPauseWarning, &QCheckBox::setChecked);
    connect(ui->cbxIgnoreApos, &QCheckBox::toggled, &m_settings, &Settings::setIgnoreAposInSearch);
    connect(ui->cbxCrossFade, &QCheckBox::toggled, &m_settings, &Settings::setBmKCrossfade);
    connect(ui->cbxCrossFade, &QCheckBox::toggled, this, updateKaraokeIntroControls);
    connect(ui->checkBoxKaraokeIntroTimedFade, &QCheckBox::toggled, &m_settings, &Settings::setKaraokeIntroTimedFade);
    connect(ui->checkBoxKaraokeIntroTimedFade, &QCheckBox::toggled, this, updateKaraokeIntroControls);
    connect(ui->spinBoxKaraokeIntroSilence, &QSpinBox::valueChanged, &m_settings,
            &Settings::setKaraokeIntroSilenceSeconds);
    connect(ui->cbxCheckUpdates, &QCheckBox::toggled, &m_settings, &Settings::setCheckUpdates);
    connect(ui->comboBoxUpdateBranch, qOverload<int>(&QComboBox::currentIndexChanged), &m_settings,
            &Settings::setUpdatesBranch);
    connect(ui->checkBoxDbSkipValidation, &QCheckBox::toggled, &m_settings, &Settings::dbSetSkipValidation);
    connect(ui->checkBoxLazyLoadDurations, &QCheckBox::toggled, &m_settings, &Settings::dbSetLazyLoadDurations);
    connect(ui->checkBoxScanNormalization, &QCheckBox::toggled, this, [this](bool enabled) {
        m_settings.dbSetScanNormalization(enabled);
        emit backgroundNormalizationScanChanged(enabled);
    });
    connect(ui->checkBoxMonitorDirs, &QCheckBox::toggled, &m_settings, &Settings::dbSetDirectoryWatchEnabled);
    connect(ui->spinBoxSystemId, qOverload<int>(&QSpinBox::valueChanged), &m_settings, &Settings::setSystemId);
    connect(ui->spinBoxSystemId, qOverload<int>(&QSpinBox::valueChanged), &songbookApi,
            &OKJSongbookAPI::configurationChanged);
    connect(ui->lineEditUrl, &QLineEdit::textEdited, this, &DlgSettings::cancelRequestServerTest);
    connect(ui->lineEditApiKey, &QLineEdit::textEdited, this, &DlgSettings::cancelRequestServerTest);
    connect(ui->checkBoxTreatAllSingersAsRegs, &QAbstractButton::toggled, &m_settings,
            &Settings::setTreatAllSingersAsRegs);
    connect(ui->checkBoxShowAddDlgOnDbDblclk, &QCheckBox::toggled,
            &m_settings, &Settings::setDbDoubleClickAddsSong);
    connect(networkManager, &QNetworkAccessManager::finished, this, &DlgSettings::onNetworkReply);
    connect(networkManager, &QNetworkAccessManager::sslErrors, this, &DlgSettings::onSslErrors);
    connect(ui->cbxQueueRemovalWarning, &QCheckBox::toggled, &m_settings, &Settings::setShowQueueRemovalWarning);
    connect(ui->cbxSingerRemovalWarning, &QCheckBox::toggled, &m_settings, &Settings::setShowSingerRemovalWarning);
    connect(ui->cbxSongInterruptionWarning, &QCheckBox::toggled, &m_settings,
            &Settings::setShowSongInterruptionWarning);
    connect(ui->cbxStopPauseWarning, &QCheckBox::toggled, &m_settings, &Settings::setShowSongPauseStopWarning);
    connect(ui->cbxTickerShowRotationInfo, &QCheckBox::toggled, &m_settings, &Settings::setTickerShowRotationInfo);
    connect(ui->cbxTickerShowRotationInfo, &QCheckBox::toggled, this, &DlgSettings::tickerOutputModeChanged);
    connect(&songbookApi, &OKJSongbookAPI::entitledSystemCountChanged, this, &DlgSettings::entitledSystemCountChanged);
    connect(ui->cbxRotShowNextSong, &QCheckBox::toggled, &m_settings, &Settings::setRotationShowNextSong);
    connect(ui->cbxRotShowNextSong, &QCheckBox::toggled, this, &DlgSettings::rotationShowNextSongChanged);
    setupHotkeysForm();
    m_pageSetupDone = true;
}

void DlgSettings::setupRotationDisplayPage()
{
    auto *page = new QWidget;
    page->setObjectName("rotationDisplaySettingsPage");
    auto *layout = new QVBoxLayout(page);
    auto *help = new QLabel(tr("Use the Rotation Window button in the main window to show upcoming singers. "
                              "Move it to your preferred screen, then double-click or press F11 for fullscreen. "
                              "Escape leaves fullscreen."), page);
    help->setWordWrap(true);
    layout->addWidget(help);
    auto *listGroup = new QGroupBox(tr("Upcoming singers"), page);
    auto *listLayout = new QFormLayout(listGroup);
    auto *singerLayout = new QComboBox(listGroup);
    singerLayout->setObjectName("comboBoxRotationDisplaySingerLayout");
    singerLayout->addItems({tr("Vertical list"), tr("Horizontal ticker")});
    singerLayout->setCurrentIndex(m_settings.rotationDisplayTicker() ? 1 : 0);
    listLayout->addRow(tr("Singer list style"), singerLayout);
    auto *tickerLabel = new QLineEdit(m_settings.rotationDisplayTickerLabel(), listGroup);
    tickerLabel->setObjectName("lineEditRotationDisplayTickerLabel");
    tickerLabel->setClearButtonEnabled(true);
    tickerLabel->setPlaceholderText(tr("Optional"));
    tickerLabel->setToolTip(tr("Shown between the last singer and the first singer on the ticker."));
    listLayout->addRow(tr("Ticker label"), tickerLabel);
    connect(tickerLabel, &QLineEdit::editingFinished, this, [this, tickerLabel] {
        const auto label = tickerLabel->text().trimmed();
        tickerLabel->setText(label);
        if (label == m_settings.rotationDisplayTickerLabel())
            return;
        m_settings.setRotationDisplayTickerLabel(label);
        emit rotationDisplaySettingsChanged();
    });
    auto *count = new QSpinBox(listGroup);
    count->setObjectName("spinBoxRotationDisplaySingers");
    count->setRange(1, 20);
    count->setValue(m_settings.rotationDisplaySingerCount());
    count->setToolTip(tr("Maximum names shown after filtering. Each singer appears at most once."));
    listLayout->addRow(tr("Number of singers to show"), count);
    connect(count, qOverload<int>(&QSpinBox::valueChanged), this, [this](int value) {
        m_settings.setRotationDisplaySingerCount(value);
        emit rotationDisplaySettingsChanged();
    });
    auto *empty = new QCheckBox(tr("Show empty singers on rotation display"), listGroup);
    empty->setObjectName("checkBoxRotationDisplayEmptySingers");
    empty->setChecked(m_settings.rotationDisplayShowEmptySingers());
    listLayout->addRow(empty);
    connect(empty, &QCheckBox::toggled, this, [this](bool checked) {
        m_settings.setRotationDisplayShowEmptySingers(checked);
        emit rotationDisplaySettingsChanged();
    });
    auto *hideNotes = new QCheckBox(tr("Hide text in parentheses in singer names"), listGroup);
    hideNotes->setObjectName("checkBoxRotationDisplayHideNameNotes");
    hideNotes->setChecked(m_settings.rotationDisplayHideNameNotes());
    hideNotes->setToolTip(tr("Show Austin (Wendy) as Austin in Now Singing and Up Next. "
                             "Full names are kept in the host controls and saved history."));
    listLayout->addRow(hideNotes);
    connect(hideNotes, &QCheckBox::toggled, this, [this](bool checked) {
        m_settings.setRotationDisplayHideNameNotes(checked);
        emit rotationDisplaySettingsChanged();
    });
    auto *summary = new QCheckBox(tr("Show total singers and estimated rotation duration"), listGroup);
    summary->setObjectName("checkBoxRotationDisplaySummary");
    summary->setChecked(m_settings.rotationDisplayShowSummary());
    listLayout->addRow(summary);
    connect(summary, &QCheckBox::toggled, this, [this](bool checked) {
        m_settings.setRotationDisplayShowSummary(checked);
        emit rotationDisplaySettingsChanged();
    });
    layout->addWidget(listGroup);
    auto *videoGroup = new QGroupBox(tr("Karaoke display"), page);
    auto *videoLayout = new QFormLayout(videoGroup);
    auto *showVideo = new QCheckBox(tr("Show CDG/video on rotation display"), videoGroup);
    showVideo->setObjectName("checkBoxRotationDisplayVideo");
    showVideo->setChecked(m_settings.rotationDisplayVideoEnabled());
    showVideo->setToolTip(tr("Shows the same karaoke lyrics or video as the singer window."));
    videoLayout->addRow(showVideo);
    auto *videoPosition = new QComboBox(videoGroup);
    videoPosition->setObjectName("comboBoxRotationDisplayVideoPosition");
    videoPosition->addItems({tr("Left of singer list"), tr("Right of singer list")});
    videoPosition->setCurrentIndex(m_settings.rotationDisplayVideoOnLeft() ? 0 : 1);
    videoLayout->addRow(tr("CDG/video position"), videoPosition);
    const auto updateLayoutControls = [singerLayout, tickerLabel, count, showVideo, videoPosition,
                                       tickerLabelCaption = listLayout->labelForField(tickerLabel),
                                       countLabel = listLayout->labelForField(count),
                                       positionLabel = videoLayout->labelForField(videoPosition)] {
        const bool vertical = singerLayout->currentIndex() == 0;
        tickerLabel->setEnabled(!vertical);
        tickerLabelCaption->setEnabled(!vertical);
        count->setEnabled(vertical);
        countLabel->setEnabled(vertical);
        const bool positionEnabled = vertical && showVideo->isChecked();
        videoPosition->setEnabled(positionEnabled);
        positionLabel->setEnabled(positionEnabled);
    };
    updateLayoutControls();
    connect(singerLayout, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, updateLayoutControls](int index) {
        m_settings.setRotationDisplayTicker(index == 1);
        updateLayoutControls();
        emit rotationDisplaySettingsChanged();
    });
    connect(showVideo, &QCheckBox::toggled, this, [this, updateLayoutControls](bool checked) {
        m_settings.setRotationDisplayVideoEnabled(checked);
        updateLayoutControls();
        emit rotationDisplaySettingsChanged();
    });
    connect(videoPosition, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
        m_settings.setRotationDisplayVideoOnLeft(index == 0);
        emit rotationDisplaySettingsChanged();
    });
    layout->addWidget(videoGroup);
    auto *appearance = new QGroupBox(tr("Appearance"), page);
    auto *appearanceLayout = new QFormLayout(appearance);
    auto *heading = new QCheckBox(tr("Show ‘Up Next’ heading"), appearance);
    heading->setObjectName("checkBoxRotationDisplayHeading");
    heading->setChecked(m_settings.rotationDisplayShowHeading());
    appearanceLayout->addRow(heading);
    connect(heading, &QCheckBox::toggled, this, [this](bool checked) {
        m_settings.setRotationDisplayShowHeading(checked);
        emit rotationDisplaySettingsChanged();
    });
    auto *fontButton = new QPushButton(m_settings.rotationDisplayFont().family(), appearance);
    appearanceLayout->addRow(tr("Font (scales down to fit)"), fontButton);
    connect(fontButton, &QPushButton::clicked, this, [this, fontButton] {
        bool accepted = false;
        const auto font = QFontDialog::getFont(&accepted, m_settings.rotationDisplayFont(), this);
        if (accepted) {
            m_settings.setRotationDisplayFont(font);
            fontButton->setText(font.family());
            emit rotationDisplaySettingsChanged();
        }
    });
    const auto addColour = [&](const QString &label, auto getter, auto setter) {
        auto *button = new QPushButton(appearance);
        const auto updateButton = [button](const QColor &color) {
            QPixmap swatch(20, 20);
            swatch.fill(color);
            button->setIcon(QIcon(swatch));
            button->setText(color.name());
        };
        updateButton((m_settings.*getter)());
        appearanceLayout->addRow(label, button);
        connect(button, &QPushButton::clicked, this, [this, getter, setter, updateButton] {
            const auto color = QColorDialog::getColor((m_settings.*getter)(), this);
            if (!color.isValid())
                return;
            (m_settings.*setter)(color);
            updateButton(color);
            emit rotationDisplaySettingsChanged();
        });
    };
    addColour(tr("Text colour"), &Settings::rotationDisplayTextColor, &Settings::setRotationDisplayTextColor);
    addColour(tr("Accent colour"), &Settings::rotationDisplayAccentColor, &Settings::setRotationDisplayAccentColor);
    addColour(tr("Background colour"), &Settings::rotationDisplayBackgroundColor, &Settings::setRotationDisplayBackgroundColor);
    const auto addPercentage = [&](const QString &label, int value, auto setter) {
        auto *control = new QSpinBox(appearance);
        control->setRange(0, 100);
        control->setSuffix(tr("%"));
        control->setValue(value);
        appearanceLayout->addRow(label, control);
        connect(control, &QSpinBox::valueChanged, this, [this, setter](int percent) {
            (m_settings.*setter)(percent);
            emit rotationDisplaySettingsChanged();
        });
    };
    addPercentage(tr("Singer row opacity"), m_settings.rotationDisplayRowOpacity(), &Settings::setRotationDisplayRowOpacity);
    const auto addImage = [&](const QString &label, auto getter, auto setter, bool allowVideo = false) {
        auto *imageRow = new QHBoxLayout;
        auto *imagePath = new QLineEdit(appearance);
        imagePath->setReadOnly(true);
        imagePath->setAccessibleName(label);
        imagePath->setPlaceholderText(tr("None"));
        auto *browseImage = new QPushButton(tr("Browse…"), appearance);
        auto *clearImage = new QPushButton(tr("Clear"), appearance);
        imageRow->addWidget(imagePath, 1);
        imageRow->addWidget(browseImage);
        imageRow->addWidget(clearImage);
        appearanceLayout->addRow(label, imageRow);
        const auto showImagePath = [imagePath, clearImage](const QString &path) {
            imagePath->setText(path);
            imagePath->setToolTip(path);
            clearImage->setEnabled(!path.isEmpty());
        };
        showImagePath((m_settings.*getter)());
        connect(browseImage, &QPushButton::clicked, this, [this, showImagePath, getter, setter, allowVideo] {
            const auto title = allowVideo ? tr("Select Rotation Display background") : tr("Select Rotation Display image");
            const auto path = browseDisplayImage(this, title, (m_settings.*getter)(), allowVideo);
            if (path.isEmpty())
                return;
            (m_settings.*setter)(path);
            showImagePath(path);
            emit rotationDisplaySettingsChanged();
        });
        connect(clearImage, &QPushButton::clicked, this, [this, showImagePath, setter] {
            (m_settings.*setter)({});
            showImagePath({});
            emit rotationDisplaySettingsChanged();
        });
        return imagePath;
    };
    addImage(tr("Background image or video"), &Settings::rotationDisplayBackgroundImage,
             &Settings::setRotationDisplayBackgroundImage, true);
    addPercentage(tr("Background dimming"), m_settings.rotationDisplayBackgroundDimming(),
                  &Settings::setRotationDisplayBackgroundDimming);
    auto *idleImagePath = addImage(tr("Idle image (lyrics/video pane)"), &Settings::rotationDisplayIdleImage,
                                  &Settings::setRotationDisplayIdleImage);
    auto *logoSize = new QSpinBox(appearance);
    logoSize->setObjectName("spinBoxRotationDisplayIdleLogoSize");
    logoSize->setRange(10, 100);
    logoSize->setSingleStep(5);
    logoSize->setKeyboardTracking(false);
    logoSize->setSuffix(tr("%"));
    logoSize->setToolTip(tr("Maximum width and height as a percentage of the lyrics/video pane."));
    logoSize->setValue(m_settings.rotationDisplayIdleLogoSize());
    auto *logoShadow = new QCheckBox(tr("Drop shadow"), appearance);
    logoShadow->setObjectName("checkBoxRotationDisplayIdleLogoShadow");
    logoShadow->setToolTip(tr("Add a soft shadow around the visible parts of a logo with transparency."));
    logoShadow->setChecked(m_settings.rotationDisplayIdleLogoShadow());
    auto *logoAppearance = new QHBoxLayout;
    logoAppearance->addWidget(logoSize);
    logoAppearance->addWidget(logoShadow);
    logoAppearance->addStretch();
    auto *logoSizeLabel = new QLabel(tr("Logo size"), appearance);
    logoSizeLabel->setBuddy(logoSize);
    appearanceLayout->addRow(logoSizeLabel, logoAppearance);
    const auto updateLogoControls = [logoSizeLabel, logoSize, logoShadow](const QString &path) {
        const bool hasLogo = !path.isEmpty();
        logoSizeLabel->setEnabled(hasLogo);
        logoSize->setEnabled(hasLogo);
        logoShadow->setEnabled(hasLogo);
    };
    updateLogoControls(idleImagePath->text());
    connect(idleImagePath, &QLineEdit::textChanged, this, updateLogoControls);
    connect(logoSize, &QSpinBox::valueChanged, this, [this](int percent) {
        m_settings.setRotationDisplayIdleLogoSize(percent);
        emit rotationDisplaySettingsChanged();
    });
    connect(logoShadow, &QCheckBox::toggled, this, [this](bool enabled) {
        m_settings.setRotationDisplayIdleLogoShadow(enabled);
        emit rotationDisplaySettingsChanged();
    });
    layout->addWidget(appearance);
    layout->addStretch();
    auto *tab = new QWidget(ui->displayTabs);
    auto *tabLayout = new QVBoxLayout(tab);
    tabLayout->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea(tab);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(page);
    // Let the tab pane paint the background behind the scrollable controls.
    scroll->viewport()->setAutoFillBackground(false);
    page->setAutoFillBackground(false);
    tabLayout->addWidget(scroll);
    ui->displayTabs->addTab(tab, tr("Rotation Display"));
}

DlgSettings::~DlgSettings() {
    auto *network = m_requestTest;
    m_requestTest = nullptr;
    delete network;
    delete ui;
}

QStringList DlgSettings::getMonitors() {
    QStringList screenStrings;
    for (int i = 0; i < QGuiApplication::screens().size(); i++) {
        auto sWidth = QGuiApplication::screens().at(i)->size().width();
        auto sHeight = QGuiApplication::screens().at(i)->size().height();
        screenStrings
                << "Monitor " + QString::number(i) + " - " + QString::number(sWidth) + "x" + QString::number(sHeight);
    }
    return screenStrings;
}

void DlgSettings::setupHotkeysForm()
{
    // Let the tab pane paint the background behind the scrollable controls.
    ui->hotkeysScrollArea->viewport()->setAutoFillBackground(false);
    ui->hotkeysScrollContents->setAutoFillBackground(false);

    QPalette shortcutPalette;
    QColor placeholder = palette().color(QPalette::Text);
    placeholder.setAlpha(180);
    shortcutPalette.setColor(QPalette::PlaceholderText, placeholder);
    ui->hotkeysScrollContents->setPalette(shortcutPalette);

    const bool darkButtons = palette().color(QPalette::ButtonText).lightness()
                             > palette().color(QPalette::Button).lightness();
    const QIcon clearIcon(darkButtons
        ? QStringLiteral(":/theme/Icons/okjbreeze-dark/actions/22/edit-clear.svg")
        : QStringLiteral(":/theme/Icons/okjbreeze/actions/22/edit-clear.svg"));

    const auto addGroup = [this, clearIcon](const QString &title, std::initializer_list<KeyboardShortcut> shortcuts) {
        auto *group = new QGroupBox(title, ui->hotkeysScrollContents);
        auto *grid = new QGridLayout(group);
        grid->setColumnStretch(0, 1);
        grid->setColumnStretch(1, 1);

        int row = 0;
        for (const auto &shortcut : shortcuts) {
            auto *sequenceEdit = new QKeySequenceEdit(group);
            sequenceEdit->setObjectName(shortcut.sequenceName);
            sequenceEdit->setKeySequence(m_settings.loadShortcutKeySequence(shortcut.sequenceName));
            auto *label = new QLabel(shortcut.description, group);
            label->setWordWrap(true);
            label->setBuddy(sequenceEdit);
            sequenceEdit->setAccessibleName(shortcut.description);

            auto *clearButton = new QPushButton(clearIcon, QString(), group);
            clearButton->setAutoDefault(false);
            const auto clearLabel = tr("Clear shortcut for %1").arg(shortcut.description);
            clearButton->setAccessibleName(clearLabel);
            clearButton->setToolTip(clearLabel);
            connect(sequenceEdit, &QKeySequenceEdit::keySequenceChanged, this, &DlgSettings::keySequenceEditChanged);
            connect(clearButton, &QPushButton::pressed, sequenceEdit, &QKeySequenceEdit::clear);

            grid->addWidget(label, row, 0);
            grid->addWidget(sequenceEdit, row, 1);
            grid->addWidget(clearButton, row, 2);
            ++row;
        }

        ui->hotkeysGroupsLayout->addWidget(group);
    };

    addGroup(tr("Karaoke playback"), {
        {tr("Volume up"), "kVolUp"},
        {tr("Volume down"), "kVolDn"},
        {tr("Mute or unmute"), "kVolMute"},
        {tr("Pause or resume"), "kPause"},
        {tr("Stop"), "kStop"},
        {tr("Jump back 5 seconds"), "kRwnd"},
        {tr("Jump forward 5 seconds"), "kFfwd"},
        {tr("Restart track"), "kRestartSong"},
    });
    addGroup(tr("Break Music"), {
        {tr("Volume up"), "bVolUp"},
        {tr("Volume down"), "bVolDn"},
        {tr("Mute or unmute"), "bVolMute"},
        {tr("Pause or resume"), "bPause"},
        {tr("Stop"), "bStop"},
        {tr("Jump back 5 seconds"), "bRwnd"},
        {tr("Jump forward 5 seconds"), "bFfwd"},
        {tr("Restart track"), "bRestartSong"},
        {tr("Next track"), "bNextTrack"},
        {tr("Crossfade"), "bCrossfade"},
    });
    addGroup(tr("Singers and rotation"), {
        {tr("Play next unsung queued song"), "kPlayNextUnsung"},
        {tr("Select next singer with unsung queued songs"), "kSelectNextSinger"},
        {tr("Add singer"), "addSinger"},
        {tr("Show regular singers"), "loadRegularSinger"},
        {tr("Show paused singers"), "showPausedSingers"},
    });
    addGroup(tr("Display windows"), {
        {tr("Toggle Singer Display"), "toggleSingerWindow"},
        {tr("Toggle Rotation Display"), "toggleRotationDisplay"},
    });
    addGroup(tr("Search and requests"), {
        {tr("Jump to search (press again to clear)"), "jumpToSearch"},
        {tr("Show incoming requests (if enabled)"), "showIncomingRequests"},
    });
    ui->hotkeysGroupsLayout->addStretch();
}

void DlgSettings::keySequenceEditChanged(QKeySequence sequence) {
    m_settings.saveShortcutKeySequence(sender()->objectName(), sequence);
    emit shortcutsChanged();
}


void DlgSettings::onNetworkReply(QNetworkReply *reply) {
    Q_UNUSED(reply);
}

void DlgSettings::onSslErrors(QNetworkReply *reply) {
    if (m_settings.requestServerIgnoreCertErrors())
        reply->ignoreSslErrors();
    else {
        QMessageBox::warning(this, "SSL Error", "Unable to establish secure conneciton with server.");
    }
}


void DlgSettings::on_btnClose_clicked() {
    close();
}

void DlgSettings::on_pushButtonFont_clicked() {
    bool ok;
    QFont font = QFontDialog::getFont(&ok, m_settings.tickerFont(), this, "Select ticker font");
    if (ok) {
        m_settings.setTickerFont(font);
        emit tickerFontChanged();
    }
}

void DlgSettings::on_horizontalSliderTickerSpeed_valueChanged(int value) {
    if (!m_pageSetupDone)
        return;
    m_settings.setTickerSpeed(value);
    emit tickerSpeedChanged();
}

void DlgSettings::on_pushButtonTextColor_clicked() {
    QColor clr = QColorDialog::getColor(m_settings.tickerTextColor(), this, "Select ticker text color");
    if (clr.isValid()) {
        QString ss = ui->pushButtonTextColor->styleSheet();
        QColor oclr = m_settings.tickerTextColor();
        ss.replace(QString(QString::number(oclr.red()) + "," + QString::number(oclr.green()) + "," +
                           QString::number(oclr.blue())),
                   QString(QString::number(clr.red()) + "," + QString::number(clr.green()) + "," +
                           QString::number(clr.blue())));
        ui->pushButtonTextColor->setStyleSheet(ss);
        m_settings.setTickerTextColor(clr);
        emit tickerTextColorChanged();
    }
}

void DlgSettings::on_pushButtonBgColor_clicked() {
    QColor clr = QColorDialog::getColor(m_settings.tickerBgColor(), this, "Select ticker background color");
    if (clr.isValid()) {
        QString ss = ui->pushButtonBgColor->styleSheet();
        QColor oclr = m_settings.tickerBgColor();
        ss.replace(QString(QString::number(oclr.red()) + "," + QString::number(oclr.green()) + "," +
                           QString::number(oclr.blue())),
                   QString(QString::number(clr.red()) + "," + QString::number(clr.green()) + "," +
                           QString::number(clr.blue())));
        ui->pushButtonBgColor->setStyleSheet(ss);
        m_settings.setTickerBgColor(clr);
        emit tickerBgColorChanged();
    }
}

void DlgSettings::on_radioButtonFullRotation_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    m_settings.setTickerFullRotation(checked);
    emit tickerOutputModeChanged();
}


void DlgSettings::on_spinBoxTickerSingers_valueChanged(int arg1) {
    if (!m_pageSetupDone)
        return;
    m_settings.setTickerShowNumSingers(arg1);
    emit tickerOutputModeChanged();
}

void DlgSettings::on_groupBoxTicker_toggled(bool arg1) {
    if (!m_pageSetupDone)
        return;
    m_settings.setTickerEnabled(arg1);
    emit tickerEnableChanged();
}

void DlgSettings::on_lineEditUrl_editingFinished() {
    m_settings.setRequestServerUrl(ui->lineEditUrl->text());
    songbookApi.configurationChanged();
}

void DlgSettings::on_checkBoxIgnoreCertErrors_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    cancelRequestServerTest();
    m_settings.setRequestServerIgnoreCertErrors(checked);
    songbookApi.configurationChanged();
}

void DlgSettings::on_groupBoxRequestServer_toggled(bool arg1) {
    if (!m_pageSetupDone)
        return;
    cancelRequestServerTest();
    m_settings.setRequestServerEnabled(arg1);
    songbookApi.configurationChanged();
    emit requestServerEnableChanged(arg1);
}

void DlgSettings::on_pushButtonBrowse_clicked() {
#ifdef Q_OS_LINUX
    QString imageFile = QFileDialog::getOpenFileName(this, tr("Select background image or video"),
                                                     QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
                                                     tr("Images and videos (*.png *.jpg *.jpeg *.gif *.mp4 *.mov *.m4v)"), nullptr,
                                                     QFileDialog::DontUseNativeDialog);
#else
    QString imageFile = QFileDialog::getOpenFileName(this, tr("Select background image or video"),
                                                     QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
                                                     tr("Images and videos (*.png *.jpg *.jpeg *.gif *.mp4 *.mov *.m4v)"), nullptr);
#endif
    if (imageFile != "") {
        if (VideoDisplay::isBackgroundVideo(imageFile) || !QImage(imageFile).isNull()) {
            m_settings.setCdgDisplayBackgroundImage(imageFile);
            emit cdgBgImageChanged();
            ui->lineEditCdgBackground->setText(imageFile);
        } else {
            QMessageBox::warning(this, tr("Image load error"), QString("Unsupported or corrupt image file."));
        }
    }
}

void DlgSettings::on_checkBoxFader_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    m_settings.setAudioUseFader(checked);
    emit audioUseFaderChanged(checked);
}

void DlgSettings::on_checkBoxFaderBm_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    m_settings.setAudioUseFaderBm(checked);
    emit audioUseFaderChangedBm(checked);
}

void DlgSettings::on_checkBoxSilenceDetection_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    m_settings.setAudioDetectSilence(checked);
    emit audioSilenceDetectChanged(checked);
}

void DlgSettings::on_doubleSpinBoxBreakMusicCrossfade_valueChanged(double seconds) {
    if (!m_pageSetupDone)
        return;
    m_settings.setBreakMusicCrossfadeSeconds(seconds);
    emit breakMusicCrossfadeChanged(seconds);
}

void DlgSettings::on_checkBoxDownmix_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    m_settings.setAudioDownmix(checked);
}

void DlgSettings::on_checkBoxDownmixBm_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    m_settings.setAudioDownmixBm(checked);
}

void DlgSettings::on_comboBoxDevice_currentIndexChanged(int index) {
    if (!m_pageSetupDone || index < 0)
        return;
    QString val = ui->comboBoxDevice->itemText(index);
    m_settings.setRecordingInput(val);
}

void DlgSettings::on_comboBoxCodec_currentIndexChanged(int index) {
    if (!m_pageSetupDone || index < 0)
        return;
    QString val = ui->comboBoxCodec->itemText(index);
    m_settings.setRecordingCodec(val);
    if (val == "audio/mpeg")
        m_settings.setRecordingRawExtension("mp3");
}

void DlgSettings::on_groupBoxRecording_toggled(bool arg1) {
    if (!m_pageSetupDone)
        return;
    m_settings.setRecordingEnabled(arg1);
}

void DlgSettings::on_buttonBrowse_clicked() {
#ifdef Q_OS_LINUX
    QString dirName = QFileDialog::getExistingDirectory(
            this,
            "Select output directory",
            QStandardPaths::standardLocations(QStandardPaths::MusicLocation).at(0),
            QFileDialog::ShowDirsOnly | QFileDialog::DontUseNativeDialog
    );
#else
    QString dirName = QFileDialog::getExistingDirectory(
            this,
            "Select output directory",
            QStandardPaths::standardLocations(QStandardPaths::MusicLocation).at(0),
            QFileDialog::ShowDirsOnly
    );
#endif
    if (dirName != "") {
        m_settings.setRecordingOutputDir(dirName);
        ui->lineEditOutputDir->setText(dirName);
    }
}

void DlgSettings::on_pushButtonClearBgImg_clicked() {
    m_settings.setCdgDisplayBackgroundImage(QString());
    ui->lineEditCdgBackground->setText(QString());
    emit cdgBgImageChanged();
}

void DlgSettings::on_pushButtonSlideshowBrowse_clicked() {
    QString initialPath = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (m_settings.bgSlideShowDir() != "")
        initialPath = m_settings.bgSlideShowDir();
#ifdef Q_OS_LINUX
    QString dirName = QFileDialog::getExistingDirectory(
            this,
            "Select the slideshow directory",
            initialPath,
            QFileDialog::DontUseNativeDialog | QFileDialog::ShowDirsOnly
    );
#else
    QString dirName = QFileDialog::getExistingDirectory(
            this,
            "Select the slideshow directory",
            initialPath,
            QFileDialog::ShowDirsOnly
    );
#endif
    if (dirName != "") {
        m_settings.setBgSlideShowDir(dirName);
        emit bgSlideShowDirChanged(dirName);
        ui->lineEditSlideshowDir->setText(dirName);
    }
}

void DlgSettings::on_lineEditApiKey_editingFinished() {
    m_settings.setRequestServerApiKey(ui->lineEditApiKey->text());
    songbookApi.configurationChanged();
}

void DlgSettings::on_checkBoxShowKAAAlert_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    m_settings.setKaraokeAAAlertEnabled(checked);
}

void DlgSettings::on_checkBoxKAA_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    m_settings.setKaraokeAutoAdvance(checked);
}

void DlgSettings::on_spinBoxAADelay_valueChanged(int arg1) {
    if (!m_pageSetupDone)
        return;
    m_settings.setKaraokeAATimeout(arg1);
}

void DlgSettings::on_btnAlertFont_clicked() {
    bool ok;
    QFont font = QFontDialog::getFont(&ok, m_settings.karaokeAAAlertFont(), this, "Select alert font");
    if (ok) {
        m_settings.setKaraokeAAAlertFont(font);
        emit karaokeAAAlertFontChanged(font);
    }
}

void DlgSettings::on_btnAlertTxtColor_clicked() {
    QColor clr = QColorDialog::getColor(m_settings.alertTxtColor(), this, "Select alert text color");
    if (clr.isValid()) {
        QString ss = ui->btnAlertTxtColor->styleSheet();
        QColor oclr = m_settings.alertTxtColor();
        ss.replace(QString(QString::number(oclr.red()) + "," + QString::number(oclr.green()) + "," +
                           QString::number(oclr.blue())),
                   QString(QString::number(clr.red()) + "," + QString::number(clr.green()) + "," +
                           QString::number(clr.blue())));
        ui->btnAlertTxtColor->setStyleSheet(ss);
        m_settings.setAlertTxtColor(clr);
        emit alertTxtColorChanged(clr);
    }
}

void DlgSettings::on_btnAlertBgColor_clicked() {
    QColor clr = QColorDialog::getColor(m_settings.alertBgColor(), this, "Select alert background color");
    if (clr.isValid()) {
        QString ss = ui->btnAlertBgColor->styleSheet();
        QColor oclr = m_settings.alertBgColor();
        ss.replace(QString(QString::number(oclr.red()) + "," + QString::number(oclr.green()) + "," +
                           QString::number(oclr.blue())),
                   QString(QString::number(clr.red()) + "," + QString::number(clr.green()) + "," +
                           QString::number(clr.blue())));
        ui->btnAlertBgColor->setStyleSheet(ss);
        m_settings.setAlertBgColor(clr);
        emit alertBgColorChanged(clr);
    }
}

void DlgSettings::on_cbxBmAutostart_clicked(bool checked) {
    m_settings.setBmAutoStart(checked);
}

void DlgSettings::on_spinBoxInterval_valueChanged(int arg1) {
    if (!m_pageSetupDone)
        return;
    m_settings.setRequestServerInterval(arg1);
    emit requestServerIntervalChanged(arg1);
}

void DlgSettings::on_cbxTheme_currentIndexChanged(int index) {
    if (!m_pageSetupDone)
        return;
    m_settings.setTheme(index);
}

void DlgSettings::on_btnBrowse_clicked() {
#ifdef Q_OS_LINUX
    QString fileName = QFileDialog::getExistingDirectory(
            this,
            "Select directory to put store downloads in",
            m_settings.storeDownloadDir(),
            QFileDialog::ShowDirsOnly | QFileDialog::DontUseNativeDialog
    );
#else
    QString fileName = QFileDialog::getExistingDirectory(
            this,
            "Select directory to put store downloads in",
            m_settings.storeDownloadDir(),
            QFileDialog::ShowDirsOnly
    );
#endif
    if (fileName != "") {
        QFileInfo fi(fileName);
        if (!fi.isWritable() || !fi.isReadable()) {
            QMessageBox msgBox;
            msgBox.setWindowTitle("Directory not writable!");
            msgBox.setText("You do not have permission to write to the selected directory, aborting.");
            msgBox.exec();
        }
        m_settings.setStoreDownloadDir(fileName + QDir::separator());
        ui->lineEditDownloadsDir->setText(fileName + QDir::separator());
    }
}

void DlgSettings::on_fontComboBox_currentFontChanged(const QFont &f) {
    if (!m_pageSetupDone)
        return;
    QFont font = f;
    font.setPointSize(ui->spinBoxAppFontSize->value());
    m_settings.setApplicationFont(font);
    emit applicationFontChanged(font);
    setFont(font);
}

void DlgSettings::on_spinBoxAppFontSize_valueChanged(int arg1) {
    if (!m_pageSetupDone)
        return;
    QFont font = m_settings.applicationFont();
    font.setPointSize(arg1);
    m_settings.setApplicationFont(font);
    emit applicationFontChanged(font);
    setFont(font);
}

void DlgSettings::on_btnTestReqServer_clicked() {
    if (m_requestTest)
        return;
    m_requestTest = new QNetworkAccessManager(this);
    ui->btnTestReqServer->setEnabled(false);
    OKJSongbookAPI::testConnection(*m_requestTest, QUrl(ui->lineEditUrl->text()),
        ui->lineEditApiKey->text(), ui->checkBoxIgnoreCertErrors->isChecked(),
        [this, network = m_requestTest](const QString &error) {
            if (m_requestTest != network)
                return;
            cancelRequestServerTest();
            auto *message = new QMessageBox(error.isEmpty() ? QMessageBox::Information : QMessageBox::Warning,
                tr("Songbook connection test"),
                error.isEmpty() ? tr("The server accepted the connection and API key.") : error,
                QMessageBox::Ok, this);
            message->setAttribute(Qt::WA_DeleteOnClose);
            message->open();
        });
}

void DlgSettings::cancelRequestServerTest()
{
    if (!m_requestTest)
        return;
    // Destroy after the current network callback returns, if one is active.
    m_requestTest->deleteLater();
    m_requestTest = nullptr;
    ui->btnTestReqServer->setEnabled(true);
}

void DlgSettings::on_checkBoxIncludeEmptySingers_clicked(bool checked) {
    m_settings.setEstimationSkipEmptySingers(!checked);
    emit rotationDurationSettingsModified();
}

void DlgSettings::on_spinBoxDefaultPadTime_valueChanged(int arg1) {
    if (!m_pageSetupDone)
        return;
    m_settings.setEstimationSingerPad(arg1);
    emit rotationDurationSettingsModified();
}

void DlgSettings::on_spinBoxDefaultSongDuration_valueChanged(int arg1) {
    if (!m_pageSetupDone)
        return;
    m_settings.setEstimationEmptySongLength(arg1);
    emit rotationDurationSettingsModified();
}

void DlgSettings::on_checkBoxDisplayCurrentRotationPosition_clicked(bool checked) {
    m_settings.setRotationDisplayPosition(checked);
}

void DlgSettings::entitledSystemCountChanged(int count) {
    ui->spinBoxSystemId->setMaximum(count);
    if (m_settings.systemId() <= count) {
        ui->spinBoxSystemId->setValue(m_settings.systemId());
    }
}

void DlgSettings::on_groupBoxShowDuration_clicked(bool checked) {
    m_settings.setCdgRemainEnabled(checked);
    emit cdgRemainEnabledChanged(checked);
}

void DlgSettings::on_btnDurationFont_clicked() {
    bool ok;
    QFont font = QFontDialog::getFont(&ok, m_settings.cdgRemainFont(), this, "Select CDG duration display font");
    if (ok) {
        m_settings.setCdgRemainFont(font);
        emit cdgRemainFontChanged(font);
    }
}

void DlgSettings::on_btnDurationFontColor_clicked() {
    QColor clr = QColorDialog::getColor(m_settings.cdgRemainTextColor(), this,
                                        "Select CDG duration display text color");
    if (clr.isValid()) {
        QString ss = ui->btnDurationFontColor->styleSheet();
        QColor oclr = m_settings.cdgRemainTextColor();
        ss.replace(QString(QString::number(oclr.red()) + "," + QString::number(oclr.green()) + "," +
                           QString::number(oclr.blue())),
                   QString(QString::number(clr.red()) + "," + QString::number(clr.green()) + "," +
                           QString::number(clr.blue())));
        ui->btnDurationFontColor->setStyleSheet(ss);
        m_settings.setCdgRemainTextColor(clr);
        emit cdgRemainTextColorChanged(clr);
    }
}

void DlgSettings::on_btnDurationBgColor_clicked() {
    QColor clr = QColorDialog::getColor(m_settings.cdgRemainBgColor(), this,
                                        "Select CDG duration display background color");
    if (clr.isValid()) {
        QString ss = ui->btnDurationBgColor->styleSheet();
        QColor oclr = m_settings.cdgRemainBgColor();
        ss.replace(QString(QString::number(oclr.red()) + "," + QString::number(oclr.green()) + "," +
                           QString::number(oclr.blue())),
                   QString(QString::number(clr.red()) + "," + QString::number(clr.green()) + "," +
                           QString::number(clr.blue())));
        ui->btnDurationBgColor->setStyleSheet(ss);
        m_settings.setCdgRemainBgColor(clr);
        emit cdgRemainBgColorChanged(clr);
    }
}

void DlgSettings::on_btnLogDirBrowse_clicked() {
#ifdef Q_OS_LINUX
    QString fileName = QFileDialog::getExistingDirectory(
            this,
            "Select directory to put logs in",
            m_settings.logDir(),
            QFileDialog::ShowDirsOnly | QFileDialog::DontUseNativeDialog
    );
#else
    QString fileName = QFileDialog::getExistingDirectory(
            this,
            "Select directory to put logs in",
            m_settings.logDir(),
            QFileDialog::ShowDirsOnly
    );
#endif
    if (fileName != "") {
        QFileInfo fi(fileName);
        if (!fi.isWritable() || !fi.isReadable()) {
            QMessageBox msgBox;
            msgBox.setWindowTitle("Directory not writable!");
            msgBox.setText("You do not have permission to write to the selected directory, aborting.");
            msgBox.exec();
        }
        m_settings.setLogDir(fileName + QDir::separator());
        ui->lineEditLogDir->setText(fileName + QDir::separator());
    }
}

void DlgSettings::on_checkBoxProgressiveSearch_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    m_settings.setProgressiveSearchEnabled(checked);
}

void DlgSettings::focusAudioOutput(bool breakMusic)
{
    ui->tabWidgetMain->setCurrentWidget(ui->tabWidgetPage1);
    ui->tabWidget->setCurrentWidget(breakMusic ? ui->tabBreakMusic : ui->tabKaraoke);
    if (breakMusic && ui->checkBoxBreakOutputFollowsKaraoke->isChecked())
        ui->checkBoxBreakOutputFollowsKaraoke->setFocus();
    else
        (breakMusic ? ui->comboBoxBAudioDevices : ui->comboBoxKAudioDevices)->setFocus();
}

bool DlgSettings::populateAudioOutputs(QComboBox *combo, const QList<MediaBackend::AudioOutputDevice> &devices,
                                       const MediaBackend::AudioOutputDevice &saved, bool preview)
{
    const QSignalBlocker blocker(combo);
    combo->clear();
    combo->setPlaceholderText(tr("Choose an audio output…"));
    if (preview)
        combo->addItem(tr("None"), QString{});
    else
        combo->addItem(tr("Default"), QStringLiteral("Default"));
    int selected = saved.name == combo->itemData(0).toString() ? 0 : -1;

    QHash<QString, int> counts;
    for (const auto &device : devices)
        ++counts[device.name];
    auto *model = static_cast<QStandardItemModel *>(combo->model());
    QHash<QString, int> numbers;
    for (const auto &device : devices) {
        const bool duplicate = counts.value(device.name) > 1;
        QString label = device.name;
        if (duplicate) {
            label = tr("%1 (%2)").arg(device.name).arg(++numbers[device.name]);
            if (!device.id.isEmpty())
                label += " · " + device.id.right(8);
        }
        const int index = combo->count();
        combo->addItem(label, device.name);
        combo->setItemData(index, device.id, Qt::UserRole + 1);
        if (duplicate && device.id.isEmpty()) {
            model->item(index)->setEnabled(false);
            model->item(index)->setToolTip(tr("This device has no unique ID. Give it a unique name to select it."));
            continue;
        }
        if (!device.id.isEmpty())
            model->item(index)->setToolTip(device.id);
        if (saved.id.isEmpty() ? (!duplicate && saved.name == device.name) : saved.id == device.id)
            selected = index;
    }
    const bool available = selected > 0;
    if (selected < 0 && !saved.name.isEmpty()) {
        selected = combo->count();
        const auto label = saved.id.isEmpty() && counts.value(saved.name) > 1
            ? tr("%1 (Choose a device)").arg(saved.name) : tr("%1 (Unavailable)").arg(saved.name);
        combo->addItem(label, saved.name);
        combo->setItemData(selected, saved.id, Qt::UserRole + 1);
        model->item(selected)->setEnabled(false);
        model->item(selected)->setToolTip(tr("Reconnect this device or choose another output."));
    }
    combo->setCurrentIndex(selected);
    return available;
}

MediaBackend::AudioOutputDevice DlgSettings::audioOutputAt(const QComboBox *combo, int index)
{
    return {combo->itemData(index, Qt::UserRole + 1).toString(), combo->itemData(index).toString()};
}

void DlgSettings::refreshAudioOutputs()
{
    audioOutputDevices = MediaBackend::outputDevices();
    populateAudioOutputs(ui->comboBoxKAudioDevices, audioOutputDevices,
                         {m_settings.audioOutputDeviceId(), m_settings.audioOutputDevice()});
    updateBreakMusicOutput(false);
    updatePreviewAudioOutput();
}

void DlgSettings::on_comboBoxKAudioDevices_currentIndexChanged(int index) {
    if (!m_pageSetupDone || index < 0)
        return;
    const auto device = audioOutputAt(ui->comboBoxKAudioDevices, index);
    qInfo() << "Changing karaoke audio output device to" << device.name;
    m_settings.setAudioOutputDevice(device.name, device.id);
    emit audioOutputRoutingChanged();
    kAudioBackend.setAudioOutputDevice(device);
    if (m_settings.audioOutputBmFollowsKaraoke())
        updateBreakMusicOutput(true);
    updatePreviewAudioOutput();
}

void DlgSettings::on_comboBoxBAudioDevices_currentIndexChanged(int index) {
    if (!m_pageSetupDone || index < 0 || m_settings.audioOutputBmFollowsKaraoke())
        return;
    const auto device = audioOutputAt(ui->comboBoxBAudioDevices, index);
    qInfo() << "Changing break music audio output device to" << device.name;
    m_settings.setAudioOutputDeviceBm(device.name, device.id);
    emit audioOutputRoutingChanged();
    bmAudioBackend.setAudioOutputDevice(device);
    updatePreviewAudioOutput();
}

void DlgSettings::updateBreakMusicOutput(bool apply) {
    const MediaBackend::AudioOutputDevice device{m_settings.effectiveAudioOutputDeviceBmId(),
                                                 m_settings.effectiveAudioOutputDeviceBm()};
    populateAudioOutputs(ui->comboBoxBAudioDevices, audioOutputDevices, device);
    ui->comboBoxBAudioDevices->setEnabled(!m_settings.audioOutputBmFollowsKaraoke());
    if (apply)
        bmAudioBackend.setAudioOutputDevice(device);
}

void DlgSettings::on_checkBoxBreakOutputFollowsKaraoke_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    m_settings.setAudioOutputBmFollowsKaraoke(checked);
    emit audioOutputRoutingChanged();
    updateBreakMusicOutput(true);
    updatePreviewAudioOutput();
}

void DlgSettings::updatePreviewAudioOutput() {
    const auto outputs = MediaBackend::previewOutputDevices(
        {kAudioBackend.activeAudioOutputDevice(), bmAudioBackend.activeAudioOutputDevice()});
    const bool available = populateAudioOutputs(ui->comboBoxPreviewAudioDevices, outputs,
        {m_settings.previewAudioOutputDeviceId(), m_settings.previewAudioOutputDevice()}, true);
    ui->checkBoxPreviewStartsMuted->setEnabled(available);
}

void DlgSettings::on_comboBoxPreviewAudioDevices_currentIndexChanged(int index) {
    if (!m_pageSetupDone || index < 0)
        return;
    const auto device = audioOutputAt(ui->comboBoxPreviewAudioDevices, index);
    m_settings.setPreviewAudioOutputDevice(device.name, device.id);
    emit audioOutputRoutingChanged();
    ui->checkBoxPreviewStartsMuted->setEnabled(index > 0);
}

void DlgSettings::on_checkBoxPreviewStartsMuted_toggled(bool checked) {
    if (m_pageSetupDone)
        m_settings.setPreviewStartsMuted(checked);
}

void DlgSettings::on_pushButtonApplyTickerMsg_clicked() {
    m_settings.setTickerCustomString(ui->lineEditTickerMessage->text());
    emit tickerCustomStringChanged();
}

void DlgSettings::on_pushButtonResetDurationPos_clicked() {
    m_settings.resetDurationPosition();
    emit durationPositionReset();
}

void DlgSettings::on_lineEditTickerMessage_returnPressed() {
    m_settings.setTickerCustomString(ui->lineEditTickerMessage->text());
    emit tickerCustomStringChanged();
}

void DlgSettings::on_checkBoxHardwareAccel_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    m_settings.setHardwareAccelEnabled(checked);
}

void DlgSettings::on_checkBoxCurrentSingerTop_toggled(bool checked) {
    if (!m_pageSetupDone)
        return;
    m_settings.setRotationAltSortOrder(checked);
}


void DlgSettings::closeEvent([[maybe_unused]]QCloseEvent *event) {
    cancelRequestServerTest();
    m_settings.saveWindowState(this);
    deleteLater();
}

void DlgSettings::done(int) {
    close();
}

void DlgSettings::comboBoxConsoleLogLevelChanged(int index) {
    m_settings.setConsoleLogLevel(index);
    if (!m_logger || m_logger->sinks().empty())
        return;
    auto sink = m_logger->sinks().at(0);
    switch (index) {
        case Settings::LOG_LEVEL_CRITICAL:
            sink->set_level(spdlog::level::critical);
            break;
        case Settings::LOG_LEVEL_ERROR:
            sink->set_level(spdlog::level::err);
            break;
        case Settings::LOG_LEVEL_WARNING:
            sink->set_level(spdlog::level::warn);
            break;
        case Settings::LOG_LEVEL_INFO:
            sink->set_level(spdlog::level::info);
            break;
        case Settings::LOG_LEVEL_DEBUG:
            sink->set_level(spdlog::level::debug);
            break;
        case Settings::LOG_LEVEL_TRACE:
            sink->set_level(spdlog::level::trace);
            break;
        default:
            sink->set_level(spdlog::level::off);
    }
}

void DlgSettings::comboBoxFileLogLevelChanged(int index) {
    m_settings.setFileLogLevel(index);
    // Startup only creates a file sink when logging is enabled and the file opens.
    if (!m_logger || m_logger->sinks().size() < 2)
        return;
    auto sink = m_logger->sinks().at(1);
    switch (index) {
        case Settings::LOG_LEVEL_CRITICAL:
            sink->set_level(spdlog::level::critical);
            break;
        case Settings::LOG_LEVEL_ERROR:
            sink->set_level(spdlog::level::err);
            break;
        case Settings::LOG_LEVEL_WARNING:
            sink->set_level(spdlog::level::warn);
            break;
        case Settings::LOG_LEVEL_INFO:
            sink->set_level(spdlog::level::info);
            break;
        case Settings::LOG_LEVEL_DEBUG:
            sink->set_level(spdlog::level::debug);
            break;
        case Settings::LOG_LEVEL_TRACE:
            sink->set_level(spdlog::level::trace);
            break;
        default:
            sink->set_level(spdlog::level::off);
    }
}


