#include "nightendtimecontrol.h"

#include <QCheckBox>
#include <QTimeEdit>
#include <QHBoxLayout>

NightEndTimeControl::NightEndTimeControl(const QDateTime &endTime, QWidget *parent)
    : QWidget(parent),
      m_enabled(new QCheckBox(tr("Night ends at"), this)),
      m_endTime(new QTimeEdit(this)),
      m_resolvedEndTime(endTime)
{
    setObjectName("nightEndTimeControl");
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(3);
    layout->addStretch();
    layout->addWidget(m_enabled);
    layout->addWidget(m_endTime);

    m_enabled->setObjectName("checkBoxNightEndTime");
    m_endTime->setObjectName("timeEditNightEndTime");
    m_endTime->setDisplayFormat("h:mm AP");
    m_endTime->setKeyboardTracking(false);
    m_endTime->setAccessibleName(tr("Night end time"));
    auto initial = endTime.isValid() ? endTime : QDateTime::currentDateTime().addSecs(4 * 60 * 60);
    if (!endTime.isValid())
        initial.setTime(QTime(initial.time().hour(), initial.time().minute()));
    m_endTime->setTime(initial.time());
    m_enabled->setChecked(endTime.isValid());
    m_endTime->setEnabled(endTime.isValid());

    const auto help = tr("Dim singers whose next turn is estimated to start at or after this time. "
                         "Estimates use song lengths and the padding in Settings > Rotation. "
                         "Uses the next occurrence of the selected time, including after midnight. "
                         "This end time clears when OpenKJ closes.");
    m_enabled->setToolTip(help);
    m_endTime->setToolTip(help);
    connect(m_enabled, &QCheckBox::toggled, this, [this](bool enabled) {
        m_endTime->setEnabled(enabled);
        updateEndTime();
    });
    connect(m_endTime, &QTimeEdit::timeChanged, this, [this] {
        if (m_enabled->isChecked())
            updateEndTime();
    });
}

QDateTime NightEndTimeControl::endTime() const
{
    return m_resolvedEndTime;
}

QDateTime NightEndTimeControl::nextOccurrence(const QTime &time, const QDateTime &now)
{
    if (!time.isValid() || !now.isValid())
        return {};
    auto result = now;
    result.setTime(time);
    if (result <= now)
        result = result.addDays(1);
    return result;
}

void NightEndTimeControl::updateEndTime()
{
    // Resolve once when the host changes the setting. Passing the cutoff must
    // keep singers dimmed rather than silently moving the end to tomorrow.
    m_resolvedEndTime = m_enabled->isChecked()
        ? nextOccurrence(m_endTime->time(), QDateTime::currentDateTime()) : QDateTime{};
    emit endTimeChanged(m_resolvedEndTime);
}
