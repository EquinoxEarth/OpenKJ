#include "databaseschema.h"
#include "dlgregularhistory.h"
#include "dlgregularsingers.h"
#include "historyview.h"
#include "regularvenuetags.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <spdlog/sinks/null_sink.h>
#include <stdexcept>

class RegularHistoryEditTest : public QObject
{
    Q_OBJECT
    QTemporaryDir temporary;
    QSqlDatabase database;

    static QVariant queryValue(const QString &statement)
    {
        QSqlQuery query;
        if (!query.exec(statement))
            throw std::runtime_error(query.lastError().text().toStdString());
        return query.next() ? query.value(0) : QVariant{};
    }

    static QList<int> visibleSingerIds(const TableModelHistorySingers &model)
    {
        QList<int> ids;
        for (int row = 0; row < model.rowCount({}); ++row)
            ids.append(model.index(row, 0).data().toInt());
        return ids;
    }

    static int venueId(const TableModelHistorySingers &model, const QString &name)
    {
        for (const auto &venue : model.venues()) {
            if (venue.name == name)
                return venue.id;
        }
        return 0;
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        spdlog::null_logger_mt("logger");
        QVERIFY(temporary.isValid());
        database = QSqlDatabase::addDatabase("QSQLITE");
        const auto error = okj::openAndMigrateDatabase(database, temporary.filePath("history.sqlite"));
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }

    void init()
    {
        queryValue("DELETE FROM regularVenueSingers");
        queryValue("DELETE FROM regularVenues");
        queryValue("DELETE FROM historySongs");
        queryValue("DELETE FROM historySingers");
        queryValue("DELETE FROM rotationSingers");
        queryValue("INSERT INTO historySingers (id, name) VALUES (11, 'Ada'), (12, 'Ríley')");
        queryValue("INSERT INTO historySongs (historySinger, filepath) VALUES (11, '/ada.zip'), (12, '/riley.zip')");
    }

    void confirmationKeepsTheOriginalSingerWhenRowsMove()
    {
        TableModelRotation rotation;
        DlgRegularSingers dialog(&rotation);
        auto &model = dialog.historySingersModel();
        dialog.regularsChanged();
        const auto clicked = model.index(0, 4);
        QCOMPARE(clicked.siblingAtColumn(0).data().toInt(), 11);
        bool shifted = false;
        QTimer::singleShot(0, &dialog, [&] {
            auto *confirm = dialog.findChild<QMessageBox *>();
            QVERIFY(confirm);
            queryValue("INSERT INTO historySingers (id, name) VALUES (13, 'Aaron')");
            dialog.regularsChanged();
            shifted = model.index(0, 0).data().toInt() == 13;
            confirm->button(QMessageBox::Yes)->click();
        });
        QVERIFY(QMetaObject::invokeMethod(&dialog, "on_tableViewRegulars_clicked", Qt::DirectConnection,
                                          Q_ARG(QModelIndex, clicked)));
        QVERIFY(shifted);
        QCOMPARE(queryValue("SELECT name FROM historySingers WHERE id=13").toString(), QString("Aaron"));
        QVERIFY(!queryValue("SELECT name FROM historySingers WHERE id=11").isValid());
        QCOMPARE(queryValue("SELECT count(*) FROM historySongs WHERE historySinger=11").toInt(), 0);
        QCOMPARE(queryValue("SELECT count(*) FROM historySongs WHERE historySinger=12").toInt(), 1);
    }

    void loadingRegularMatchesTheActiveSingerRegardlessOfCase()
    {
        TableModelRotation rotation;
        rotation.onRotationLoaded({okj::RotationSinger(42, "ADA", 0, false, QDateTime{})});
        DlgRegularSingers dialog(&rotation);
        dialog.regularsChanged();
        QSignalSpy flagChanged(&rotation, &TableModelRotation::requestSetSingerRegular);
        QSignalSpy singerAdded(&rotation, &TableModelRotation::requestAddSinger);
        const auto clicked = dialog.historySingersModel().index(0, 1);
        QCOMPARE(clicked.data().toString(), QString("Ada"));

        bool confirmed = false;
        QTimer::singleShot(0, &dialog, [&] {
            auto *confirm = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            auto *yes = confirm ? confirm->button(QMessageBox::Yes) : nullptr;
            if (!yes) {
                if (confirm)
                    confirm->reject();
                return;
            }
            confirmed = true;
            yes->click();
        });
        QVERIFY(QMetaObject::invokeMethod(&dialog, "on_tableViewRegulars_doubleClicked", Qt::DirectConnection,
                                          Q_ARG(QModelIndex, clicked)));
        QVERIFY(confirmed);
        QCOMPARE(flagChanged.size(), 1);
        QCOMPARE(flagChanged.first().at(0).toInt(), 42);
        QVERIFY(flagChanged.first().at(1).toBool());
        QCOMPARE(singerAdded.size(), 0);

        queryValue("INSERT INTO historySingers (id, name) VALUES (13, 'ADA')");
        QVERIFY(!rotation.regularHistoryMatches("Ada", "ADA"));
        QVERIFY(rotation.regularHistoryMatches("Ada", "Ada"));
    }

    void browsingRegularHistoryKeepsTheSingerOutOfRotation()
    {
        queryValue("UPDATE historySongs SET title='Thunder', songid='A-1' WHERE historySinger=11");
        queryValue("UPDATE historySongs SET title='Riley only' WHERE historySinger=12");
        queryValue("INSERT INTO historySongs (historySinger, filepath, title) VALUES (11, '/zebra.zip', 'Zebra')");

        TableModelRotation rotation;
        TableModelKaraokeSongs library;
        DlgRegularSingers regulars(&rotation);
        regulars.regularsChanged();
        regulars.show();
        QSignalSpy historyRequested(&regulars, &DlgRegularSingers::viewHistoryRequested);
        QSignalSpy singerAdded(&rotation, &TableModelRotation::requestAddSinger);
        auto *regularsTable = regulars.findChild<QTableView *>("tableViewRegulars");
        QVERIFY(regularsTable);
        const auto clicked = regularsTable->model()->index(0, 1);
        QCOMPARE(clicked.data().toString(), QString("Ada"));

        QTimer::singleShot(0, &regulars, [&] {
            if (auto *menu = regulars.findChild<QMenu *>()) {
                if (auto *action = menu->findChild<QAction *>("actionViewRegularHistory"))
                    action->trigger();
                menu->close();
            } else if (auto *popup = QApplication::activePopupWidget()) {
                popup->close();
            }
        });
        QVERIFY(QMetaObject::invokeMethod(&regulars, "on_tableViewRegulars_customContextMenuRequested",
                                          Qt::DirectConnection, Q_ARG(QPoint, regularsTable->visualRect(clicked).center())));
        QCOMPARE(historyRequested.size(), 1);
        const auto &request = historyRequested.first();
        QCOMPARE(request.at(0).toInt(), 11);
        QCOMPARE(request.at(1).toString(), QString("Ada"));

        Settings settings;
        const auto restoreSearch = qScopeGuard([&settings, previous = settings.progressiveSearchEnabled()] {
            settings.setProgressiveSearchEnabled(previous);
        });
        settings.setProgressiveSearchEnabled(true);

        QPointer history = new DlgRegularHistory(request.at(0).toInt(), request.at(1).toString(), library, &regulars);
        history->show();
        QVERIFY(!history->isModal());
        auto *table = history->findChild<QTableView *>("tableViewRegularHistory");
        auto *search = history->findChild<QLineEdit *>("lineEditRegularHistorySearch");
        auto *clear = history->findChild<QPushButton *>("buttonClearRegularHistorySearch");
        QVERIFY(table && search && clear);
        auto *model = table->model();
        QCOMPARE(model->rowCount(), 2);
        QVERIFY(table->isColumnHidden(TableModelHistorySongs::SINGER_ID));
        const auto firstTitle = [model] { return model->index(0, TableModelHistorySongs::TITLE).data().toString(); };
        QCOMPARE(firstTitle(), QString("Thunder"));
        table->sortByColumn(TableModelHistorySongs::TITLE, Qt::DescendingOrder);
        QCOMPARE(firstTitle(), QString("Zebra"));

        search->setText("thunder a-1");
        QCOMPARE(model->rowCount(), 1);
        QCOMPARE(firstTitle(), QString("Thunder"));
        clear->click();
        QVERIFY(search->text().isEmpty());
        QCOMPARE(model->rowCount(), 2);

        settings.setProgressiveSearchEnabled(false);
        search->setText("zebra");
        QCOMPARE(model->rowCount(), 2);
        QTest::keyClick(search, Qt::Key_Return);
        QCOMPARE(model->rowCount(), 1);
        QCOMPARE(firstTitle(), QString("Zebra"));
        QTest::keyClick(search, Qt::Key_Escape);
        QCOMPARE(model->rowCount(), 2);
        QVERIFY(history->isVisible());
        QCOMPARE(singerAdded.size(), 0);
        QCOMPARE(queryValue("SELECT count(*) FROM rotationSingers").toInt(), 0);

        history->close();
        QTRY_VERIFY(history.isNull());
    }

    void inlineHistoryClearRestoresResultsInBothSearchModes()
    {
        queryValue("UPDATE historySongs SET title='Thunder' WHERE historySinger=11");
        queryValue("INSERT INTO historySongs (historySinger, filepath, title) VALUES (11, '/zebra.zip', 'Zebra')");

        Settings settings;
        const auto restoreSearch = qScopeGuard([&settings, previous = settings.progressiveSearchEnabled()] {
            settings.setProgressiveSearchEnabled(previous);
        });
        TableModelKaraokeSongs library;
        TableModelHistorySongs model(library);
        model.loadSinger(QStringLiteral("Ada"));
        QWidget window;
        QVBoxLayout layout(&window);
        CustomLineEdit search;
        QTableView table;
        layout.addWidget(&search);
        layout.addWidget(&table);
        okj::configureHistoryTable(&table, &model);
        okj::connectHistorySearch(&search, nullptr, &table, &model, &settings);
        QVERIFY(search.isClearButtonEnabled());
        window.show();
        search.setFocus();

        auto *clear = search.findChild<QToolButton *>(QString(), Qt::FindDirectChildrenOnly);
        QVERIFY(clear);
        QVERIFY(!clear->isVisible());
        QCOMPARE(model.rowCount({}), 2);

        settings.setProgressiveSearchEnabled(true);
        QTest::keyClicks(&search, "thunder");
        QCOMPARE(model.rowCount({}), 1);
        QTRY_VERIFY(clear->isVisible());
        QTest::mouseClick(clear, Qt::LeftButton);
        QVERIFY(search.text().isEmpty());
        QCOMPARE(model.rowCount({}), 2);
        QTRY_VERIFY(!clear->isVisible());

        settings.setProgressiveSearchEnabled(false);
        QTest::keyClicks(&search, "zebra");
        QCOMPARE(model.rowCount({}), 2);
        QTest::keyClick(&search, Qt::Key_Return);
        QCOMPARE(model.rowCount({}), 1);
        QTRY_VERIFY(clear->isVisible());
        QTest::mouseClick(clear, Qt::LeftButton);
        QVERIFY(search.text().isEmpty());
        QCOMPARE(model.rowCount({}), 2);

        QTest::keyClicks(&search, "thunder");
        QTest::keyClick(&search, Qt::Key_Return);
        QCOMPARE(model.rowCount({}), 1);
        QTRY_VERIFY(clear->isVisible());
        QTest::keyClick(&search, Qt::Key_Escape);
        QVERIFY(search.text().isEmpty());
        QCOMPARE(model.rowCount({}), 2);
        QTRY_VERIFY(!clear->isVisible());
    }

    void changedRecordAndFailedDeleteKeepTheHistory()
    {
        TableModelHistorySingers model;
        model.loadSingers();
        QSignalSpy modified(&model, &TableModelHistorySingers::historySingersModified);
        const auto singer = model.getSinger(11);
        queryValue("UPDATE historySingers SET name='Adele' WHERE id=11");
        QVERIFY(model.deleteHistory(singer).contains("changed"));
        QVERIFY(model.rename(singer, "Alice").contains("changed"));
        QCOMPARE(queryValue("SELECT count(*) FROM historySongs WHERE historySinger=11").toInt(), 1);
        QCOMPARE(modified.size(), 0);

        model.loadSingers();
        queryValue("CREATE TEMP TRIGGER fail_history_delete BEFORE DELETE ON historySingers "
                   "BEGIN SELECT RAISE(ABORT, 'injected singer delete failure'); END");
        const auto error = model.deleteHistory(model.getSinger(11));
        queryValue("DROP TRIGGER fail_history_delete");
        QVERIFY(error.contains("injected singer delete failure"));
        QCOMPARE(queryValue("SELECT count(*) FROM historySongs WHERE historySinger=11").toInt(), 1);
        QCOMPARE(queryValue("SELECT name FROM historySingers WHERE id=11").toString(), QString("Adele"));
        QCOMPARE(model.getSinger(11).songCount, 1);
        QCOMPARE(modified.size(), 0);
        QVERIFY(model.deleteHistory(model.getSinger(11)).isEmpty());
        QCOMPARE(modified.size(), 1);
    }

    void renameChecksHiddenNamesAndAllowsCaseOnlyChanges()
    {
        TableModelHistorySingers model;
        model.filter("Ada");
        QCOMPARE(model.rowCount({}), 1);
        const auto singer = model.getSinger(11);
        QSignalSpy modified(&model, &TableModelHistorySingers::historySingersModified);
        QVERIFY(model.rename(singer, "RÍLEY").contains("already exists"));
        QCOMPARE(queryValue("SELECT name FROM historySingers WHERE id=11").toString(), QString("Ada"));
        QCOMPARE(modified.size(), 0);
        QVERIFY(model.rename(singer, "ADA").isEmpty());
        QCOMPARE(model.getSinger(11).name, QString("ADA"));
        QCOMPARE(model.getSinger(11).songCount, 1);
        QCOMPARE(modified.size(), 1);
    }

    void linkedRenameValidatesBothRecordsAndRollsBackTogether()
    {
        queryValue("INSERT INTO rotationSingers (singerid, name, position, paused) "
                   "VALUES (1, 'Ada', 0, 0), (2, 'Robin', -1, 1)");
        TableModelHistorySingers model;
        model.loadSingers();
        const auto singer = model.getSinger(11);
        QSignalSpy modified(&model, &TableModelHistorySingers::historySingersModified);
        QVERIFY(model.rename(singer, "ROBIN", 1).contains("rotation singer"));
        QVERIFY(model.rename(singer, "Alice", 2).contains("changed"));

        queryValue("CREATE TEMP TRIGGER fail_history_rename BEFORE UPDATE ON historySingers "
                   "BEGIN SELECT RAISE(ABORT, 'injected rename failure'); END");
        const auto error = model.rename(singer, "Alice", 1);
        queryValue("DROP TRIGGER fail_history_rename");
        QVERIFY(error.contains("injected rename failure"));
        QCOMPARE(queryValue("SELECT name FROM historySingers WHERE id=11").toString(), QString("Ada"));
        QCOMPARE(queryValue("SELECT name FROM rotationSingers WHERE singerid=1").toString(), QString("Ada"));
        QCOMPARE(modified.size(), 0);

        QVERIFY(model.rename(singer, "Alice", 1).isEmpty());
        QCOMPARE(queryValue("SELECT name FROM historySingers WHERE id=11").toString(), QString("Alice"));
        QCOMPARE(queryValue("SELECT name FROM rotationSingers WHERE singerid=1").toString(), QString("Alice"));
        QCOMPARE(queryValue("SELECT count(*) FROM historySongs WHERE historySinger=11").toInt(), 1);
        QCOMPARE(modified.size(), 1);
    }

    void multipleVenuesKeepOneHistoryAndCombineWithSearch()
    {
        TableModelHistorySingers model;
        model.setVenueFilter(-1);
        QCOMPARE(visibleSingerIds(model), (QList<int>{11, 12}));
        const auto ada = model.getSinger(11);
        const auto riley = model.getSinger(12);
        QCOMPARE(ada.songCount, 1);
        QCOMPARE(riley.songCount, 1);
        QVERIFY(model.singerVenueIds(11).isEmpty());
        QVERIFY(model.singerVenueIds(12).isEmpty());

        QVERIFY(model.saveVenue("North Room").isEmpty());
        QVERIFY(model.saveVenue("South Room").isEmpty());
        const int north = venueId(model, "North Room");
        const int south = venueId(model, "South Room");
        QVERIFY(north > 0 && south > 0 && north != south);
        QVERIFY(model.setSingerVenues(ada, {north, south}).isEmpty());
        QVERIFY(model.setSingerVenues(riley, {south}).isEmpty());
        QVERIFY(visibleSingerIds(model).isEmpty());

        model.setVenueFilter(north);
        QCOMPARE(visibleSingerIds(model), QList<int>{11});
        QCOMPARE(model.getSinger(11).songCount, 1);
        model.setVenueFilter(south);
        QCOMPARE(visibleSingerIds(model), (QList<int>{11, 12}));
        QCOMPARE(model.getSinger(11).songCount, 1);
        model.filter("Ada");
        QCOMPARE(visibleSingerIds(model), QList<int>{11});
        model.setVenueFilter(north);
        QCOMPARE(visibleSingerIds(model), QList<int>{11});

        // Keep the North filter active while removing that assignment.
        QVERIFY(model.setSingerVenues(ada, {south}).isEmpty());
        QVERIFY(visibleSingerIds(model).isEmpty());
        model.setVenueFilter(south);
        QCOMPARE(visibleSingerIds(model), QList<int>{11});
        model.filter("");
        QCOMPARE(visibleSingerIds(model), (QList<int>{11, 12}));
        model.setVenueFilter(0);
        QCOMPARE(visibleSingerIds(model), (QList<int>{11, 12}));

        database.close();
        QVERIFY2(database.open(), qPrintable(database.lastError().text()));
        TableModelHistorySingers reopened;
        QCOMPARE(reopened.singerVenueIds(11), QList<int>{south});
        QCOMPARE(reopened.singerVenueIds(12), QList<int>{south});
        QCOMPARE(queryValue("SELECT COUNT(*) FROM historySingers").toInt(), 2);
        QCOMPARE(queryValue("SELECT COUNT(*) FROM historySongs").toInt(), 2);
        QCOMPARE(queryValue("SELECT filepath FROM historySongs WHERE historySinger=11").toString(),
                 QString("/ada.zip"));
    }

    void venueTagsFollowAssignmentsWithoutChangingSingerNames()
    {
        TableModelHistorySingers model;
        model.loadSingers();
        QSignalSpy tagChanges(&model, &TableModelHistorySingers::venueTagsChanged);
        QVERIFY(model.saveVenue("Legion", 0, " LEG ").isEmpty());
        QVERIFY(model.saveVenue("Hotel", 0, "HTL").isEmpty());
        QVERIFY(model.saveVenue("Untagged").isEmpty());
        QVERIFY(!model.saveVenue("Duplicate", 0, "leg").isEmpty());
        QVERIFY(!model.saveVenue("Invalid", 0, "[B, C]").isEmpty());
        QCOMPARE(tagChanges.size(), 3);

        const int legion = venueId(model, "Legion");
        const int hotel = venueId(model, "Hotel");
        const int untagged = venueId(model, "Untagged");
        QVERIFY(legion > 0 && hotel > 0 && untagged > 0);
        QCOMPARE(model.venues().at(1).tag, QString("LEG"));
        QVERIFY(model.setSingerVenues(model.getSinger(11), {legion, hotel, untagged}).isEmpty());
        QCOMPARE(tagChanges.size(), 4);
        const auto name = model.index(0, 1);
        QCOMPARE(name.data(Qt::DisplayRole).toString(), QString("Ada"));
        QCOMPARE(name.data(TableModelHistorySingers::VenueTagSuffixRole).toString(), QString("[HTL, LEG]"));
        QCOMPARE(name.data(Qt::AccessibleTextRole).toString(), QString("Ada [HTL, LEG]"));

        QVERIFY(model.saveVenue("Hotel Lounge", hotel, "H").isEmpty());
        QCOMPARE(tagChanges.size(), 5);
        QCOMPARE(name.data(TableModelHistorySingers::VenueTagSuffixRole).toString(), QString("[H, LEG]"));
        QVERIFY(model.saveVenue("Hotel Lounge", hotel, QString()).isEmpty());
        QCOMPARE(name.data(TableModelHistorySingers::VenueTagSuffixRole).toString(), QString("[LEG]"));
        QCOMPARE(model.singerVenueIds(11), (QList<int>{legion, hotel, untagged}));

        QVERIFY(model.deleteVenue(legion).isEmpty());
        QCOMPARE(tagChanges.size(), 7);
        QVERIFY(model.index(0, 1).data(TableModelHistorySingers::VenueTagSuffixRole).toString().isEmpty());
        QCOMPARE(model.getSinger(11).name, QString("Ada"));
        QCOMPARE(queryValue("SELECT COUNT(*) FROM historySongs WHERE historySinger=11").toInt(), 1);
    }

    void renameAndDeleteVenuesPreserveSharedHistory()
    {
        TableModelHistorySingers model;
        model.loadSingers();
        QVERIFY(model.saveVenue("Café").isEmpty());
        QVERIFY(!model.saveVenue("CAFÉ").isEmpty());
        QVERIFY(!model.saveVenue("   ").isEmpty());
        QVERIFY(model.saveVenue("Hall").isEmpty());
        QCOMPARE(model.venues().size(), 2);
        const int cafe = venueId(model, "Café");
        const int hall = venueId(model, "Hall");
        QVERIFY(cafe > 0 && hall > 0);

        QVERIFY(model.setSingerVenues(model.getSinger(11), {cafe, hall}).isEmpty());
        QVERIFY(model.setSingerVenues(model.getSinger(12), {cafe}).isEmpty());
        QVERIFY(!model.saveVenue("hall", cafe).isEmpty());
        QVERIFY(model.saveVenue("Café Lounge", cafe).isEmpty());
        QCOMPARE(venueId(model, "Café Lounge"), cafe);
        const auto beforeDelete = model.singerVenueIds(11);
        QCOMPARE(QSet<int>(beforeDelete.begin(), beforeDelete.end()), (QSet<int>{cafe, hall}));

        QVERIFY(model.deleteVenue(cafe).isEmpty());
        QCOMPARE(model.singerVenueIds(11), QList<int>{hall});
        QVERIFY(model.singerVenueIds(12).isEmpty());
        model.setVenueFilter(-1);
        QCOMPARE(visibleSingerIds(model), QList<int>{12});
        QCOMPARE(model.getSinger(12).songCount, 1);
        QCOMPARE(queryValue("SELECT COUNT(*) FROM historySongs").toInt(), 2);

        model.setVenueFilter(hall);
        QVERIFY(model.deleteHistory(model.getSinger(11)).isEmpty());
        QCOMPARE(queryValue("SELECT COUNT(*) FROM regularVenueSingers WHERE singerId=11").toInt(), 0);
        QCOMPARE(queryValue("SELECT COUNT(*) FROM historySongs WHERE historySinger=12").toInt(), 1);
        QCOMPARE(venueId(model, "Hall"), hall);
        QVERIFY(visibleSingerIds(model).isEmpty());
    }

    void failedVenueAssignmentLeavesPreviousMembershipsIntact()
    {
        TableModelHistorySingers model;
        model.loadSingers();
        QVERIFY(model.saveVenue("North").isEmpty());
        QVERIFY(model.saveVenue("South").isEmpty());
        const int north = venueId(model, "North");
        const int south = venueId(model, "South");
        const auto singer = model.getSinger(11);
        QVERIFY(model.setSingerVenues(singer, {north}).isEmpty());

        model.setVenueFilter(north);
        queryValue("CREATE TEMP TRIGGER fail_venue_link BEFORE INSERT ON regularVenueSingers "
                   "WHEN NEW.singerId = 11 BEGIN SELECT RAISE(ABORT, 'injected venue assignment failure'); END");
        const auto error = model.setSingerVenues(singer, {south});
        queryValue("DROP TRIGGER fail_venue_link");
        QVERIFY(error.contains("injected venue assignment failure"));
        QCOMPARE(model.singerVenueIds(11), QList<int>{north});
        QCOMPARE(visibleSingerIds(model), QList<int>{11});
        QVERIFY(!model.setSingerVenues(singer, {south, 99999}).isEmpty());
        QCOMPARE(model.singerVenueIds(11), QList<int>{north});
        QVERIFY(model.setSingerVenues(singer, {}).isEmpty());
        QVERIFY(model.singerVenueIds(11).isEmpty());
        QVERIFY(visibleSingerIds(model).isEmpty());
        QCOMPARE(queryValue("SELECT COUNT(*) FROM historySongs WHERE historySinger=11").toInt(), 1);
    }

    void venueControlsApplyAssignmentsAndRefreshTheList()
    {
        TableModelRotation rotation;
        DlgRegularSingers dialog(&rotation);
        auto &model = dialog.historySingersModel();
        QVERIFY(model.saveVenue("North").isEmpty());
        QVERIFY(model.saveVenue("South").isEmpty());
        const int north = venueId(model, "North");
        const int south = venueId(model, "South");
        dialog.regularsChanged();
        dialog.show();
        auto *table = dialog.findChild<QTableView *>("tableViewRegulars");
        auto *filter = dialog.findChild<QComboBox *>("comboBoxVenueFilter");
        auto *edit = dialog.findChild<QPushButton *>("btnSingerVenues");
        QVERIFY(table && filter && edit);

        const auto assign = [&](const QSet<int> &selected, const QSet<int> &expectedBefore) {
            bool visited = false;
            QSet<int> checkedBefore;
            QTimer clickTimer;
            clickTimer.setSingleShot(true);
            connect(&clickTimer, &QTimer::timeout, &dialog, [&] {
                auto *assignment = dialog.findChild<QDialog *>("singerVenuesDialog");
                if (!assignment) {
                    if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                        modal->reject();
                    return;
                }
                auto *list = assignment->findChild<QListWidget *>("singerVenueList");
                auto *buttons = assignment->findChild<QDialogButtonBox *>();
                auto *save = buttons ? buttons->button(QDialogButtonBox::Save) : nullptr;
                if (!list || !save) {
                    assignment->reject();
                    return;
                }
                for (int row = 0; row < list->count(); ++row) {
                    auto *item = list->item(row);
                    const int id = item->data(Qt::UserRole).toInt();
                    if (item->checkState() == Qt::Checked)
                        checkedBefore.insert(id);
                    item->setCheckState(selected.contains(id) ? Qt::Checked : Qt::Unchecked);
                }
                visited = save->isEnabled();
                if (visited)
                    save->click();
                else
                    assignment->reject();
            });
            clickTimer.start(0);
            edit->click();
            QVERIFY(visited);
            QCOMPARE(checkedBefore, expectedBefore);
        };

        filter->setCurrentIndex(filter->findData(0));
        QCOMPARE(visibleSingerIds(model), (QList<int>{11, 12}));
        table->selectRow(0);
        QVERIFY(edit->isEnabled());
        assign({north, south}, {});
        filter->setCurrentIndex(filter->findData(north));
        QCOMPARE(visibleSingerIds(model), QList<int>{11});
        table->selectRow(0);
        QVERIFY(edit->isEnabled());
        assign({south}, {north, south});
        QVERIFY(visibleSingerIds(model).isEmpty());

        filter->setCurrentIndex(filter->findData(south));
        QCOMPARE(visibleSingerIds(model), QList<int>{11});
        QCOMPARE(model.singerVenueIds(11), QList<int>{south});
        filter->setCurrentIndex(filter->findData(-1));
        QCOMPARE(visibleSingerIds(model), QList<int>{12});
    }

    void venueTagTextIsGrayBesideTheNormalName()
    {
        for (const bool dark : {false, true}) {
            const QColor foreground = dark ? Qt::white : Qt::black;
            const QColor background = dark ? Qt::black : Qt::white;
            QImage image(400, 44, QImage::Format_RGB32);
            image.fill(background);
            QStyleOptionViewItem option;
            option.font = QApplication::font();
            option.font.setPixelSize(24);
            option.font.setBold(true);
            option.palette.setColor(QPalette::Text, foreground);
            option.palette.setColor(QPalette::Base, background);
            option.displayAlignment = Qt::AlignLeft;
            option.direction = Qt::LeftToRight;

            QPainter painter(&image);
            okj::drawVenueTaggedName(&painter, option, image.rect(), "Tony B", "[LEG]");
            painter.end();
            const int split = QApplication::style()->pixelMetric(QStyle::PM_FocusFrameHMargin, &option) + 1
                + QFontMetrics(option.font).horizontalAdvance(QStringLiteral("Tony B "));
            const auto strongestPixel = [&](int left, int right) {
                int contrast = 0;
                for (int y = 0; y < image.height(); ++y) {
                    for (int x = left; x < right; ++x)
                        contrast = std::max(contrast, std::abs(qGray(image.pixel(x, y)) - background.red()));
                }
                return contrast;
            };
            const auto nameContrast = strongestPixel(0, split);
            const auto tagContrast = strongestPixel(split, image.width());
            QVERIFY(nameContrast > 235);
            QVERIFY(tagContrast > 140 && tagContrast < nameContrast - 35);
        }
    }

    void manageVenuesCreatesAFilterOptionAndRestoresFocus()
    {
        TableModelRotation rotation;
        QWidget mainWindow;
        mainWindow.show();
        DlgRegularSingers dialog(&rotation, &mainWindow);
        dialog.regularsChanged();
        dialog.show();
        auto *manageButton = dialog.findChild<QPushButton *>("btnManageVenues");
        auto *filter = dialog.findChild<QComboBox *>("comboBoxVenueFilter");
        QVERIFY(manageButton && filter && manageButton->isEnabled());
        const QString newName = "Friday Hall";
        bool acceptedName = false;
        bool listed = false;

        QTimer manageTimer;
        manageTimer.setSingleShot(true);
        connect(&manageTimer, &QTimer::timeout, &dialog, [&] {
            auto *manager = dialog.findChild<QDialog *>("manageVenuesDialog");
            if (!manager) {
                if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                    modal->reject();
                return;
            }
            auto *add = manager->findChild<QPushButton *>("btnAddVenue");
            auto *list = manager->findChild<QListWidget *>("managedVenueList");
            if (!add || !list || !add->isEnabled()) {
                manager->reject();
                return;
            }

            QTimer nameTimer;
            nameTimer.setSingleShot(true);
            connect(&nameTimer, &QTimer::timeout, manager, [&] {
                auto *editor = manager->findChild<QDialog *>("venueEditor");
                auto *name = editor ? editor->findChild<QLineEdit *>("venueName") : nullptr;
                auto *tag = editor ? editor->findChild<QLineEdit *>("venueTag") : nullptr;
                auto *buttons = editor ? editor->findChild<QDialogButtonBox *>() : nullptr;
                auto *save = buttons ? buttons->button(QDialogButtonBox::Save) : nullptr;
                if (!name || !tag || !save) {
                    if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                        modal->reject();
                    return;
                }
                name->setText(newName);
                tag->setText("FRI");
                acceptedName = true;
                save->click();
            });
            nameTimer.start(0);
            add->click();
            listed = !list->findItems(newName + " [FRI]", Qt::MatchExactly).isEmpty();
            manager->reject();
            mainWindow.activateWindow();
        });
        manageTimer.start(0);
        manageButton->click();

        QVERIFY(acceptedName && listed);
        const int id = venueId(dialog.historySingersModel(), newName);
        QVERIFY(id > 0);
        const int index = filter->findData(id);
        QVERIFY(index >= 0);
        QCOMPARE(filter->itemText(index), newName);
        QCOMPARE(queryValue("SELECT tag FROM regularVenues WHERE name='Friday Hall'").toString(), QString("FRI"));
        QTRY_COMPARE(QApplication::activeWindow(), static_cast<QWidget *>(&dialog));
        QCOMPARE(dialog.focusWidget(), static_cast<QWidget *>(manageButton));
    }
};

QTEST_MAIN(RegularHistoryEditTest)
#include "regular_history_edit_test.moc"
