#include "dlgregularhistory.h"
#include "customlineedit.h"
#include "historyview.h"

#include <QHBoxLayout>
#include <QIcon>
#include <QPushButton>
#include <QVBoxLayout>

DlgRegularHistory::DlgRegularHistory(int singerId, const QString &singerName,
                                     TableModelKaraokeSongs &library, QWidget *parent)
    : QDialog(parent),
      m_singerId(singerId),
      m_history(library),
      m_table(new QTableView(this)),
      m_columnLayout(this, [this] {
          if (!isVisible())
              return;
          okj::sizeHistoryColumns(m_table);
          m_settings.restoreColumnWidths(m_table);
          m_columnsInitialized = true;
      })
{
    setObjectName("DlgRegularHistory");
    setAttribute(Qt::WA_DeleteOnClose);
    resize(1000, 500);
    m_settings.restoreWindowState(this);

    m_table->setObjectName("tableViewRegularHistory");
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    okj::configureHistoryTable(m_table, &m_history);

    auto *search = new CustomLineEdit(this);
    search->setObjectName("lineEditRegularHistorySearch");
    search->setAccessibleName(tr("Search singer history"));
    search->setPlaceholderText(tr("Search history"));

    const QString clearIcon = m_settings.theme() == 1
        ? ":/theme/Icons/okjbreeze-dark/actions/22/edit-clear.svg"
        : ":/theme/Icons/okjbreeze/actions/22/edit-clear.svg";
    auto *clear = new QPushButton(QIcon(clearIcon), QString(), this);
    clear->setObjectName("buttonClearRegularHistorySearch");
    clear->setAccessibleName(tr("Clear history search"));
    clear->setToolTip(tr("Clear history search"));
    clear->setFocusPolicy(Qt::NoFocus);
    clear->setIconSize(QSize(32, 32));
    clear->setAutoDefault(false);
    okj::connectHistorySearch(search, clear, m_table, &m_history, &m_settings);

    auto *closeButton = new QPushButton(tr("Close"), this);
    closeButton->setAutoDefault(false);
    connect(closeButton, &QPushButton::clicked, this, &QDialog::close);

    auto *controls = new QHBoxLayout;
    controls->addWidget(search, 1);
    controls->addWidget(clear);
    controls->addWidget(closeButton);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_table, 1);
    layout->addLayout(controls);

    connect(this, &QDialog::finished, this, [this] {
        m_settings.saveWindowState(this);
        if (m_columnsInitialized)
            m_settings.saveColumnWidths(m_table);
    });

    reloadHistory(singerName);
    search->setFocus();
}

void DlgRegularHistory::reloadHistory(const QString &singerName)
{
    setWindowTitle(tr("History for %1").arg(singerName));
    m_history.loadSinger(m_singerId);
}

void DlgRegularHistory::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (!m_columnsInitialized)
        m_columnLayout.schedule();
}
