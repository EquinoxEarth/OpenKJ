#ifndef HISTORYSINGERSTABLEMODEL_H
#define HISTORYSINGERSTABLEMODEL_H

#include <QAbstractTableModel>
#include <QHash>
#include <QIcon>
#include <QItemDelegate>
#include <functional>
#include "settings.h"
#include "okjtypes.h"
#include <spdlog/spdlog.h>
#include <spdlog/async_logger.h>
#include "logging.h"

class QSqlQuery;

std::ostream& operator<<(std::ostream& os, const QString& s);

class ItemDelegateHistorySingers : public QItemDelegate
{
    Q_OBJECT
private:
    QImage m_iconDelete;
    QImage m_iconLoadReg;
    int m_curFontHeight{0};
    Settings m_settings;

public:
    explicit ItemDelegateHistorySingers(QObject *parent = nullptr);
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;

public slots:
    void resizeIconsForFont(const QFont& font);

};

class TableModelHistorySingers : public QAbstractTableModel
{
    Q_OBJECT
private:
    std::string m_loggingPrefix{"[HistorySingersModel]"};
    std::shared_ptr<spdlog::logger> m_logger;
    std::vector<okj::HistorySinger> m_singers;
    QHash<int, QString> m_venueTags;
    QString m_filterString;
    int m_venueFilter = 0;
    Settings m_settings;
    void reloadVenueTags();
    QString writeRegularData(const std::function<QString(QSqlQuery &)> &write);
    QString editHistory(const okj::HistorySinger &singer, const std::function<QString(QSqlQuery &)> &edit,
                        bool historyChanged = true);

public:
    enum { VenueTagSuffixRole = Qt::UserRole + 1 };

    struct Venue {
        int id;
        QString name;
        QString tag;
    };

    explicit TableModelHistorySingers(QObject *parent = nullptr);
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    [[nodiscard]] int rowCount(const QModelIndex &parent) const override;
    [[nodiscard]] int columnCount(const QModelIndex &parent) const override;
    [[nodiscard]] QVariant data(const QModelIndex &index, int role) const override;
    void loadSingers();
    [[nodiscard]] QString deleteHistory(const okj::HistorySinger &singer);
    [[nodiscard]] QString rename(const okj::HistorySinger &singer, const QString &newName, int rotationSingerId = -1);
    [[nodiscard]] QList<Venue> venues(QString *error = nullptr) const;
    [[nodiscard]] QList<int> singerVenueIds(int singerId, QString *error = nullptr) const;
    [[nodiscard]] QString saveVenue(const QString &name, int venueId = 0, const QString &tag = {});
    [[nodiscard]] QString deleteVenue(int venueId);
    [[nodiscard]] QString setSingerVenues(const okj::HistorySinger &singer, const QList<int> &venueIds);
    // 0 shows all singers, -1 shows unassigned singers, positive IDs select a venue.
    void setVenueFilter(int venueId);
    void filter(const QString &filterString);
    std::vector<okj::HistorySinger> &singers();
    [[nodiscard]] okj::HistorySinger getSinger(int historySingerId) const;

signals:
    void historySingersModified();
    void venuesChanged();
    void venueTagsChanged();

};

#endif // HISTORYSINGERSTABLEMODEL_H
