#ifndef OPENKJ_DLGTRACKKEY_H
#define OPENKJ_DLGTRACKKEY_H

#include "trackkeyestimator.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QThreadPool>
#include <atomic>
#include <memory>
#include <optional>

class QDialogButtonBox;
class QLabel;
class QProgressBar;

class DlgTrackKey : public QDialog
{
    Q_OBJECT

public:
    explicit DlgTrackKey(QString libraryPath, QWidget *parent = nullptr);
    ~DlgTrackKey() override;

    void estimate(const QString &path, const QString &artist, const QString &title);

protected:
    void done(int result) override;

private:
    void startPendingEstimate();
    void finishEstimate();
    void cancelEstimate();
    void showResult(const okj::TrackKeyResult &result);

    const QString m_libraryPath;
    QThreadPool m_pool;
    QFutureWatcher<okj::TrackKeyResult> m_watcher;
    QString m_runningPath;
    std::optional<QString> m_pendingPath;
    std::shared_ptr<std::atomic_bool> m_cancelled;
    QLabel *m_title;
    QLabel *m_artist;
    QLabel *m_status;
    QLabel *m_key;
    QProgressBar *m_progress;
    QDialogButtonBox *m_buttons;
};

#endif
