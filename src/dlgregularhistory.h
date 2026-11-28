#ifndef DLGREGULARHISTORY_H
#define DLGREGULARHISTORY_H

#include <QDialog>
#include "models/tablemodelhistorysongs.h"
#include "settings.h"
#include "tablelayout.h"

class QShowEvent;

class DlgRegularHistory : public QDialog
{
    Q_OBJECT

public:
    DlgRegularHistory(int singerId, const QString &singerName, TableModelKaraokeSongs &library,
                      QWidget *parent = nullptr);

    [[nodiscard]] int singerId() const { return m_singerId; }
    void reloadHistory(const QString &singerName);

protected:
    void showEvent(QShowEvent *event) override;

private:
    const int m_singerId;
    Settings m_settings;
    TableModelHistorySongs m_history;
    QTableView *m_table;
    okj::DeferredLayout m_columnLayout;
    bool m_columnsInitialized{false};
};

#endif // DLGREGULARHISTORY_H
