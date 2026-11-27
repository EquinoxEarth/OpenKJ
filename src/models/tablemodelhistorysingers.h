#ifndef HISTORYSINGERSTABLEMODEL_H
#define HISTORYSINGERSTABLEMODEL_H

#include <QAbstractTableModel>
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
    QString m_filterString;
    Settings m_settings;
    QString editHistory(const okj::HistorySinger &singer, const std::function<QString(QSqlQuery &)> &edit);

public:
    explicit TableModelHistorySingers(QObject *parent = nullptr);
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    [[nodiscard]] int rowCount(const QModelIndex &parent) const override;
    [[nodiscard]] int columnCount(const QModelIndex &parent) const override;
    [[nodiscard]] QVariant data(const QModelIndex &index, int role) const override;
    [[nodiscard]] static int getSongCount(int historySingerId) ;
    void loadSingers();
    [[nodiscard]] QString deleteHistory(const okj::HistorySinger &singer);
    [[nodiscard]] QString rename(const okj::HistorySinger &singer, const QString &newName, int rotationSingerId = -1);
    void filter(const QString &filterString);
    std::vector<okj::HistorySinger> &singers();
    okj::HistorySinger getSinger(int historySingerId);

signals:
    void historySingersModified();

};

#endif // HISTORYSINGERSTABLEMODEL_H
