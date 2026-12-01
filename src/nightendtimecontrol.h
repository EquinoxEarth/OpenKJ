#ifndef OPENKJ_NIGHTENDTIMECONTROL_H
#define OPENKJ_NIGHTENDTIMECONTROL_H

#include <QDateTime>
#include <QWidget>

class QCheckBox;
class QLineEdit;
class QToolButton;

// A session-only control: constructing a fresh control leaves the cutoff unset.
class NightEndTimeControl : public QWidget
{
    Q_OBJECT
public:
    explicit NightEndTimeControl(const QDateTime &endTime = {}, QWidget *parent = nullptr);
    [[nodiscard]] QDateTime endTime() const;
    [[nodiscard]] static QDateTime nextOccurrence(const QTime &time, const QDateTime &now);
    [[nodiscard]] static QDateTime parseTimeText(const QString &text, const QDateTime &now);

signals:
    void endTimeChanged(const QDateTime &endTime);

private:
    QCheckBox *m_enabled;
    QLineEdit *m_endTime;
    QToolButton *m_setTime;
    QTime m_acceptedTime;
    QDateTime m_resolvedEndTime;
    bool commitTimeText(bool force = false);
};

#endif
