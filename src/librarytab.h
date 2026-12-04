#ifndef OPENKJ_LIBRARYTAB_H
#define OPENKJ_LIBRARYTAB_H

#include "librarycatalog.h"
#include "librarycompanypriority.h"
#include "librarytabdata.h"
#include <QFutureWatcher>
#include <QHash>
#include <QThreadPool>
#include <QWidget>
#include <functional>
#include <memory>
#include <optional>

class QCheckBox;
class QIcon;
class QLabel;
class QPoint;
class QPushButton;
class QShowEvent;
class QSortFilterProxyModel;
class QSqlDatabase;
class QTableView;
class QTreeWidget;
class Settings;

template<typename Row> class LibraryListModel;

class LibraryTab : public QWidget
{
    Q_OBJECT
public:
    LibraryTab(const QSqlDatabase &database, Settings &settings, QWidget *parent = nullptr);
    ~LibraryTab() override;

    [[nodiscard]] okj::CompanyPriority companyPriority() const;
    [[nodiscard]] bool companySortEnabled() const;
    void setCompanyPriorityIcons(const QIcon &top, const QIcon &up, const QIcon &down, const QIcon &reset);
    void invalidate();
    void recordPlaybackFailure(int id, const QString &path);

signals:
    void manageSourcesRequested();
    void companyPriorityChanged();
    void trackChanged(int id);
    void trashRequested(int id, const QString &path);

protected:
    void showEvent(QShowEvent *event) override;

private:
    struct JobResult {
        std::optional<okj::LibraryCatalogResult> catalog;
        std::optional<okj::LibraryProblems> problems;
        std::optional<okj::LibraryCopyResult> copies;
        bool healthCheck{};
    };
    using Work = std::function<JobResult(const std::atomic_bool &)>;

    QWidget *makeDuplicatesPage();
    QWidget *makeCompaniesPanel();
    QWidget *makeProblemsPage();
    void startJob(const QString &message, Work work);
    void finishJob();
    void refresh();
    void showCatalog(okj::LibraryCatalogResult catalog);
    void showProblems(okj::LibraryProblems problems);
    void showCopies(const okj::LibraryCopyResult &copies);
    void updateVersions();
    void updateActions();
    void verifySelectedGroup();
    void recheckSelectedProblem();
    void checkTracks(int id = 0, const QString &path = {});
    void updateHealth(int id, QString path, bool exclude);
    void clearProblemFlag();
    void openProblemFolder();
    void newCompanyFolder();
    void companyContextMenu(const QPoint &position);
    void editCompany();
    enum class CompanyMove { Top, Up, Down };
    void moveCompanies(CompanyMove move);
    void resetCompanyPriority();
    void updateCompanyActions();
    void populateDiscoveredCompanies();
    void updateCompanyLabels();
    void saveCompanyPriority();

    [[nodiscard]] const okj::LibraryVersionGroup *selectedGroup() const;
    [[nodiscard]] const okj::LibraryVersion *selectedVersion() const;
    [[nodiscard]] const okj::LibraryProblemTrack *selectedProblem() const;

    QString m_connectionName;
    QString m_databasePath;
    Settings &m_settings;
    QThreadPool m_pool;
    QFutureWatcher<JobResult> m_watcher;
    std::shared_ptr<std::atomic_bool> m_cancel;
    bool m_refreshPending{true};
    bool m_companyScanReady{false};
    qsizetype m_totalTracks{};
    QHash<QString, qsizetype> m_companyCounts;
    qsizetype m_unknownCompanies{};
    QHash<int, QString> m_copyStatus;
    QList<int> m_verifiedVersions;
    QString m_verifiedTitle;

    QLabel *m_summary{};
    QLabel *m_status{};
    QLabel *m_problemCounts{};
    QLabel *m_companySummary{};
    QLabel *m_duplicateCounts{};
    QPushButton *m_refreshButton{};
    QPushButton *m_cancelButton{};
    QPushButton *m_verifyButton{};
    QPushButton *m_excludeVersion{};
    QPushButton *m_trashVersion{};
    QPushButton *m_checkLibrary{};
    QPushButton *m_recheck{};
    QPushButton *m_clearFlag{};
    QPushButton *m_excludeProblem{};
    QPushButton *m_trashProblem{};
    QPushButton *m_openFolder{};
    QPushButton *m_companyEdit{};
    QPushButton *m_companyTop{};
    QPushButton *m_companyUp{};
    QPushButton *m_companyDown{};
    QPushButton *m_companyReset{};
    QCheckBox *m_companySort{};
    QTreeWidget *m_companies{};
    QTableView *m_groups{};
    QTableView *m_versions{};
    QTableView *m_problems{};
    LibraryListModel<okj::LibraryVersionGroup> *m_groupModel{};
    LibraryListModel<okj::LibraryVersion> *m_versionModel{};
    LibraryListModel<okj::LibraryProblemTrack> *m_problemModel{};
    QSortFilterProxyModel *m_groupFilter{};
};

#endif
