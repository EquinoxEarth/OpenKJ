#pragma once

#include "analytics.h"

#include <QSqlDatabase>
#include <QWidget>

class AnalyticsSongModel;
class QCheckBox;
class QComboBox;
class QHideEvent;
class QLabel;
class QPushButton;
class QShowEvent;
class QSortFilterProxyModel;
class QTabBar;
class QTabWidget;
class QTableWidget;
class QTimer;

class AnalyticsTab : public QWidget
{
    Q_OBJECT

public:
    explicit AnalyticsTab(const QSqlDatabase &database, QWidget *parent = nullptr);
    void refresh();
    void refreshRotationReadiness();
    void setPlayingQueueId(qint64 id);
    bool trackingActive() const;

signals:
    void activityCleared();
    void trackingActiveChanged(bool active);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    struct Metric {
        QWidget *widget = nullptr;
        QLabel *value = nullptr;
        QLabel *detail = nullptr;
        void set(const QString &number, const QString &description = {});
    };

    QWidget *buildActivity();
    QWidget *buildActivityOverview(QWidget *parent);
    QWidget *buildLifetime();
    Metric makeMetric(const QString &title, const QString &tooltip);
    void reloadPeriods();
    void updatePeriodPicker();
    void updateDaySessions(const QList<okj::analytics::Session> &sessions);
    void updateActivity();
    void updateSingerSongs();
    void updateLiveActivity();
    void updateTypicalTurnout();
    void updateRotationReadiness();
    void reloadLifetime();
    void updateLifetimeStatus();
    void loadTrackingState();
    void updateTrackingControl(const QString &error = {});
    void toggleTracking();
    void clearActivity();

    QSqlDatabase m_database;
    QList<QDate> m_days;
    QList<okj::analytics::Session> m_sessions;
    QList<okj::analytics::Singer> m_singers;
    QDate m_day;
    QDate m_turnoutDate;
    qint64 m_sessionId = 0;
    qint64 m_playingQueueId = 0;
    bool m_activityIsLive = false;
    bool m_trackingActive = false;
    QString m_periodError;
    QTimer *m_refreshTimer = nullptr;
    QTimer *m_liveTimer = nullptr;
    QTimer *m_readinessTimer = nullptr;
    QTabWidget *m_views = nullptr;
    QLabel *m_rotationReadiness = nullptr;
    QLabel *m_typicalTurnout = nullptr;
    QComboBox *m_turnoutRange = nullptr;
    QTabBar *m_scope = nullptr;
    QLabel *m_pickerLabel = nullptr;
    QComboBox *m_periodPicker = nullptr;
    QLabel *m_daySessionsLabel = nullptr;
    QComboBox *m_daySessions = nullptr;
    QLabel *m_periodStatus = nullptr;
    Metric m_attendance;
    Metric m_turns;
    Metric m_queuedAndPlayed;
    Metric m_turnover;
    QTableWidget *m_singerTable = nullptr;
    QLabel *m_singerSongsLabel = nullptr;
    QTableWidget *m_singerSongs = nullptr;
    QTableWidget *m_gapTable = nullptr;
    QCheckBox *m_trackActivity = nullptr;
    QLabel *m_trackingStatus = nullptr;
    QPushButton *m_clearButton = nullptr;
    AnalyticsSongModel *m_lifetimeModel = nullptr;
    QSortFilterProxyModel *m_lifetimeFilter = nullptr;
    QLabel *m_lifetimeStatus = nullptr;
    QString m_lifetimeError;
};
