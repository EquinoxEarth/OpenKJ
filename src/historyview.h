#ifndef OPENKJ_HISTORYVIEW_H
#define OPENKJ_HISTORYVIEW_H

#include "customlineedit.h"
#include "models/tablemodelhistorysongs.h"
#include "settings.h"
#include "tablelayout.h"

#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>

namespace okj {
inline void configureHistoryTable(QTableView *table, TableModelHistorySongs *model)
{
    table->setModel(model);
    table->hideColumn(TableModelHistorySongs::SONG_ID);
    table->hideColumn(TableModelHistorySongs::SINGER_ID);
    table->hideColumn(TableModelHistorySongs::PATH);
    table->setAlternatingRowColors(true);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setWordWrap(false);
    table->horizontalHeader()->setMinimumSectionSize(10);
    table->verticalHeader()->setHighlightSections(false);
    table->setSortingEnabled(true);
    table->sortByColumn(TableModelHistorySongs::TITLE, Qt::AscendingOrder);
}

inline void sizeHistoryColumns(QTableView *table)
{
    sizeTableColumns(table, {
        {TableModelHistorySongs::LAST_SUNG, 155},
        {TableModelHistorySongs::SUNG_COUNT, 95},
        {TableModelHistorySongs::KEY_CHANGE, 90},
        {TableModelHistorySongs::SONGID, 115}
    }, TableModelHistorySongs::ARTIST, TableModelHistorySongs::TITLE);
}

inline void connectHistorySearch(CustomLineEdit *search, QPushButton *clearButton, QTableView *table,
                                 TableModelHistorySongs *model, Settings *settings)
{
    const auto applySearch = [search, table = QPointer(table), model = QPointer(model)] {
        if (model)
            model->search(search->text());
        if (table)
            table->scrollToTop();
    };
    QObject::connect(search, &QLineEdit::textChanged, search, [settings = QPointer(settings), applySearch] {
        if (settings && settings->progressiveSearchEnabled())
            applySearch();
    });
    QObject::connect(search, &QLineEdit::returnPressed, search, applySearch);

    const auto clearSearch = [search, applySearch] {
        const QSignalBlocker blocker(search);
        search->clear();
        applySearch();
        search->setFocus();
    };
    QObject::connect(clearButton, &QPushButton::clicked, search, clearSearch);
    QObject::connect(search, &CustomLineEdit::escapePressed, search, clearSearch);
}
}

#endif
