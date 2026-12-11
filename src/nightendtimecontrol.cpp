#include "nightendtimecontrol.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QStyle>
#include <QToolButton>
#include <QToolTip>

namespace {
class TimeLineEdit final : public QLineEdit
{
public:
    using QLineEdit::QLineEdit;

protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        QLineEdit::mouseReleaseEvent(event);
        if (event->button() == Qt::LeftButton)
            selectAll();
    }
};
}

NightEndTimeControl::NightEndTimeControl(const QDateTime &endTime, QWidget *parent)
    : QWidget(parent),
      m_enabled(new QCheckBox(tr("Singing ends at"), this)),
      m_endTime(new TimeLineEdit(this)),
      m_setTime(new QToolButton(this)),
      m_resolvedEndTime(endTime)
{
    setObjectName("nightEndTimeControl");
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    layout->addStretch();
    layout->addWidget(m_enabled);
    layout->addWidget(m_endTime);
    layout->addWidget(m_setTime);

    m_enabled->setObjectName("checkBoxNightEndTime");
    m_endTime->setObjectName("lineEditNightEndTime");
    m_endTime->setAccessibleName(tr("Singing end time"));
    m_endTime->setPlaceholderText(tr("e.g. 1am"));
    m_endTime->setFixedWidth(m_endTime->fontMetrics().horizontalAdvance(QStringLiteral("11:59 PM")) + 36);
    m_endTime->setMinimumHeight(m_endTime->fontMetrics().height() + 8);
    m_setTime->setObjectName("buttonSetNightEndTime");
    m_setTime->setIcon(style()->standardIcon(QStyle::SP_DialogApplyButton));
    m_setTime->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_setTime->setAccessibleName(tr("Set singing end time"));
    // Applying the time must submit the draft before any focus-out processing.
    m_setTime->setFocusPolicy(Qt::NoFocus);
    m_setTime->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    if (endTime.isValid()) {
        m_acceptedTime = QTime(endTime.time().hour(), endTime.time().minute());
        m_endTime->setText(m_acceptedTime.toString(QStringLiteral("h:mm AP")));
    }
    m_enabled->setChecked(endTime.isValid());
    m_endTime->setEnabled(endTime.isValid());
    m_setTime->setEnabled(endTime.isValid());

    const auto help = tr("Dim singers in Rotation and hide them from Up Next on the Rotation Display "
                         "if their next turn is estimated to start at or after this time. "
                         "Estimates use song lengths and the padding in Settings > Rotation. "
                         "Uses the next occurrence of the selected time, including after midnight. "
                         "This end time clears when OpenKJ closes.");
    m_enabled->setToolTip(help);
    const auto inputHelp = tr("Type a time such as 1a, 1130p, 1:30 pm, or 23:30. "
                              "Press Enter, click the checkmark, or leave the field to apply it. "
                              "Without AM/PM, uses the next upcoming occurrence.");
    m_endTime->setToolTip(inputHelp);
    m_endTime->setAccessibleDescription(inputHelp);
    m_setTime->setToolTip(tr("Apply the singing end time"));
    connect(m_enabled, &QCheckBox::toggled, this, [this](bool enabled) {
        m_endTime->setEnabled(enabled);
        m_setTime->setEnabled(enabled);
        if (enabled) {
            if (!m_endTime->text().trimmed().isEmpty())
                commitTimeText(true);
        } else {
            m_resolvedEndTime = {};
            emit endTimeChanged(m_resolvedEndTime);
        }
    });
    connect(m_endTime, &QLineEdit::editingFinished, this, [this] { commitTimeText(); });
    const auto submitTime = [this] {
        if (commitTimeText())
            window()->setFocus(Qt::OtherFocusReason);
    };
    connect(m_endTime, &QLineEdit::returnPressed, this, submitTime);
    connect(m_setTime, &QToolButton::clicked, this, submitTime);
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

QDateTime NightEndTimeControl::parseTimeText(const QString &text, const QDateTime &now)
{
    if (!now.isValid())
        return {};

    const auto input = text.trimmed().toLower();
    if (input == QStringLiteral("noon"))
        return nextOccurrence(QTime(12, 0), now);
    if (input == QStringLiteral("midnight"))
        return nextOccurrence(QTime(0, 0), now);

    static const QRegularExpression pattern(
        QStringLiteral(R"(\A([0-9]{1,4})(?::([0-9]{2}))?\s*([ap](?:\.?m\.?)?)?\z)"));
    const auto match = pattern.match(input);
    if (!match.hasMatch())
        return {};

    const auto digits = match.captured(1);
    int hour;
    int minute = 0;
    if (!match.captured(2).isEmpty()) {
        if (digits.size() > 2)
            return {};
        hour = digits.toInt();
        minute = match.captured(2).toInt();
    } else if (digits.size() > 2) {
        hour = digits.left(digits.size() - 2).toInt();
        minute = digits.right(2).toInt();
    } else {
        hour = digits.toInt();
    }
    if (minute > 59 || hour > 23)
        return {};

    const auto period = match.captured(3);
    if (!period.isEmpty()) {
        if (hour < 1 || hour > 12)
            return {};
        hour = hour % 12 + (period.startsWith(QLatin1Char('p')) ? 12 : 0);
        return nextOccurrence(QTime(hour, minute), now);
    }
    if (hour == 0 || hour > 12)
        return nextOccurrence(QTime(hour, minute), now);

    const auto morning = nextOccurrence(QTime(hour % 12, minute), now);
    const auto evening = nextOccurrence(QTime(hour % 12 + 12, minute), now);
    return morning < evening ? morning : evening;
}

bool NightEndTimeControl::commitTimeText(bool force)
{
    if (!m_enabled->isChecked())
        return false;
    const auto acceptedText = m_acceptedTime.toString(QStringLiteral("h:mm AP"));
    if (!force && !m_endTime->isModified() && m_endTime->text() == acceptedText)
        return m_resolvedEndTime.isValid();

    const auto now = QDateTime::currentDateTime();
    auto resolved = parseTimeText(m_endTime->text(), now);
    if (!resolved.isValid()) {
        m_endTime->setText(acceptedText);
        QToolTip::showText(m_endTime->mapToGlobal(QPoint(0, m_endTime->height())),
                          tr("Enter a time such as 1a, 1130p, or 23:30."),
                          m_endTime);
        if (!force || !m_acceptedTime.isValid())
            return false;
        resolved = nextOccurrence(m_acceptedTime, now);
    } else {
        QToolTip::hideText();
    }

    // Resolve once when the host changes the setting. Passing the cutoff must
    // keep singers dimmed rather than silently moving the end to tomorrow.
    m_acceptedTime = resolved.time();
    m_endTime->setText(m_acceptedTime.toString(QStringLiteral("h:mm AP")));
    if (m_resolvedEndTime != resolved) {
        m_resolvedEndTime = resolved;
        emit endTimeChanged(m_resolvedEndTime);
    }
    return true;
}
