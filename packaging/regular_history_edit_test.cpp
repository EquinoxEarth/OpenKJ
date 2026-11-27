#include "databaseschema.h"
#include "dlgregularsingers.h"

#include <QAbstractButton>
#include <QMessageBox>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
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
};

QTEST_MAIN(RegularHistoryEditTest)
#include "regular_history_edit_test.moc"
