#include "dlgtrackkey.h"

#include <QDialogButtonBox>
#include <QFileInfo>
#include <QLabel>
#include <QProgressBar>
#include <QThread>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <array>
#include <utility>

DlgTrackKey::DlgTrackKey(QString libraryPath, QWidget *parent)
    : QDialog(parent), m_libraryPath(std::move(libraryPath)), m_title(new QLabel(this)),
      m_artist(new QLabel(this)), m_status(new QLabel(this)), m_key(new QLabel(this)),
      m_progress(new QProgressBar(this)), m_buttons(new QDialogButtonBox(this))
{
    setWindowTitle(tr("Estimate Key"));
    setMinimumWidth(320);
    m_pool.setMaxThreadCount(1);
    m_pool.setThreadPriority(QThread::LowPriority);

    auto *layout = new QVBoxLayout(this);
    for (auto *label : {m_title, m_artist, m_status, m_key}) {
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
    }
    auto titleFont = m_title->font();
    titleFont.setBold(true);
    m_title->setFont(titleFont);
    m_key->setFont(titleFont);
    m_key->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_key->setToolTip(tr("Key of the backing track before any pitch shift."));
    m_progress->setRange(0, 0);
    m_progress->setTextVisible(false);
    layout->addWidget(m_title);
    layout->addWidget(m_artist);
    layout->addSpacing(8);
    layout->addWidget(m_status);
    layout->addWidget(m_key);
    layout->addWidget(m_progress);
    layout->addWidget(m_buttons);

    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(&m_watcher, &QFutureWatcher<okj::TrackKeyResult>::finished, this, &DlgTrackKey::finishEstimate);
}

DlgTrackKey::~DlgTrackKey()
{
    cancelEstimate();
    m_pool.waitForDone();
}

void DlgTrackKey::estimate(const QString &path, const QString &artist, const QString &title)
{
    const bool alreadyRunning = m_cancelled && !m_cancelled->load() && m_runningPath == path;
    if (!alreadyRunning && m_pendingPath != path) {
        cancelEstimate();
        m_pendingPath = path;
        m_title->setText(title.isEmpty() ? QFileInfo(path).fileName() : title);
        m_artist->setText(artist);
        m_artist->setVisible(!artist.isEmpty());
        m_status->setText(tr("Analyzing audio…"));
        m_key->hide();
        m_progress->show();
        m_buttons->setStandardButtons(QDialogButtonBox::Cancel);
        if (!m_cancelled)
            startPendingEstimate();
    }

    show();
    raise();
    activateWindow();
}

void DlgTrackKey::done(int result)
{
    cancelEstimate();
    QDialog::done(result);
}

void DlgTrackKey::cancelEstimate()
{
    m_pendingPath.reset();
    if (m_cancelled)
        m_cancelled->store(true);
}

void DlgTrackKey::startPendingEstimate()
{
    m_runningPath = std::move(*m_pendingPath);
    m_pendingPath.reset();
    m_cancelled = std::make_shared<std::atomic_bool>(false);
    m_watcher.setFuture(QtConcurrent::run(&m_pool, [libraryPath = m_libraryPath, path = m_runningPath,
                                                  cancelled = m_cancelled] {
        return okj::estimateTrackKey(libraryPath, path, *cancelled);
    }));
}

void DlgTrackKey::finishEstimate()
{
    const bool cancelled = m_cancelled->load();
    m_cancelled.reset();
    if (m_pendingPath)
        startPendingEstimate();
    else if (!cancelled)
        showResult(m_watcher.result());
}

void DlgTrackKey::showResult(const okj::TrackKeyResult &result)
{
    m_progress->hide();
    m_buttons->setStandardButtons(QDialogButtonBox::Close);

    using okj::TrackKeyStatus;
    switch (result.status) {
    case TrackKeyStatus::Estimated: {
        constexpr std::array majorNotes{"C", "D♭", "D", "E♭", "E", "F", "G♭", "G", "A♭", "A", "B♭", "B"};
        constexpr std::array minorNotes{"C", "C♯", "D", "E♭", "E", "F", "F♯", "G", "G♯", "A", "B♭", "B"};
        if (result.key && result.key->pitchClass >= 0 && result.key->pitchClass < static_cast<int>(majorNotes.size())) {
            const auto &notes = result.key->minor ? minorNotes : majorNotes;
            const auto note = QString::fromUtf8(notes[result.key->pitchClass]);
            m_status->setText(tr("Estimated key"));
            m_key->setText(result.key->minor ? tr("%1 minor").arg(note) : tr("%1 major").arg(note));
            m_key->show();
            break;
        }
        [[fallthrough]];
    }
    case TrackKeyStatus::NoKey:
        m_status->setText(tr("Could not estimate a musical key."));
        break;
    case TrackKeyStatus::Unavailable:
        m_status->setText(tr("The track’s audio file is unavailable."));
        break;
    case TrackKeyStatus::DecodeFailed:
        m_status->setText(tr("Could not read the track’s audio."));
        break;
    case TrackKeyStatus::TimedOut:
        m_status->setText(tr("Audio analysis timed out."));
        break;
    case TrackKeyStatus::Cancelled:
        m_status->setText(tr("Audio analysis canceled."));
        break;
    case TrackKeyStatus::SourceChanged:
        m_status->setText(tr("The file changed during analysis. Choose Estimate Key again to retry."));
        break;
    }
}
