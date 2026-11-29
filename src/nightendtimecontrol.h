#ifndef OPENKJ_NIGHTENDTIMECONTROL_H
#define OPENKJ_NIGHTENDTIMECONTROL_H

#include <QDateTime>
#include <QWidget>

class QCheckBox;
class QDateTimeEdit;

// A session-only control: constructing a fresh control leaves the cutoff unset.
class NightEndTimeControl : public QWidget
{
    Q_OBJECT
public:
    explicit NightEndTimeControl(const QDateTime &endTime = {}, QWidget *parent = nullptr);
    [[nodiscard]] QDateTime endTime() const;

signals:
    void endTimeChanged(const QDateTime &endTime);

private:
    QCheckBox *m_enabled;
    QDateTimeEdit *m_endTime;
};

#endif
