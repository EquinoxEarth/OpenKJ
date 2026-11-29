#include "nightendtimecontrol.h"

#include <QCheckBox>
#include <QDateTimeEdit>
#include <QVBoxLayout>

NightEndTimeControl::NightEndTimeControl(const QDateTime &endTime, QWidget *parent)
    : QWidget(parent),
      m_enabled(new QCheckBox(tr("Night ends at"), this)),
      m_endTime(new QDateTimeEdit(this))
{
    setObjectName("nightEndTimeControl");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(3);
    layout->addWidget(m_enabled);
    layout->addWidget(m_endTime);

    m_enabled->setObjectName("checkBoxNightEndTime");
    m_endTime->setObjectName("dateTimeEditNightEndTime");
    m_endTime->setDisplayFormat("MMM d, yyyy  h:mm AP");
    m_endTime->setCalendarPopup(true);
    m_endTime->setKeyboardTracking(false);
    m_endTime->setAccessibleName(tr("Night end date and time"));
    auto initial = endTime.isValid() ? endTime : QDateTime::currentDateTime().addSecs(4 * 60 * 60);
    if (!endTime.isValid())
        initial.setTime(QTime(initial.time().hour(), initial.time().minute()));
    m_endTime->setDateTime(initial);
    m_enabled->setChecked(endTime.isValid());
    m_endTime->setVisible(endTime.isValid());

    const auto help = tr("Dim singers whose next turn is estimated to start at or after this time. "
                         "Estimates use song lengths and the padding in Settings > Rotation. "
                         "Choose the next day's date for a show ending after midnight. "
                         "This end time clears when OpenKJ closes.");
    m_enabled->setToolTip(help);
    m_endTime->setToolTip(help);
    connect(m_enabled, &QCheckBox::toggled, this, [this](bool enabled) {
        m_endTime->setVisible(enabled);
        emit endTimeChanged(this->endTime());
    });
    connect(m_endTime, &QDateTimeEdit::dateTimeChanged, this, [this] {
        if (m_enabled->isChecked())
            emit endTimeChanged(this->endTime());
    });
}

QDateTime NightEndTimeControl::endTime() const
{
    return m_enabled->isChecked() ? m_endTime->dateTime() : QDateTime{};
}
