#ifndef REGULARSINGERSDIALOG_H
#define REGULARSINGERSDIALOG_H

#include <QDialog>
#include "src/models/tablemodelrotation.h"
#include "src/models/tablemodelhistorysingers.h"
#include "settings.h"

namespace Ui {
class DlgRegularSingers;
}

class DlgRegularSingers : public QDialog
{
    Q_OBJECT

private:
    Ui::DlgRegularSingers *ui;
    TableModelHistorySingers m_historySingersModel{this};
    ItemDelegateHistorySingers m_historySingersDelegate{this};
    TableModelRotation *m_rotModel;
    Settings m_settings;
    bool m_venuesLoaded = false;
    int m_selectedSingerBeforeReload = -1;
    [[nodiscard]] okj::HistorySinger selectedSinger() const;
    void updateVenueAssignmentButton();
    void editSingerVenues(const okj::HistorySinger &singer);
    void restoreFocusAfterVenueDialog(QWidget *control);
    void renameHistorySinger(const okj::HistorySinger &singer);
    void showHistoryEditError(const QString &error, QWidget *parent = nullptr);

public:
    explicit DlgRegularSingers(TableModelRotation *rotationModel, QWidget *parent = 0);
    ~DlgRegularSingers();
    TableModelHistorySingers& historySingersModel() { return m_historySingersModel; }

signals:
    void viewHistoryRequested(int singerId, const QString &name);
    void rotationSingerRenamed(int singerId, const QString &name);

private slots:
    void on_btnClose_clicked();
    void on_btnManageVenues_clicked();
    void on_btnSingerVenues_clicked();
    void on_tableViewRegulars_clicked(const QModelIndex &index);
    void on_tableViewRegulars_customContextMenuRequested(const QPoint &pos);
    void on_lineEditSearch_textChanged(const QString &arg1);
    void on_tableViewRegulars_doubleClicked(const QModelIndex &index);

public slots:
    void refreshVenueFilter();
    void regularsChanged();
    void toggleVisibility();

    // QWidget interface
protected:
    void closeEvent(QCloseEvent *event) override;
};

#endif // REGULARSINGERSDIALOG_H
