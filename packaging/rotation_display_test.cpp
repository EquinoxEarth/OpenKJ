#include "rotationdisplay.h"
#include "backgroundvideo.h"
#include "models/tablemodelrotation.h"
#include "nightendtimecontrol.h"
#include "videodisplay.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QFocusEvent>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMediaPlayer>
#include <QSplitter>
#include <QStandardItemModel>
#include <QTableView>
#include <QTreeView>
#include <QSignalSpy>
#include <QScreen>
#include <QSemaphore>
#include <QScopeGuard>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QPainter>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QToolTip>
#include <QToolButton>
#include <QVariantAnimation>
#include <QVideoFrame>
#include <QVideoSink>
#include <QVBoxLayout>
#include <spdlog/sinks/null_sink.h>
#include <algorithm>
#include <ctime>

static QList<okj::RotationSinger> singers()
{
    QList<okj::RotationSinger> result;
    const QStringList names{"Alex", "Jamie", "Morgan", "Taylor", "Chris", "Drew"};
    const QList<int> ids{71, 8, 105, 42, 91, 16};
    for (int i = 0; i < names.size(); ++i) {
        okj::RotationSinger singer(ids[i], names[i], i, false, QDateTime::currentDateTime());
        if (i != 1 && i != 3)
            singer.cachedNextSongPath = QString("/test/song-%1.zip").arg(i);
        result.append(singer);
    }
    return result;
}

static QList<okj::RotationSinger> timedSingers()
{
    QList<okj::RotationSinger> result;
    for (int i = 0; i < 4; ++i) {
        okj::RotationSinger singer(10 + i, QString(QChar('A' + i)), i, false, QDateTime{});
        singer.cachedNextSongPath = QString("/test/night-%1.mp4").arg(i);
        singer.cachedNextSongDurationMs = 120000;
        result.append(singer);
    }
    return result;
}

class RotationDisplayTest : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        Settings settings;
        settings.setRotationAltSortOrder(false);
        settings.setEstimationSingerPad(0);
        settings.setEstimationEmptySongLength(0);
        settings.setEstimationSkipEmptySingers(true);
        settings.setRotationDisplayVisible(false);
        settings.setRotationDisplayFullscreen(false);
        settings.setRotationDisplayTicker(false);
        settings.setRotationDisplayTickerLabel({});
        settings.setRotationDisplaySingerCount(5);
        settings.setRotationDisplayShowEmptySingers(false);
        settings.setRotationDisplayShowSummary(false);
        settings.setRotationDisplayHideNameNotes(false);
        settings.setRotationDisplayVideoEnabled(false);
        settings.setRotationDisplayVideoOnLeft(true);
        settings.setRotationDisplayShowHeading(true);
        settings.setRotationDisplayBackgroundColor(QColor("#101820"));
        settings.setRotationDisplayBackgroundImage({});
        settings.setRotationDisplayBackgroundDimming(0);
        settings.setRotationDisplayIdleImage({});
        settings.setRotationDisplayIdleLogoSize(100);
        settings.setRotationDisplayIdleLogoShadow(false);
        settings.setRotationDisplayTextColor(QColor("#f1f5f9"));
        QFont font = QApplication::font();
        font.setPointSize(48);
        settings.setRotationDisplayFont(font);
    }

    void cleanup()
    {
        Settings::setSafeStartupMode(false);
        Settings::configureMacUiRestore("4.2.0");
    }

    void displayPerformance()
    {
        if (!qEnvironmentVariableIsSet("OPENKJ_DISPLAY_BENCH"))
            QSKIP("Set OPENKJ_DISPLAY_BENCH=1 to run the offscreen rendering benchmark");
        Settings settings;
        const auto prescale = settings.cdgPrescalingEnabled();
        const auto aspect = settings.enforceAspectRatio();
        const auto restore = qScopeGuard([&] {
            settings.setCdgPrescalingEnabled(prescale);
            settings.setEnforceAspectRatio(aspect);
        });
        settings.setCdgPrescalingEnabled(true);
        settings.setEnforceAspectRatio(true);
        TableModelRotation model;
        model.onRotationLoaded(singers());
        QTemporaryDir dir;
        QImage bg(2560, 1440, QImage::Format_RGB32);
        bg.fill(Qt::darkBlue);
        const auto path = dir.filePath("bg.png");
        QVERIFY(bg.save(path));
        settings.setRotationDisplayBackgroundImage(path);
        settings.setRotationDisplayBackgroundDimming(40);
        settings.setRotationDisplayTicker(true);
        RotationDisplay display(model);
        display.resize(1920, 1080);
        display.show();
        auto *animation = display.findChild<QVariantAnimation *>("rotationTickerAnimation");
        auto *strip = display.findChild<QWidget *>("rotationTickerStrip");
        QVERIFY(animation && strip && animation->state() == QAbstractAnimation::Running);
        animation->pause();
        QPixmap output(display.size());
        auto measure = [](const char *name, int n, auto fn) {
            for (int i = 0; i < 10; ++i)
                fn(i);
            QElapsedTimer timer;
            timer.start();
            const auto cpu = std::clock();
            for (int i = 0; i < n; ++i)
                fn(i);
            qInfo() << name << "ms/frame wall" << timer.nsecsElapsed() / 1e6 / n
                    << "cpu" << 1000.0 * (std::clock() - cpu) / CLOCKS_PER_SEC / n;
        };
        measure("ticker", 500, [&](int i) {
            animation->setCurrentTime(i * 16);
            display.render(&output, QPoint(), QRegion(strip->geometry()));
        });
        settings.setRotationDisplayTicker(false);
        display.applySettings();
        measure("rotation", 100, [&](int) { display.render(&output); });
        display.hide();
        VideoDisplay singer, preview, rotation;
        singer.resize(1920, 1080);
        preview.resize(360, 240);
        rotation.resize(1280, 720);
        const QList<VideoDisplay *> views{&singer, &preview, &rotation};
        for (auto *view : views)
            view->show();
        singer.setBackground(QPixmap::fromImage(bg));
        measure("singer", 100, [&](int) { singer.render(&output); });
        QImage cdg(300, 216, QImage::Format_RGB888);
        cdg.fill(Qt::black);
        QPainter p(&cdg);
        p.setPen(Qt::yellow);
        for (int i = 20; i < 216; i += 32)
            p.drawText(25, i, "OpenKJ karaoke lyrics");
        p.end();

        // Serialize samples for consistent frame counts. Only the benchmark waits.
        QThreadPool pool;
        pool.setMaxThreadCount(1);
        double gui = 0;
        measure("cdg", 100, [&](int i) {
            if (i == 0)
                gui = 0;
            cdg.setPixelColor(i, 0, Qt::red);
            QElapsedTimer timer;
            timer.start();
            QList<QSize> sizes;
            for (auto *view : views)
                sizes.append(view->size());
            QSemaphore done;
            auto future = VideoDisplayFrame::prepareCdg(pool, cdg, sizes, settings.cdgPrescalingEnabled(),
                settings.enforceAspectRatio() ? Qt::KeepAspectRatio : Qt::IgnoreAspectRatio);
            auto completion = future.then([&](const std::shared_ptr<VideoDisplayFrame> &) { done.release(); });
            gui += timer.nsecsElapsed() / 1e6;
            done.acquire();
            timer.start();
            auto frame = future.result();
            for (auto *view : views)
                view->updateSharedFrame(frame);
            for (auto *view : views)
                view->render(&output);
            gui += timer.nsecsElapsed() / 1e6;
        });
        qInfo() << "CDG GUI ms/frame" << gui / 100;
    }

    void nightEndTimeControlEditsAndClearsTheSessionCutoff()
    {
        NightEndTimeControl control;
        auto *enabled = control.findChild<QCheckBox *>("checkBoxNightEndTime");
        auto *edit = control.findChild<QLineEdit *>("lineEditNightEndTime");
        auto *set = control.findChild<QToolButton *>("buttonSetNightEndTime");
        QVERIFY(enabled);
        QVERIFY(edit);
        QVERIFY(set);
        QVERIFY(!enabled->isChecked());
        QVERIFY(!control.endTime().isValid());
        QVERIFY(!edit->isHidden());
        QVERIFY(!edit->isEnabled());
        QVERIFY(edit->text().isEmpty());
        QVERIFY(!set->isEnabled());
        QSignalSpy changed(&control, &NightEndTimeControl::endTimeChanged);
        TableModelRotation model;
        model.onRotationLoaded(timedSingers());
        connect(&control, &NightEndTimeControl::endTimeChanged, &model, &TableModelRotation::setNightEndTime);

        // A finish event while disabled must not enable a cutoff.
        QVERIFY(QMetaObject::invokeMethod(edit, "editingFinished"));
        QVERIFY(changed.isEmpty());
        QVERIFY(!control.endTime().isValid());

        enabled->setChecked(true);
        QVERIFY(!control.endTime().isValid());
        QVERIFY(edit->isEnabled());
        QVERIFY(set->isEnabled());
        QVERIFY(edit->text().isEmpty());
        QVERIFY(changed.isEmpty());
        QVERIFY(!model.nightEndTime().isValid());

        // Invalid input before the first accepted time restores the empty field.
        QTest::keyClicks(edit, "25:99");
        QTest::keyClick(edit, Qt::Key_Return);
        QVERIFY(edit->text().isEmpty());
        QVERIFY(!control.endTime().isValid());
        QVERIFY(changed.isEmpty());
        QVERIFY(!QToolTip::text().isEmpty());
        QToolTip::hideText();

        // The entire value can be replaced; typing alone does not move the cutoff.
        QTest::keyClicks(edit, "23:30");
        QCOMPARE(edit->text(), QString("23:30"));
        QVERIFY(!control.endTime().isValid());
        QVERIFY(changed.isEmpty());
        const auto beforeEdit = QDateTime::currentDateTime();
        QTest::keyClick(edit, Qt::Key_Return);
        const auto afterEdit = QDateTime::currentDateTime();
        const auto cutoff = control.endTime();
        QVERIFY(cutoff == NightEndTimeControl::nextOccurrence(QTime(23, 30), beforeEdit)
                || cutoff == NightEndTimeControl::nextOccurrence(QTime(23, 30), afterEdit));
        QCOMPARE(edit->text(), QString("11:30 PM"));
        QCOMPARE(changed.size(), 1);
        const auto acceptedSignalCount = changed.size();
        QCOMPARE(changed.last().first().toDateTime(), cutoff);
        QCOMPARE(model.nightEndTime(), cutoff);

        // Focus loss after Enter must not resolve or emit the accepted value again.
        QFocusEvent focusOut(QEvent::FocusOut, Qt::TabFocusReason);
        QApplication::sendEvent(edit, &focusOut);
        QCOMPARE(control.endTime(), cutoff);
        QCOMPARE(changed.size(), acceptedSignalCount);

        edit->selectAll();
        QTest::keyClicks(edit, "25:99");
        QTest::keyClick(edit, Qt::Key_Return);
        QCOMPARE(edit->text(), QString("11:30 PM"));
        QCOMPARE(control.endTime(), cutoff);
        QCOMPARE(model.nightEndTime(), cutoff);
        QCOMPARE(changed.size(), acceptedSignalCount);
        QVERIFY(!QToolTip::text().isEmpty());
        QToolTip::hideText();

        // A time-only cutoff stays on its resolved date after it passes.
        QVERIFY(model.singerLikelyPastEndTime(10, cutoff.addSecs(1)));
        QCOMPARE(model.nightEndTime(), cutoff);
        QCOMPARE(control.endTime(), cutoff);

        enabled->setChecked(false);
        QVERIFY(!control.endTime().isValid());
        QVERIFY(!edit->isHidden());
        QVERIFY(!edit->isEnabled());
        QVERIFY(!set->isEnabled());
        QCOMPARE(edit->text(), QString("11:30 PM"));
        QVERIFY(!changed.last().first().toDateTime().isValid());
        QVERIFY(!model.nightEndTime().isValid());
        NightEndTimeControl reopened;
        QVERIFY(!reopened.endTime().isValid());
        QVERIFY(reopened.findChild<QLineEdit *>("lineEditNightEndTime")->text().isEmpty());
    }

    void nightEndTimeControlRetainsItsDateUntilReenabled()
    {
        auto initial = QDateTime::currentDateTime().addDays(-2);
        initial.setTime(QTime(0, 37));
        NightEndTimeControl control(initial);
        auto *enabled = control.findChild<QCheckBox *>("checkBoxNightEndTime");
        auto *edit = control.findChild<QLineEdit *>("lineEditNightEndTime");
        auto *set = control.findChild<QToolButton *>("buttonSetNightEndTime");
        QVERIFY(enabled);
        QVERIFY(edit);
        QVERIFY(set);
        QVERIFY(enabled->isChecked());
        QVERIFY(edit->isEnabled());
        QVERIFY(set->isEnabled());
        QCOMPARE(edit->text(), QString("12:37 AM"));
        QCOMPARE(control.endTime(), initial);
        QSignalSpy changed(&control, &NightEndTimeControl::endTimeChanged);

        // Merely entering and leaving the field must retain a cutoff that passed.
        QTest::keyClick(edit, Qt::Key_Return);
        QVERIFY(QMetaObject::invokeMethod(edit, "editingFinished"));
        QCOMPARE(control.endTime(), initial);
        QVERIFY(changed.isEmpty());

        enabled->setChecked(false);
        QVERIFY(!control.endTime().isValid());
        const auto beforeEnable = QDateTime::currentDateTime();
        enabled->setChecked(true);
        const auto afterEnable = QDateTime::currentDateTime();
        QVERIFY(control.endTime() == NightEndTimeControl::nextOccurrence(QTime(0, 37), beforeEnable)
                || control.endTime() == NightEndTimeControl::nextOccurrence(QTime(0, 37), afterEnable));
        QCOMPARE(edit->text(), QString("12:37 AM"));
        QCOMPARE(changed.size(), 2);
    }

    void nightEndTimeControlSelectsAndSubmitsText()
    {
        QMainWindow window;
        auto *central = new QWidget(&window);
        window.setCentralWidget(central);
        auto *layout = new QVBoxLayout(central);
        auto *control = new NightEndTimeControl({}, central);
        auto *outside = new QLineEdit(central);
        layout->addWidget(control);
        layout->addWidget(outside);
        auto *enabled = control->findChild<QCheckBox *>("checkBoxNightEndTime");
        auto *edit = control->findChild<QLineEdit *>("lineEditNightEndTime");
        auto *set = control->findChild<QToolButton *>("buttonSetNightEndTime");
        QVERIFY(enabled);
        QVERIFY(edit);
        QVERIFY(set);
        QCOMPARE(set->focusPolicy(), Qt::NoFocus);
        QSignalSpy changed(control, &NightEndTimeControl::endTimeChanged);
        window.resize(520, 130);
        window.show();
        window.activateWindow();
        outside->setFocus();
        QTRY_VERIFY(outside->hasFocus());

        QTest::mouseClick(enabled, Qt::LeftButton);
        QVERIFY(enabled->isChecked());
        QVERIFY(edit->text().isEmpty());
        QVERIFY(!control->endTime().isValid());
        QVERIFY(changed.isEmpty());

        QTest::mouseClick(edit, Qt::LeftButton);
        QTRY_VERIFY(edit->hasFocus());
        QTest::keyClicks(edit, "1130a");
        QVERIFY(!control->endTime().isValid());
        QVERIFY(changed.isEmpty());
        QVERIFY(!edit->hasSelectedText());
        // A second click selects the whole time even though the field has focus.
        QTest::mouseClick(edit, Qt::LeftButton, Qt::NoModifier, QPoint(3, edit->height() / 2));
        QCOMPARE(edit->selectedText(), QString("1130a"));

        QTest::keyClick(edit, Qt::Key_Return);
        QCOMPARE(edit->text(), QString("11:30 AM"));
        QCOMPARE(control->endTime().time(), QTime(11, 30));
        QTRY_VERIFY(window.hasFocus());
        QVERIFY(!edit->hasFocus());
        QCOMPARE(changed.size(), 1);
        const auto morningCutoff = control->endTime();
        set->click();
        QCOMPARE(control->endTime(), morningCutoff);
        QCOMPARE(changed.size(), 1);

        QTest::mouseClick(edit, Qt::LeftButton);
        QTRY_VERIFY(edit->hasFocus());
        QCOMPARE(edit->selectedText(), QString("11:30 AM"));
        QTest::keyClicks(edit, "1130p");
        QCOMPARE(control->endTime(), morningCutoff);
        QTest::mouseClick(set, Qt::LeftButton);
        QCOMPARE(edit->text(), QString("11:30 PM"));
        QCOMPARE(control->endTime().time(), QTime(23, 30));
        QTRY_VERIFY(window.hasFocus());
        QVERIFY(!edit->hasFocus());
        QVERIFY(!set->hasFocus());
        QCOMPARE(changed.size(), 2);

        // Clicking away commits the edit and leaves focus at the clicked widget.
        QTest::mouseClick(edit, Qt::LeftButton);
        QTRY_VERIFY(edit->hasFocus());
        QCOMPARE(edit->selectedText(), QString("11:30 PM"));
        QTest::keyClicks(edit, "130a");
        QTest::mouseClick(outside, Qt::LeftButton);
        QTRY_VERIFY(outside->hasFocus());
        QCOMPARE(edit->text(), QString("1:30 AM"));
        QCOMPARE(control->endTime().time(), QTime(1, 30));
        QCOMPARE(changed.size(), 3);
    }

    void nightEndTimeParsesText_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("reference");
        QTest::addColumn<QString>("expected");
        const QString evening("2026-11-29T22:00:00Z");
        const QString morning("2026-11-29T10:00:00Z");
        QTest::newRow("hour-with-am") << QString("1am") << evening << QString("2026-11-30T01:00:00Z");
        QTest::newRow("compact-am") << QString("130am") << evening << QString("2026-11-30T01:30:00Z");
        QTest::newRow("colon-pm") << QString("1:30 pm") << morning << QString("2026-11-29T13:30:00Z");
        QTest::newRow("short-compact-am") << QString("1130a") << morning << QString("2026-11-29T11:30:00Z");
        QTest::newRow("short-colon-am") << QString("11:30a") << morning << QString("2026-11-29T11:30:00Z");
        QTest::newRow("short-compact-pm") << QString("1130p") << morning << QString("2026-11-29T23:30:00Z");
        QTest::newRow("short-colon-pm") << QString("11:30p") << morning << QString("2026-11-29T23:30:00Z");
        QTest::newRow("short-trim-and-case") << QString("  11:30 P  ") << morning << QString("2026-11-29T23:30:00Z");
        QTest::newRow("short-midnight") << QString("12a") << evening << QString("2026-11-30T00:00:00Z");
        QTest::newRow("short-noon") << QString("12p") << morning << QString("2026-11-29T12:00:00Z");
        QTest::newRow("trim-and-case") << QString("  1:30 PM  ") << morning << QString("2026-11-29T13:30:00Z");
        QTest::newRow("dotted-am") << QString("1:30 a.m.") << evening << QString("2026-11-30T01:30:00Z");
        QTest::newRow("dotted-pm") << QString("1:30 p.m.") << morning << QString("2026-11-29T13:30:00Z");
        QTest::newRow("24h-colon") << QString("23:30") << evening << QString("2026-11-29T23:30:00Z");
        QTest::newRow("24h-compact") << QString("2330") << evening << QString("2026-11-29T23:30:00Z");
        QTest::newRow("24h-hour") << QString("23") << evening << QString("2026-11-29T23:00:00Z");
        QTest::newRow("ambiguous-evening") << QString("1:30") << evening << QString("2026-11-30T01:30:00Z");
        QTest::newRow("ambiguous-morning") << QString("1:30") << morning << QString("2026-11-29T13:30:00Z");
        QTest::newRow("ambiguous-compact") << QString("130") << morning << QString("2026-11-29T13:30:00Z");
        QTest::newRow("ambiguous-four-digits") << QString("0130") << evening << QString("2026-11-30T01:30:00Z");
        QTest::newRow("ambiguous-hour") << QString("1") << morning << QString("2026-11-29T13:00:00Z");
        QTest::newRow("ambiguous-noon") << QString("12") << morning << QString("2026-11-29T12:00:00Z");
        QTest::newRow("ambiguous-midnight") << QString("12") << evening << QString("2026-11-30T00:00:00Z");
        QTest::newRow("explicit-midnight") << QString("12am") << evening << QString("2026-11-30T00:00:00Z");
        QTest::newRow("explicit-noon") << QString("12pm") << morning << QString("2026-11-29T12:00:00Z");
        QTest::newRow("named-midnight") << QString("midnight") << evening << QString("2026-11-30T00:00:00Z");
        QTest::newRow("named-noon") << QString("noon") << morning << QString("2026-11-29T12:00:00Z");
        QTest::newRow("zero-hour") << QString("0") << evening << QString("2026-11-30T00:00:00Z");
        QTest::newRow("zero-compact") << QString("0030") << evening << QString("2026-11-30T00:30:00Z");
        QTest::newRow("explicit-exact-time") << QString("1am") << QString("2026-11-29T01:00:00Z")
            << QString("2026-11-30T01:00:00Z");
        QTest::newRow("ambiguous-exact-time") << QString("1") << QString("2026-11-29T01:00:00Z")
            << QString("2026-11-29T13:00:00Z");
        QTest::newRow("same-minute-passed") << QString("1am") << QString("2026-11-29T01:00:30Z")
            << QString("2026-11-30T01:00:00Z");
        QTest::newRow("year-rollover") << QString("0:00") << QString("2026-12-31T23:45:00Z")
            << QString("2027-01-01T00:00:00Z");

        const QStringList invalid{"", " ", "later", "-1", "+1", "24", "24:00", "2400", "25:99",
                                  "1:60", "160am", "0am", "13pm", "23:30pm", "1:3", "1:300",
                                  "123:45", "12345", "1:30:00", "1.30", "1:30 pm today", "am",
                                  "0a", "13p", "1130px", "11:30a today"};
        for (int i = 0; i < invalid.size(); ++i)
            QTest::newRow(qPrintable(QString("invalid-%1").arg(i))) << invalid[i] << evening << QString{};
    }

    void nightEndTimeParsesText()
    {
        QFETCH(QString, text);
        QFETCH(QString, reference);
        QFETCH(QString, expected);
        const auto now = QDateTime::fromString(reference, Qt::ISODate);
        QCOMPARE(NightEndTimeControl::parseTimeText(text, now), QDateTime::fromString(expected, Qt::ISODate));
        QVERIFY(!NightEndTimeControl::parseTimeText(text, {}).isValid());
    }

    void nightEndTimeResolvesToTheNextOccurrence_data()
    {
        QTest::addColumn<QString>("reference");
        QTest::addColumn<QTime>("time");
        QTest::addColumn<QString>("expected");
        QTest::newRow("evening-to-next-1am")
            << QString("2026-11-29T22:00:00Z") << QTime(1, 0) << QString("2026-11-30T01:00:00Z");
        QTest::newRow("before-1am-today")
            << QString("2026-11-29T00:30:00Z") << QTime(1, 0) << QString("2026-11-29T01:00:00Z");
        QTest::newRow("exactly-1am-means-tomorrow")
            << QString("2026-11-29T01:00:00Z") << QTime(1, 0) << QString("2026-11-30T01:00:00Z");
        QTest::newRow("same-minute-already-passed")
            << QString("2026-11-29T01:00:30Z") << QTime(1, 0) << QString("2026-11-30T01:00:00Z");
        QTest::newRow("later-tonight")
            << QString("2026-11-29T19:00:00Z") << QTime(23, 30) << QString("2026-11-29T23:30:00Z");
        QTest::newRow("midnight-year-rollover")
            << QString("2026-12-31T23:45:00Z") << QTime(0, 0) << QString("2027-01-01T00:00:00Z");
    }

    void nightEndTimeResolvesToTheNextOccurrence()
    {
        QFETCH(QString, reference);
        QFETCH(QTime, time);
        QFETCH(QString, expected);
        const auto now = QDateTime::fromString(reference, Qt::ISODate);
        QCOMPARE(NightEndTimeControl::nextOccurrence(time, now), QDateTime::fromString(expected, Qt::ISODate));
        QVERIFY(!NightEndTimeControl::nextOccurrence({}, now).isValid());
        QVERIFY(!NightEndTimeControl::nextOccurrence(time, {}).isValid());
    }

    void cutoffUsesSongStartAndAnAbsoluteDate()
    {
        const auto now = QDateTime::fromString("2026-11-29T23:57:00Z", Qt::ISODate);
        TableModelRotation model;
        model.onRotationLoaded(timedSingers());
        QVERIFY(!model.nightEndTime().isValid());
        QVERIFY(!model.singerLikelyPastEndTime(13, now));

        // Starting before the cutoff is allowed even if the song finishes later.
        model.setNightEndTime(now.addSecs(60));
        QVERIFY(!model.singerLikelyPastEndTime(10, now));
        QVERIFY(model.singerLikelyPastEndTime(11, now));
        QVERIFY(!model.singerLikelyPastEndTime(-999, now));

        // The third singer starts exactly at 00:01 on the next calendar date.
        const auto midnightCutoff = QDateTime::fromString("2026-11-30T00:01:00Z", Qt::ISODate);
        model.setNightEndTime(midnightCutoff);
        QVERIFY(!model.singerLikelyPastEndTime(11, now));
        QVERIFY(model.singerLikelyPastEndTime(12, now));
        QVERIFY(model.singerLikelyPastEndTime(10, midnightCutoff));
        QVERIFY(model.singerLikelyPastEndTime(10, midnightCutoff.addDays(1)));
        QCOMPARE(model.nightEndTime(), midnightCutoff);

        TableModelRotation nextSession;
        nextSession.onRotationLoaded(timedSingers());
        QVERIFY(!nextSession.nightEndTime().isValid());
        QVERIFY(!nextSession.singerLikelyPastEndTime(13, now));
        model.setNightEndTime({});
        QVERIFY(!model.singerLikelyPastEndTime(13, midnightCutoff.addDays(1)));
    }

    void cutoffFollowsPlaybackOrderAndCurrentSongRemainder_data()
    {
        QTest::addColumn<bool>("keepCurrentOnTop");
        QTest::addColumn<QList<int>>("order");
        QTest::newRow("normal-middle") << false << QList<int>({12, 13, 10, 11});
        QTest::newRow("pinned-middle") << true << QList<int>({10, 12, 13, 11});
    }

    void cutoffFollowsPlaybackOrderAndCurrentSongRemainder()
    {
        QFETCH(bool, keepCurrentOnTop);
        QFETCH(QList<int>, order);
        Settings settings;
        settings.setRotationAltSortOrder(keepCurrentOnTop);
        settings.setEstimationSingerPad(10);
        const auto now = QDateTime::fromString("2026-11-29T22:00:00Z", Qt::ISODate);
        TableModelRotation model;
        model.onRotationLoaded(timedSingers());
        model.setCurrentSinger(11);
        model.setCurRemainSecs(30);
        model.setPlaybackActive(true);
        model.setNightEndTime(now.addSecs(170));

        // 30 seconds remaining + 10 seconds changeover: starts at 40, 170, 300.
        QVERIFY(!model.singerLikelyPastEndTime(order[0], now));
        QVERIFY(model.singerLikelyPastEndTime(order[1], now));
        QVERIFY(model.singerLikelyPastEndTime(order[2], now));
        QVERIFY(!model.singerLikelyPastEndTime(11, now));
        model.setCurRemainSecs(0);
        QVERIFY(!model.singerLikelyPastEndTime(order[1], now));

        // After Stop, the normal mode retains its cursor; pinned mode moves it.
        model.setPlaybackActive(false);
        if (keepCurrentOnTop) {
            model.singerMove(model.getSinger(11).position, 3);
            model.setCurrentSinger(-1);
        }
        QVERIFY(!model.singerLikelyPastEndTime(order[0], now));
        QVERIFY(!model.singerLikelyPastEndTime(order[1], now));
        QVERIFY(model.singerLikelyPastEndTime(order[2], now));
        QVERIFY(model.singerLikelyPastEndTime(11, now));
    }

    void cutoffUsesUnknownDurationAndEmptySingerPreferences()
    {
        Settings settings;
        settings.setEstimationEmptySongLength(90);
        settings.setEstimationSingerPad(15);
        auto records = timedSingers();
        records[1].cachedNextSongPath.clear();
        records[1].cachedNextSongDurationMs = 0;
        records[2].cachedNextSongDurationMs = 0;
        const auto now = QDateTime::fromString("2026-11-29T22:00:00Z", Qt::ISODate);
        TableModelRotation model;
        model.onRotationLoaded(records);
        model.setNightEndTime(now.addSecs(200));
        QVERIFY(!model.singerLikelyPastEndTime(11, now)); // Empty singers are skipped.
        QVERIFY(!model.singerLikelyPastEndTime(12, now)); // Starts at 135 seconds.
        QVERIFY(model.singerLikelyPastEndTime(13, now)); // Starts at 240 seconds.

        settings.setEstimationSkipEmptySingers(false);
        model.invalidateWaitEstimates();
        QVERIFY(!model.singerLikelyPastEndTime(11, now)); // Empty turn starts at 135.
        QVERIFY(model.singerLikelyPastEndTime(12, now)); // Empty turn adds 105 seconds.
        settings.setEstimationEmptySongLength(10);
        model.invalidateWaitEstimates();
        QVERIFY(!model.singerLikelyPastEndTime(12, now));
        QVERIFY(!model.singerLikelyPastEndTime(13, now));
    }

    void cutoffUpdatesRowRolesAfterQueueEditsAndReordering()
    {
        TableModelRotation model;
        auto records = timedSingers();
        model.onRotationLoaded(records);
        QSignalSpy changed(&model, &TableModelRotation::dataChanged);
        const auto cutoff = QDateTime::currentDateTime().addSecs(60);
        model.setNightEndTime(cutoff);
        QVERIFY(!changed.isEmpty());
        auto first = model.index(0, TableModelRotation::COL_NAME);
        auto second = model.index(1, TableModelRotation::COL_NAME);
        QVERIFY(!first.data(TableModelRotation::LikelyPastEndTimeRole).toBool());
        QVERIFY(second.data(TableModelRotation::LikelyPastEndTimeRole).toBool());
        QVERIFY(second.flags().testFlag(Qt::ItemIsEnabled));
        QVERIFY(second.flags().testFlag(Qt::ItemIsSelectable));

        records[0].cachedNextSongDurationMs = 30000;
        model.onRotationLoaded(records);
        QVERIFY(!second.data(TableModelRotation::LikelyPastEndTimeRole).toBool());
        model.singerMove(2, 0);
        QVERIFY(!model.index(0, TableModelRotation::COL_NAME)
                     .data(TableModelRotation::LikelyPastEndTimeRole).toBool());
        QVERIFY(model.index(1, TableModelRotation::COL_NAME)
                    .data(TableModelRotation::LikelyPastEndTimeRole).toBool());
        model.setNightEndTime(cutoff.addSecs(3600));
        QVERIFY(!model.index(1, TableModelRotation::COL_NAME)
                     .data(TableModelRotation::LikelyPastEndTimeRole).toBool());
        model.setNightEndTime({});
        for (int row = 0; row < model.rowCount({}); ++row)
            QVERIFY(!model.index(row, TableModelRotation::COL_NAME)
                         .data(TableModelRotation::LikelyPastEndTimeRole).toBool());
    }

    void cutoffRecalculatesAfterRotationModeChanges()
    {
        Settings settings;
        settings.setEstimationSingerPad(10);
        const auto now = QDateTime::fromString("2026-11-29T22:00:00Z", Qt::ISODate);
        TableModelRotation model;
        model.onRotationLoaded(timedSingers());
        model.setCurrentSinger(11);
        model.setCurRemainSecs(30);
        model.setPlaybackActive(true);
        model.setNightEndTime(now.addSecs(170));
        QVERIFY(!model.singerLikelyPastEndTime(12, now));
        QVERIFY(model.singerLikelyPastEndTime(10, now));
        settings.setRotationAltSortOrder(true);
        model.invalidateWaitEstimates();
        QVERIFY(!model.singerLikelyPastEndTime(10, now));
        QVERIFY(model.singerLikelyPastEndTime(12, now));
    }

    void cutoffDimsSingerTextAndActionIconsWithoutDisablingSelection()
    {
        Settings settings;
        const auto restoreNextSong = qScopeGuard([previous = settings.rotationShowNextSong()] {
            Settings().setRotationShowNextSong(previous);
        });
        settings.setRotationShowNextSong(true);
        TableModelRotation model;
        auto records = timedSingers();
        for (auto &singer : records) {
            singer.cachedNextSongArtist = "Artist";
            singer.cachedNextSongTitle = "A song title";
        }
        model.onRotationLoaded(records);
        ItemDelegateRotation delegate;
        QStyleOptionViewItem option;
        option.rect = QRect(0, 0, 240, 48);
        option.state = QStyle::State_Enabled | QStyle::State_Selected;
        option.font = QApplication::font();
        option.palette = QApplication::palette();
        bool painterOpacityRestored = true;
        const auto alphaSum = [&](int column) {
            QImage image(option.rect.size(), QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setOpacity(0.8);
            delegate.paint(&painter, option, model.index(1, column));
            painterOpacityRestored &= qFuzzyCompare(painter.opacity(), 0.8);
            painter.end();
            qint64 sum = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    sum += qAlpha(image.pixel(x, y));
            return sum;
        };
        for (int column : {TableModelRotation::COL_NAME, TableModelRotation::COL_NEXT_SONG,
                           TableModelRotation::COL_REGULAR, TableModelRotation::COL_PAUSE,
                           TableModelRotation::COL_DELETE}) {
            model.setNightEndTime({});
            const auto normalAlpha = alphaSum(column);
            model.setNightEndTime(QDateTime::currentDateTime().addSecs(60));
            const auto dimAlpha = alphaSum(column);
            QVERIFY(dimAlpha > 0);
            QVERIFY2(dimAlpha < normalAlpha * 0.8, qPrintable(QString::number(column)));
        }
        QVERIFY(painterOpacityRestored);

        QWidget preview;
        auto *layout = new QVBoxLayout(&preview);
        auto *control = new NightEndTimeControl(model.nightEndTime(), &preview);
        auto *table = new QTableView(&preview);
        layout->addWidget(control);
        layout->addWidget(table);
        table->setModel(&model);
        table->setItemDelegate(&delegate);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        for (int column : {TableModelRotation::COL_POSITION, TableModelRotation::COL_ADDTS})
            table->hideColumn(column);
        table->setColumnWidth(TableModelRotation::COL_NAME, 180);
        table->setColumnWidth(TableModelRotation::COL_NEXT_SONG, 220);
        table->selectRow(1);
        QVERIFY(!table->selectionModel()->selectedRows().isEmpty());
        if (const auto path = qEnvironmentVariable("OPENKJ_NIGHT_PREVIEW"); !path.isEmpty()) {
            preview.resize(820, 300);
            preview.show();
            QTest::qWait(20);
            QVERIFY(preview.grab().save(path));
        }
    }

    void rotationListDisplayDefaults()
    {
        Settings settings;
        auto *storage = settings.findChild<QSettings *>();
        QVariantMap saved;
        for (const auto &key : {"rotationDisplayPosition", "rotationShowNextSong", "rotationAltSortOrder"}) {
            saved.insert(key, storage->value(key));
            storage->remove(key);
        }
        const auto restore = qScopeGuard([&] {
            for (auto it = saved.cbegin(); it != saved.cend(); ++it) {
                if (it.value().isValid())
                    storage->setValue(it.key(), it.value());
                else
                    storage->remove(it.key());
            }
        });

        QVERIFY(settings.rotationDisplayPosition());
        QVERIFY(!settings.rotationShowNextSong());
        QVERIFY(!settings.rotationAltSortOrder());

        settings.setRotationDisplayPosition(false);
        settings.setRotationShowNextSong(true);
        settings.setRotationAltSortOrder(true);
        Settings reopened;
        QVERIFY(!reopened.rotationDisplayPosition());
        QVERIFY(reopened.rotationShowNextSong());
        QVERIFY(reopened.rotationAltSortOrder());
    }

    void firstLaunchMainWindowLayout()
    {
        Settings settings;
        auto *storage = settings.findChild<QSettings *>();
        const auto savedVideoSize = storage->value("mainWindowVideoSize");
        const auto clearLayout = [&] {
            storage->remove("layoutTestWindow");
            storage->remove("layoutTestRotation");
            storage->remove("layoutTestQueue");
            storage->remove("mainWindowVideoSize");
        };
        const auto restore = qScopeGuard([&] {
            clearLayout();
            if (savedVideoSize.isValid())
                storage->setValue("mainWindowVideoSize", savedVideoSize);
        });
        clearLayout();

        QMainWindow window;
        window.setObjectName("layoutTestWindow");
        QSplitter rotation;
        window.setCentralWidget(&rotation);
        rotation.setObjectName("layoutTestRotation");
        rotation.addWidget(new QWidget);
        rotation.widget(0)->setMinimumWidth(180);
        QSplitter panes(Qt::Vertical);
        rotation.addWidget(&panes);
        panes.setObjectName("layoutTestQueue");
        panes.addWidget(new QWidget);
        panes.addWidget(new QWidget);
        panes.widget(0)->setMinimumHeight(120);
        panes.widget(1)->setMinimumHeight(80);

        Settings::configureMacUiRestore("0.0.0");
        settings.applyMainWindowDefaults(&window, &rotation, &panes);
        QVERIFY(window.isMaximized());
        window.show();
        QTRY_COMPARE(rotation.sizes().first(), 180);
        QTRY_VERIFY(qAbs(panes.sizes().first() - panes.sizes().last()) <= 1);
        QCOMPARE(settings.mainWindowVideoSize(), int(Settings::Small));

        Settings::configureMacUiRestore("4.2.0");
        window.showNormal();
        window.resize(640, 480);
        rotation.setSizes({250, 390});
        panes.setSizes({300, 180});
        settings.saveWindowState(&window);
        settings.saveSplitterState(&rotation);
        settings.saveSplitterState(&panes);
        settings.setMainWindowVideoSize(Settings::Large);
        const auto widths = rotation.sizes();
        const auto heights = panes.sizes();
        const auto size = window.size();
        const auto restoreLayout = [&] {
            settings.applyMainWindowDefaults(&window, &rotation, &panes);
            settings.restoreSplitterState(&panes);
            settings.restoreSplitterState(&rotation);
            settings.restoreWindowState(&window);
        };

        // Simulate a new launch with different initial geometry and pane sizes.
        window.resize(560, 400);
        rotation.setSizes({190, 370});
        panes.setSizes({150, 250});
        Settings::configureMacUiRestore("4.1.1");
        restoreLayout();
        QVERIFY(!window.isMaximized());
        QTRY_COMPARE(window.size(), size);
        QTRY_COMPARE(rotation.sizes(), widths);
        QTRY_COMPARE(panes.sizes(), heights);
        QCOMPARE(settings.mainWindowVideoSize(), int(Settings::Large));

        window.showMaximized();
        QTRY_VERIFY(window.isMaximized());
        settings.saveWindowState(&window);
        window.showNormal();
        Settings::configureMacUiRestore("2.2.1");
        restoreLayout();
        QTRY_VERIFY(window.isMaximized());
        window.showNormal();

        // Incompatible settings must not suppress the first-launch defaults.
        Settings::configureMacUiRestore("1.9.96");
        restoreLayout();
        QTRY_VERIFY(window.isMaximized());
        QTRY_COMPARE(rotation.sizes().first(), 180);
        QTRY_VERIFY(qAbs(panes.sizes().first() - panes.sizes().last()) <= 1);
    }

    void recoverySkipsSavedUiStateAcrossSettingsInstances()
    {
        QWidget mainWindow;
        QDialog dialog;
        QTableView table;
        QTreeView tree;
        QSplitter splitter;
        QStandardItemModel columns(0, 2);
        mainWindow.setObjectName("recoveryTestMainWindow");
        dialog.setObjectName("recoveryTestDialog");
        table.setObjectName("recoveryTestTable");
        tree.setObjectName("recoveryTestTree");
        splitter.setObjectName("recoveryTestSplitter");
        table.setModel(&columns);
        tree.setModel(&columns);
        mainWindow.resize(480, 360);
        dialog.resize(400, 300);
        table.setColumnWidth(0, 180);
        table.hideColumn(1);
        tree.setColumnWidth(0, 190);
        splitter.setOrientation(Qt::Vertical);

        Settings existingConsumer;
        const auto restoreStartupSettings = qScopeGuard([
            &existingConsumer, startupOk = existingConsumer.lastStartupOk(),
            showCdg = existingConsumer.showCdgWindow(),
            cdgFullscreen = existingConsumer.cdgWindowFullscreen()
        ] {
            Settings::setSafeStartupMode(false);
            existingConsumer.setStartupOk(startupOk);
            existingConsumer.setShowCdgWindow(showCdg);
            existingConsumer.setCdgWindowFullscreen(cdgFullscreen);
        });
        {
            Settings previousRun;
            previousRun.setStartupOk(false);
            previousRun.saveWindowState(&mainWindow);
            previousRun.saveWindowState(&dialog);
            previousRun.saveColumnWidths(&table);
            previousRun.saveColumnWidths(&tree);
            previousRun.saveSplitterState(&splitter);
            previousRun.setShowCdgWindow(true);
            previousRun.setCdgWindowFullscreen(true);
            previousRun.setRotationDisplayVisible(true);
            previousRun.setRotationDisplayFullscreen(true);
            previousRun.setRotationDisplayGeometry(mainWindow.saveGeometry());
        }

        QVERIFY(!existingConsumer.lastStartupOk());
        Settings::setSafeStartupMode(true); // Equivalent to accepting the startup prompt.
        Settings newConsumer;
        QVERIFY(Settings::safeStartupMode());
        QVERIFY(!newConsumer.showCdgWindow());
        QVERIFY(!existingConsumer.cdgWindowFullscreen());
        QVERIFY(!newConsumer.rotationDisplayVisible());
        QVERIFY(!newConsumer.rotationDisplayFullscreen());

        mainWindow.resize(320, 240);
        dialog.resize(300, 220);
        table.setColumnWidth(0, 100);
        table.showColumn(1);
        tree.setColumnWidth(0, 100);
        splitter.setOrientation(Qt::Horizontal);
        existingConsumer.restoreWindowState(&mainWindow);
        newConsumer.restoreWindowState(&dialog);
        QVERIFY(!newConsumer.restoreColumnWidths(&table));
        existingConsumer.restoreColumnWidths(&tree);
        newConsumer.restoreSplitterState(&splitter);
        QCOMPARE(mainWindow.size(), QSize(320, 240));
        QCOMPARE(dialog.size(), QSize(300, 220));
        QCOMPARE(table.columnWidth(0), 100);
        QVERIFY(!table.isColumnHidden(1));
        QCOMPARE(tree.columnWidth(0), 100);
        QCOMPARE(splitter.orientation(), Qt::Horizontal);

        TableModelRotation model;
        RotationDisplay recovered(model);
        recovered.setDisplayVisible(newConsumer.rotationDisplayVisible());
        QVERIFY(!recovered.isVisible());
        QCOMPARE(recovered.size(), QSize(600, 720));
        recovered.saveForShutdown();

        Settings::setSafeStartupMode(false);
        QVERIFY(existingConsumer.showCdgWindow());
        QVERIFY(newConsumer.cdgWindowFullscreen());
        QVERIFY(newConsumer.rotationDisplayVisible());
        QVERIFY(newConsumer.rotationDisplayFullscreen());
        existingConsumer.restoreWindowState(&mainWindow);
        newConsumer.restoreWindowState(&dialog);
        QVERIFY(newConsumer.restoreColumnWidths(&table));
        existingConsumer.restoreColumnWidths(&tree);
        newConsumer.restoreSplitterState(&splitter);
        QCOMPARE(mainWindow.size(), QSize(480, 360));
        QCOMPARE(dialog.size(), QSize(400, 300));
        QCOMPARE(table.columnWidth(0), 180);
        QVERIFY(table.isColumnHidden(1));
        QCOMPARE(tree.columnWidth(0), 190);
        QCOMPARE(splitter.orientation(), Qt::Vertical);

        RotationDisplay normal(model);
        QCOMPARE(normal.size(), QSize(480, 360));
        normal.setDisplayVisible(newConsumer.rotationDisplayVisible());
        QTRY_VERIFY(normal.isFullScreen());
        normal.close();

        Settings::setSafeStartupMode(true);
        TableModelRotation recoveryModel;
        RotationDisplay manuallyOpened(recoveryModel);
        manuallyOpened.setDisplayVisible(true);
        QTRY_VERIFY(manuallyOpened.isVisible());
        QVERIFY(!manuallyOpened.isFullScreen());
        manuallyOpened.close();
    }

    void upgradeRestoresRotationDisplayWithLegacyRestoreDisabled()
    {
        Settings settings;
        TableModelRotation model;
        {
            RotationDisplay previous(model);
            previous.resize(515, 421);
            previous.setDisplayVisible(true);
            previous.setFullscreen(true);
            previous.saveForShutdown();
        }

        Settings::configureMacUiRestore("1.9.96");
        QWidget legacyWindow;
        legacyWindow.setObjectName("upgradeTestLegacyWindow");
        legacyWindow.resize(480, 360);
        settings.saveWindowState(&legacyWindow);
        legacyWindow.resize(320, 240);
        settings.restoreWindowState(&legacyWindow);
        QCOMPARE(legacyWindow.size(), QSize(320, 240));

        RotationDisplay upgraded(model);
        QCOMPARE(upgraded.size(), QSize(515, 421));
        upgraded.setDisplayVisible(settings.rotationDisplayVisible());
        QTRY_VERIFY(upgraded.isVisible() && upgraded.isFullScreen());
        upgraded.saveForShutdown();
        QVERIFY(settings.rotationDisplayVisible());
        QVERIFY(settings.rotationDisplayFullscreen());
    }

    void orderWrapsOnceAndLimitFollowsFiltering()
    {
        TableModelRotation model;
        QVERIFY(model.upcomingSingerNames(5, false).isEmpty());
        model.onRotationLoaded(singers());
        QCOMPARE(model.upcomingSingerNames(3, false), QStringList({"Alex", "Morgan", "Chris"}));
        QCOMPARE(model.upcomingSingerNames(3, true), QStringList({"Alex", "Jamie", "Morgan"}));
        QVERIFY(model.upcomingSingerNames(0, true).isEmpty());
        model.setCurrentSinger(105);
        QCOMPARE(model.upcomingSingerNames(3, false), QStringList({"Chris", "Drew", "Alex"}));
        QCOMPARE(model.upcomingSingerNames(20, true), QStringList({"Taylor", "Chris", "Drew", "Alex", "Jamie", "Morgan"}));
        QCOMPARE(model.upcomingSingerNames(20, false), QStringList({"Chris", "Drew", "Alex", "Morgan"}));
        auto records = singers();
        records.removeAt(2); // Current singer was removed: begin at the remaining top.
        model.onRotationLoaded(records);
        QCOMPARE(model.upcomingSingerNames(2, false), QStringList({"Alex", "Chris"}));
        model.onRotationLoaded({singers().first()});
        model.setCurrentSinger(71);
        QCOMPARE(model.upcomingSingerNames(5, false), QStringList({"Alex"}));
    }

    void displayFiltersUpcomingTurnsAtTheEndTime_data()
    {
        QTest::addColumn<bool>("ticker");
        QTest::newRow("vertical-list") << false;
        QTest::newRow("horizontal-ticker") << true;
    }

    void displayFiltersUpcomingTurnsAtTheEndTime()
    {
        QFETCH(bool, ticker);
        Settings settings;
        settings.setRotationDisplayTicker(ticker);
        settings.setRotationDisplaySingerCount(3);

        auto records = timedSingers();
        TableModelRotation model;
        model.onRotationLoaded(records);
        const auto cutoff = QDateTime::currentDateTime().addSecs(180);
        RotationDisplay display(model);
        const QStringList unfiltered = ticker ? QStringList{"A", "B", "C", "D"} : QStringList{"A", "B", "C"};
        QCOMPARE(display.singerNames(), unfiltered);

        model.setNightEndTime(cutoff);
        QTRY_COMPARE(display.singerNames(), (QStringList{"A", "B"}));

        model.setCurrentSinger(11);
        model.setCurRemainSecs(30);
        model.setPlaybackActive(true);
        display.setCurrentSinger(11, "B");
        QTRY_COMPARE(display.singerNames(), (QStringList{"C", "D"}));
        QCOMPARE(display.currentSingerName(), QString("B"));
        QVERIFY(!model.singerLikelyPastEndTime(11));

        model.setCurRemainSecs(80);
        QTRY_COMPARE(display.singerNames(), QStringList{"C"});
        records[2].cachedNextSongDurationMs = 30000;
        model.onRotationLoaded(records);
        QTRY_COMPARE(display.singerNames(), (QStringList{"C", "D"}));

        model.setNightEndTime(QDateTime::currentDateTime().addSecs(-1));
        QTRY_VERIFY(display.singerNames().isEmpty());
        QCOMPARE(display.accessibleDescription(), QString("Now singing: B. No singers before the end time"));
        QCOMPARE(model.nextSinger().name, QString("C"));

        model.setNightEndTime({});
        QTRY_COMPARE(display.singerNames(), (QStringList{"C", "D", "A"}));
        model.setNightEndTime(cutoff);
        QTRY_COMPARE(display.singerNames(), (QStringList{"C", "D"}));
    }

    void displayFilterRefreshesWhenTheCutoffPasses()
    {
        TableModelRotation model;
        model.onRotationLoaded({timedSingers().first()});
        model.setNightEndTime(QDateTime::currentDateTime().addMSecs(1100));
        RotationDisplay display(model);
        QCOMPARE(display.singerNames(), QStringList{"A"});
        QTRY_VERIFY(display.singerNames().isEmpty());
        QCOMPARE(display.accessibleDescription(), QString("No singers before the end time"));
    }

    void venueTagsStaySeparateFromRotationIdentityAndAudienceNames()
    {
        auto database = QSqlDatabase::addDatabase("QSQLITE");
        const auto connectionName = database.connectionName();
        const auto cleanup = qScopeGuard([&] {
            database = {};
            QSqlDatabase::removeDatabase(connectionName);
        });
        database.setDatabaseName(":memory:");
        QVERIFY2(database.open(), qPrintable(database.lastError().text()));
        QSqlQuery query(database);
        QVERIFY(query.exec("CREATE TABLE historySingers (id INTEGER PRIMARY KEY, name TEXT)"));
        QVERIFY(query.exec("CREATE TABLE regularVenues (id INTEGER PRIMARY KEY, tag TEXT)"));
        QVERIFY(query.exec("CREATE TABLE regularVenueSingers (singerId INTEGER, venueId INTEGER)"));
        QVERIFY(query.exec("INSERT INTO historySingers VALUES (1, 'Tony B'), (2, 'Dana M'), (3, 'Alex'), (4, 'ALEX')"));
        QVERIFY(query.exec("INSERT INTO regularVenues VALUES (1, 'LEG'), (2, 'HTL')"));
        QVERIFY(query.exec("INSERT INTO regularVenueSingers VALUES (1, 1), (1, 2), (2, 2), (3, 1)"));

        TableModelRotation model;
        model.setTreatAllSingersAsRegulars(false);
        model.onRotationLoaded({
            okj::RotationSinger(57, "TONY B", 0, true, QDateTime{}),
            okj::RotationSinger(91, "Dana M", 1, false, QDateTime{}),
            okj::RotationSinger(27, "aLeX", 2, true, QDateTime{})
        });
        const auto tony = model.index(0, TableModelRotation::COL_NAME);
        const auto dana = model.index(1, TableModelRotation::COL_NAME);
        const auto alex = model.index(2, TableModelRotation::COL_NAME);
        ItemDelegateRotation delegate;
        const QStyleOptionViewItem option;
        const int nameWidth = delegate.sizeHint(option, tony).width();
        model.refreshVenueTags();
        QCOMPARE(tony.data().toString(), QString("TONY B"));
        QCOMPARE(tony.data(Qt::UserRole).toInt(), 57);
        QCOMPARE(tony.data(TableModelRotation::VenueTagRole).toString(), QString("[HTL, LEG]"));
        QCOMPARE(tony.data(Qt::AccessibleTextRole).toString(), QString("TONY B [HTL, LEG]"));
        QVERIFY(delegate.sizeHint(option, tony).width() > nameWidth);
        QVERIFY(dana.data(TableModelRotation::VenueTagRole).toString().isEmpty());
        QVERIFY(alex.data(TableModelRotation::VenueTagRole).toString().isEmpty());

        model.setTreatAllSingersAsRegulars(true);
        QCOMPARE(dana.data(TableModelRotation::VenueTagRole).toString(), QString("[HTL]"));
        QCOMPARE(model.upcomingSingerNames(3, true), QStringList({"TONY B", "Dana M", "aLeX"}));
        Settings().setRotationDisplayShowEmptySingers(true);
        RotationDisplay display(model);
        display.setCurrentSinger(57, model.getSinger(57).name);
        QCOMPARE(display.currentSingerName(), QString("TONY B"));
        QCOMPARE(display.singerNames(), QStringList({"Dana M", "aLeX"}));

        QVERIFY(query.exec("UPDATE regularVenues SET tag = 'HOTEL' WHERE id = 2"));
        QSignalSpy changed(&model, &TableModelRotation::dataChanged);
        model.refreshVenueTags();
        QCOMPARE(changed.size(), 1);
        QCOMPARE(tony.data(TableModelRotation::VenueTagRole).toString(), QString("[HOTEL, LEG]"));
    }

    void playbackOrderMatchesDisplayAcrossSongCompletion_data()
    {
        QTest::addColumn<bool>("keepCurrentOnTop");
        QTest::addColumn<int>("currentRow");
        QTest::addColumn<QStringList>("expected");
        QTest::newRow("normal-middle") << false << 1 << QStringList({"C", "D", "A", "B"});
        QTest::newRow("normal-wrap") << false << 3 << QStringList({"A", "B", "C", "D"});
        QTest::newRow("pinned-middle") << true << 1 << QStringList({"A", "C", "D", "B"});
        QTest::newRow("pinned-last") << true << 3 << QStringList({"A", "B", "C", "D"});
        QTest::newRow("pinned-first") << true << 0 << QStringList({"B", "C", "D", "A"});
    }

    void playbackOrderMatchesDisplayAcrossSongCompletion()
    {
        QFETCH(bool, keepCurrentOnTop);
        QFETCH(int, currentRow);
        QFETCH(QStringList, expected);
        Settings settings;
        settings.setRotationAltSortOrder(keepCurrentOnTop);
        QList<okj::RotationSinger> records;
        for (int i = 0; i < 4; ++i) {
            okj::RotationSinger singer(10 + i, QString(QChar('A' + i)), i, false, QDateTime::currentDateTime());
            singer.cachedNextSongPath = QString("/test/%1.mp4").arg(i);
            singer.cachedNextSongArtist = "Artist";
            singer.cachedNextSongTitle = singer.name + " song";
            records.append(singer);
        }
        TableModelRotation model;
        model.onRotationLoaded(records);
        model.setCurrentSinger(records[currentRow].id);
        RotationDisplay display(model);
        QCOMPARE(display.singerNames(), expected);
        display.setCurrentSinger(records[currentRow].id, records[currentRow].name);
        auto duringPlayback = expected;
        duringPlayback.removeLast();
        QCOMPARE(display.singerNames(), duringPlayback);
        // Moving the active singer to the top must not change the announced order.
        if (keepCurrentOnTop)
            model.singerMove(currentRow, 0);
        QCOMPARE(model.upcomingSingerNames(20, false), expected);
        QCOMPARE(model.nextSinger().name, expected.first());
        QTRY_COMPARE(display.singerNames(), duringPlayback);
        const auto announcedSong = model.nextSinger().nextSongPath();
        // The stop handler moves the completed singer to the bottom, then clears
        // the active singer before choosing the countdown and playback target.
        if (keepCurrentOnTop) {
            model.singerMove(model.getSinger(model.currentSinger()).position, 3);
            model.setCurrentSinger(-1);
        }
        display.setCurrentSinger(-1, {});
        QCOMPARE(model.upcomingSingerNames(20, false), expected);
        QCOMPARE(model.nextSinger().name, expected.first());
        QCOMPARE(model.nextSinger().nextSongPath(), announcedSong);
        QTRY_COMPARE(display.singerNames(), expected);
        // An edit during the countdown must affect the display and playback's
        // shared choice together, while preserving stable singer/song identity.
        model.singerDelete(model.nextSinger().id);
        expected.removeFirst();
        QCOMPARE(model.nextSinger().name, expected.first());
        QTRY_COMPARE(display.singerNames(), expected);
    }

    void emptyQueuesAndReordersUseTheSameFilteredOrder()
    {
        Settings settings;
        settings.setRotationAltSortOrder(true);
        auto records = singers();
        TableModelRotation model;
        QVERIFY(!model.nextSinger().isValid());
        model.onRotationLoaded(records);
        model.setCurrentSinger(105); // Morgan, originally in the middle.
        model.singerMove(2, 0);
        RotationDisplay display(model);
        QCOMPARE(model.nextSinger().name, QString("Alex"));
        QCOMPARE(display.singerNames(), QStringList({"Alex", "Chris", "Drew", "Morgan"}));
        // Showing empty singers is an audience option; playback skips them.
        settings.setRotationDisplayShowEmptySingers(true);
        display.applySettings();
        QCOMPARE(display.singerNames(), QStringList({"Alex", "Jamie", "Taylor", "Chris", "Drew"}));
        QCOMPARE(model.nextSinger().name, QString("Alex"));
        model.singerMove(model.getSinger(16).position, 1);
        QCOMPARE(model.nextSinger().id, 16); // A host reorder takes effect immediately.
        settings.setRotationDisplayShowEmptySingers(false);
        display.applySettings();
        QCOMPARE(display.singerNames().first(), model.nextSinger().name);
        // No other singer has a song: the current singer can take another turn.
        records = {model.getSinger(105)};
        records.first().position = 0;
        model.onRotationLoaded(records);
        QCOMPARE(model.nextSinger().id, 105);
        QTRY_COMPARE(display.singerNames(), QStringList({"Morgan"}));
        display.setCurrentSinger(105, "Morgan");
        model.setNightEndTime(QDateTime::currentDateTime().addSecs(60));
        QVERIFY(display.singerNames().isEmpty());
        QCOMPARE(display.accessibleDescription(), QString("Now singing: Morgan. Waiting for singers"));
        model.setNightEndTime({});
        display.setCurrentSinger(-1, {});
        QCOMPARE(display.singerNames(), QStringList({"Morgan"}));
        records.first().cachedNextSongPath.clear();
        model.onRotationLoaded(records);
        QVERIFY(!model.nextSinger().isValid());
        QTRY_VERIFY(display.singerNames().isEmpty());
        // Removing the active singer starts at the remaining top.
        model.onRotationLoaded({singers().first()});
        QCOMPARE(model.nextSinger().id, 71);
        model.onRotationLoaded({});
        QVERIFY(!model.nextSinger().isValid());
    }

    void liveChangesAndSettingsUpdateTheWindow()
    {
        TableModelRotation model;
        model.onRotationLoaded(singers());
        RotationDisplay display(model);
        display.setDisplayVisible(true);
        QCOMPARE(display.singerNames(), QStringList({"Alex", "Morgan", "Chris", "Drew"}));
        model.setCurrentSinger(105);
        QTRY_COMPARE(display.singerNames(), QStringList({"Chris", "Drew", "Alex", "Morgan"}));
        Settings settings;
        settings.setRotationDisplaySingerCount(3);
        display.applySettings();
        QCOMPARE(display.singerNames(), QStringList({"Chris", "Drew", "Alex"}));
        settings.setRotationDisplayShowEmptySingers(true);
        display.applySettings();
        QCOMPARE(display.singerNames(), QStringList({"Taylor", "Chris", "Drew"}));
        auto records = singers();
        records[3].name = "Taylor & friends";
        model.onRotationLoaded(records);
        QTRY_COMPARE(display.singerNames().first(), QString("Taylor & friends"));
        settings.setRotationDisplayShowEmptySingers(false);
        records[4].cachedNextSongPath.clear(); // Last unplayed song was consumed/removed.
        model.onRotationLoaded(records);
        QTRY_COMPARE(display.singerNames(), QStringList({"Drew", "Alex", "Morgan"}));
        settings.setRotationDisplayShowEmptySingers(true);
        settings.setRotationDisplaySingerCount(5);
        display.applySettings();
        display.resize(640, 720);
        QTest::qWait(10);
        if (const auto path = qEnvironmentVariable("OPENKJ_ROTATION_PREVIEW"); !path.isEmpty())
            QVERIFY(display.grab().save(path));
        // Exercise short/wide windows, large fonts, long names, and maximum rows.
        records[0].name = QString(200, QLatin1Char('W'));
        model.onRotationLoaded(records);
        settings.setRotationDisplaySingerCount(20);
        settings.setRotationDisplayShowHeading(false);
        display.applySettings();
        for (const auto size : {QSize(320, 240), QSize(1200, 360), QSize(600, 1000)}) {
            display.resize(size);
            QVERIFY(!display.grab().isNull());
        }
        model.onRotationLoaded({});
        QTRY_VERIFY(display.singerNames().isEmpty());
        QCOMPARE(display.accessibleDescription(), QString("Waiting for singers"));
    }

    void nameNotesOnlyAffectAudienceNames()
    {
        auto records = singers();
        records[0].name = "Austin (Wendy)";
        records[2].name = "Austin (Sue)";
        records[4].name = QString::fromUtf8("Zoë (family (Wendy)) Smith (regular)");
        records[5].name = QString::fromUtf8("René (family");
        TableModelRotation model;
        model.onRotationLoaded(records);
        model.setCurrentSinger(71);
        const auto originalNames = model.upcomingSingerNames(5, false);
        RotationDisplay display(model);
        display.setCurrentSinger(71, records[0].name);
        QCOMPARE(display.currentSingerName(), records[0].name);
        const auto otherSingers = originalNames.mid(0, originalNames.size() - 1);
        QCOMPARE(display.singerNames(), otherSingers);
        Settings settings;
        settings.setRotationDisplayHideNameNotes(true);
        display.applySettings();
        QVERIFY(Settings().rotationDisplayHideNameNotes());
        QCOMPARE(display.currentSingerName(), QString("Austin"));
        // The upcoming Austin is a different singer from the one performing.
        QCOMPARE(display.singerNames(), QStringList({"Austin", QString::fromUtf8("Zoë Smith"),
                                                     QString::fromUtf8("René")}));
        QVERIFY(!display.accessibleDescription().contains("Wendy"));
        QVERIFY(!display.accessibleDescription().contains("Sue"));
        QCOMPARE(model.upcomingSingerNames(5, false), originalNames);
        QCOMPARE(model.getSinger(71).name, records[0].name);
        display.setCurrentSinger(71, "(Wendy)");
        QVERIFY(display.currentSingerName().isEmpty());
        QVERIFY(!display.accessibleDescription().contains("Wendy"));
        display.setCurrentSinger(71, records[0].name);
        settings.setRotationDisplayHideNameNotes(false);
        display.applySettings();
        // Toggling off restores the full names in both areas.
        QCOMPARE(display.currentSingerName(), records[0].name);
        QCOMPARE(display.singerNames(), otherSingers);
        display.setCurrentSinger(-1, {});
        QVERIFY(display.currentSingerName().isEmpty());
        QCOMPARE(display.singerNames(), originalNames);
    }

    void accentColourUpdatesCurrentSingerAndFirstNumber()
    {
        Settings settings;
        auto *storage = settings.findChild<QSettings *>();
        const QString key = "rotationDisplay/accentColor";
        const auto saved = storage->value(key);
        const auto restore = qScopeGuard([&] {
            if (saved.isValid())
                storage->setValue(key, saved);
            else
                storage->remove(key);
            settings.sync();
        });
        storage->remove(key);
        const QColor original("#57d9b2");
        const QColor custom("#e87839");
        QCOMPARE(settings.rotationDisplayAccentColor(), original);

        TableModelRotation model;
        model.onRotationLoaded(singers());
        RotationDisplay display(model);
        display.resize(640, 720);
        display.setDisplayVisible(true);
        const auto countColour = [](const QImage &image, QColor colour) {
            int count = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    count += image.pixel(x, y) == colour.rgb();
            return count;
        };
        QVERIFY(countColour(display.grab().toImage(), original) > 0);
        display.setCurrentSinger(71, "Alex");
        const auto before = display.grab().toImage();

        settings.setRotationDisplayAccentColor(custom);
        settings.sync();
        QCOMPARE(Settings().rotationDisplayAccentColor(), custom);
        display.applySettings();
        const auto after = display.grab().toImage();
        QCOMPARE(countColour(after, original), 0);
        QCOMPARE(countColour(after, settings.rotationDisplayTextColor()),
                 countColour(before, settings.rotationDisplayTextColor()));
        const int withCurrentSinger = countColour(after, custom);
        display.setCurrentSinger(-1, {});
        const int firstNumberOnly = countColour(display.grab().toImage(), custom);
        QVERIFY(firstNumberOnly > 0);
        QVERIFY(withCurrentSinger > firstNumberOnly);
    }

    void backgroundImageFillsWindowAndShowsAroundFrames()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("rotation background.png");
        QImage source(300, 100, QImage::Format_RGB32);
        source.fill(Qt::green);
        QPainter painter(&source);
        painter.fillRect(QRect(0, 0, 100, 100), Qt::red);
        painter.fillRect(QRect(200, 0, 100, 100), Qt::blue);
        painter.end();
        QVERIFY(source.save(path));

        Settings settings;
        TableModelRotation model;
        RotationDisplay display(model);
        display.setDisplayVisible(true);
        display.resize(360, 600);
        const auto colourAt = [&display](QPoint point) {
            const auto pixmap = display.grab();
            return pixmap.toImage().pixelColor(point * pixmap.devicePixelRatio());
        };
        QCOMPARE(colourAt({0, 0}), settings.rotationDisplayBackgroundColor());

        settings.setRotationDisplayBackgroundImage(path);
        settings.sync();
        QCOMPARE(Settings().rotationDisplayBackgroundImage(), path);
        display.applySettings();
        QCOMPARE(colourAt({0, 0}), QColor(Qt::green));
        QCOMPARE(colourAt(display.rect().bottomRight()), QColor(Qt::green));

        display.resize(900, 300);
        QCOMPARE(colourAt({0, 0}), QColor(Qt::red));
        QCOMPARE(colourAt(display.rect().bottomRight()), QColor(Qt::blue));
        settings.setRotationDisplayVideoEnabled(true);
        display.applySettings();
        auto *video = display.videoDisplay();
        const QPoint videoSample(video->x() + video->width() / 4, video->geometry().center().y());
        const QPoint paddingSample(video->x() + 2, videoSample.y());
        const QPoint frameCenter = video->geometry().center();
        const auto defaultLogo = display.grab().toImage();
        const auto logoArea = video->geometry();
        bool logoVisible = false;
        for (int y = logoArea.top(); y <= logoArea.bottom() && !logoVisible; ++y)
            for (int x = logoArea.left(); x <= logoArea.right() && !logoVisible; ++x)
                logoVisible = defaultLogo.pixelColor(QPoint(x, y) * defaultLogo.devicePixelRatio()) == QColor(Qt::white);
        QVERIFY(logoVisible);
        const auto idlePath = directory.filePath("idle logo.png");
        QImage logo(100, 100, QImage::Format_RGB32);
        logo.fill(Qt::magenta);
        QVERIFY(logo.save(idlePath));
        settings.setRotationDisplayIdleImage(idlePath);
        settings.sync();
        QCOMPARE(Settings().rotationDisplayIdleImage(), idlePath);
        display.applySettings();
        QCOMPARE(colourAt(frameCenter), QColor(Qt::magenta));
        QCOMPARE(colourAt(paddingSample), QColor(Qt::red));
        settings.setRotationDisplayBackgroundDimming(50);
        settings.sync();
        QCOMPARE(Settings().rotationDisplayBackgroundDimming(), 50);
        display.applySettings();
        QCOMPARE(colourAt({0, 0}), QColor(127, 0, 0));
        QCOMPARE(colourAt(frameCenter), QColor(Qt::magenta));
        settings.setRotationDisplayBackgroundDimming(100);
        display.applySettings();
        QCOMPARE(colourAt({0, 0}), QColor(Qt::black));
        settings.setRotationDisplayBackgroundDimming(0);
        display.applySettings();
        QImage frame(600, 300, QImage::Format_RGB32);
        frame.fill(Qt::yellow);
        video->updateFrame(frame);
        QCOMPARE(colourAt(videoSample), QColor(Qt::yellow));
        QCOMPARE(colourAt(paddingSample), QColor(Qt::red));

        QImage cdgFrame(300, 216, QImage::Format_RGB32);
        cdgFrame.fill(Qt::yellow);
        video->updateFrame(cdgFrame);
        QCOMPARE(colourAt(frameCenter), QColor(Qt::yellow));
        QCOMPARE(colourAt(paddingSample), QColor(Qt::red));
        video->clearFrame();
        QCOMPARE(colourAt(frameCenter), QColor(Qt::magenta));
        settings.setRotationDisplayIdleImage({});
        display.applySettings();
        QCOMPARE(display.grab().toImage(), defaultLogo);

        settings.setRotationDisplayBackgroundImage(directory.filePath("missing.png"));
        display.applySettings();
        QCOMPARE(colourAt({0, 0}), settings.rotationDisplayBackgroundColor());
        settings.setRotationDisplayBackgroundImage({});
        display.applySettings();
        QVERIFY(Settings().rotationDisplayBackgroundImage().isEmpty());
        QCOMPARE(colourAt({0, 0}), settings.rotationDisplayBackgroundColor());
        video->updateFrame(cdgFrame);
        QCOMPARE(colourAt(frameCenter), QColor(Qt::yellow));
        QCOMPARE(colourAt(paddingSample), settings.rotationDisplayBackgroundColor());
    }

    void idleLogoSizeAndShadowUpdateInTheLyricsPane()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("transparent logo.png");
        QImage logo(80, 80, QImage::Format_ARGB32_Premultiplied);
        logo.fill(Qt::transparent);
        QPainter painter(&logo);
        painter.fillRect(20, 20, 40, 40, Qt::magenta);
        painter.end();
        QVERIFY(logo.save(path));

        Settings settings;
        settings.setRotationDisplayVideoEnabled(true);
        settings.setRotationDisplayBackgroundColor(Qt::white);
        settings.setRotationDisplayIdleImage(path);
        TableModelRotation model;
        RotationDisplay display(model);
        display.setDisplayVisible(true);
        display.resize(900, 450);
        auto *video = display.videoDisplay();
        const auto center = video->geometry().center();
        const int side = qMin(video->width(), video->height());
        QVERIFY(side > 80);
        const auto outerSample = center + QPoint(side / 6, 0);
        const auto shadowSample = center + QPoint(0, side / 8 + 2);
        const auto colourAt = [&display](QPoint point) {
            const auto pixmap = display.grab();
            return pixmap.toImage().pixelColor(point * pixmap.devicePixelRatio());
        };
        QCOMPARE(colourAt(outerSample), QColor(Qt::magenta));

        settings.setRotationDisplayIdleLogoSize(50);
        settings.sync();
        QCOMPARE(Settings().rotationDisplayIdleLogoSize(), 50);
        display.applySettings();
        QCOMPARE(colourAt(center), QColor(Qt::magenta));
        QCOMPARE(colourAt(outerSample), QColor(Qt::white));
        QCOMPARE(colourAt(shadowSample), QColor(Qt::white));

        settings.setRotationDisplayIdleLogoShadow(true);
        settings.sync();
        QVERIFY(Settings().rotationDisplayIdleLogoShadow());
        display.applySettings();
        QCOMPARE(colourAt(center), QColor(Qt::magenta));
        const auto shade = colourAt(shadowSample);
        QCOMPARE(shade.red(), shade.green());
        QCOMPARE(shade.green(), shade.blue());
        QVERIFY(shade.red() < 255);

        QImage frame(300, 216, QImage::Format_RGB32);
        frame.fill(Qt::yellow);
        video->updateFrame(frame);
        QCOMPARE(colourAt(center), QColor(Qt::yellow));
        video->clearFrame();
        QCOMPARE(colourAt(center), QColor(Qt::magenta));
        QCOMPARE(colourAt(shadowSample), shade);
    }

    void singerRowsHaveAHeightLimitAndFitFullRotations()
    {
        Settings settings;
        settings.setRotationDisplaySingerCount(20);
        TableModelRotation model;
        auto rotation = singers().mid(0, 1);
        model.onRotationLoaded(rotation);
        RotationDisplay display(model);
        display.resize(640, 720);
        display.setDisplayVisible(true);
        const auto cardHeights = [&] {
            const auto image = display.grab().toImage();
            const auto background = settings.rotationDisplayBackgroundColor();
            QList<qreal> heights;
            int run = 0;
            for (int y = 0; y < image.height(); ++y) {
                if (image.pixelColor(image.width() / 2, y) != background) {
                    ++run;
                } else {
                    if (run > 4 * image.devicePixelRatio())
                        heights.append(run / image.devicePixelRatio());
                    run = 0;
                }
            }
            return heights;
        };
        const auto single = cardHeights();
        QCOMPARE(single.size(), 1);
        QVERIFY(single.first() <= 96);

        for (int i = 1; i < 20; ++i) {
            auto singer = rotation.first();
            singer.id += i;
            singer.position = i;
            rotation.append(singer);
        }
        model.onRotationLoaded(rotation);
        QTRY_COMPARE(display.singerNames().size(), 20);
        const auto full = cardHeights();
        QCOMPARE(full.size(), 20);
        QVERIFY(full.first() < single.first());
        const auto restoreOpacity = qScopeGuard([&settings, opacity = settings.rotationDisplayRowOpacity()] {
            settings.setRotationDisplayRowOpacity(opacity);
        });
        settings.setRotationDisplayRowOpacity(0);
        settings.sync();
        QCOMPARE(Settings().rotationDisplayRowOpacity(), 0);
        display.applySettings();
        QVERIFY(cardHeights().isEmpty());
        settings.setRotationDisplayRowOpacity(100);
        display.applySettings();
        QCOMPARE(cardHeights().size(), full.size());
    }

    void estimatesReflectSettingsAndMeasuredSongDuration()
    {
        Settings settings;
        settings.setEstimationSingerPad(10);
        settings.setEstimationEmptySongLength(120);
        auto records = singers().mid(0, 3);
        records[0].cachedNextSongDurationMs = 180000;
        records[2].cachedNextSongDurationMs = -2;
        TableModelRotation model;
        model.onRotationLoaded(records);
        model.setCurrentSinger(records[0].id);
        model.setCurRemainSecs(30);

        QCOMPARE(model.rotationDuration(), 320);
        QCOMPARE(model.positionWaitTime(2), 30);
        settings.setEstimationSkipEmptySingers(false);
        QCOMPARE(model.rotationDuration(), 450);
        QCOMPARE(model.positionWaitTime(2), 160);
        settings.setEstimationEmptySongLength(150);
        settings.setEstimationSingerPad(20);
        QCOMPARE(model.rotationDuration(), 540);
        QCOMPARE(model.positionWaitTime(2), 200);

        records[2].cachedNextSongDurationMs = 200000;
        model.onRotationLoaded(records);
        QCOMPARE(model.rotationDuration(), 590);
    }

    void summaryCountsTheFullRotationAndStaysBelowVideo()
    {
        auto records = singers();
        records[0].cachedNextSongDurationMs = 305000;
        records[2].cachedNextSongDurationMs = 180000;
        TableModelRotation model;
        model.onRotationLoaded(records);

        Settings settings;
        settings.setRotationDisplaySingerCount(2);
        settings.setRotationDisplayVideoEnabled(true);
        settings.setRotationDisplayVideoOnLeft(false);
        RotationDisplay display(model);
        display.resize(900, 500);
        display.show();
        auto *summary = display.findChild<QLabel *>("rotationSummary");
        QVERIFY(summary);
        QVERIFY(summary->isHidden());

        settings.setRotationDisplayShowSummary(true);
        display.applySettings();
        QVERIFY(Settings().rotationDisplayShowSummary());
        QVERIFY(summary->isVisible());
        QCOMPARE(display.singerNames().size(), 2);
        QCOMPARE(summary->text(), QString("Singers: 6  |  Est. rotation: 9 min"));
        QVERIFY(summary->geometry().top() > display.videoDisplay()->geometry().bottom());
        QVERIFY(summary->geometry().right() == display.videoDisplay()->geometry().right());

        records.removeLast();
        records[2].cachedNextSongDurationMs = 0;
        model.onRotationLoaded(records);
        QTRY_COMPARE(summary->text(), QString("Singers: 5  |  Est. rotation: 6 min"));

        settings.setRotationDisplayShowSummary(false);
        display.applySettings();
        QVERIFY(summary->isHidden());
    }

    void videoPanelCanSwapSidesAndRetainPausedFrames()
    {
        TableModelRotation model;
        model.onRotationLoaded(singers());
        RotationDisplay display(model);
        display.resize(1100, 650);
        display.setDisplayVisible(true);
        auto *video = display.videoDisplay();
        QVERIFY(video->isHidden());
        Settings settings;
        settings.setRotationDisplayVideoEnabled(true);
        display.applySettings();
        QTRY_VERIFY(video->isVisible());
        QVERIFY(video->geometry().center().x() < display.width() / 2);
        QVERIFY(display.rect().contains(video->geometry()));
        const qreal margin = qBound(12.0, display.width() * 0.055, 64.0);
        const qreal panelWidth = display.width() - 2 * margin - margin * 0.75;
        QVERIFY(qAbs(video->width() - 0.7 * panelWidth) <= 2);
        QVERIFY(video->testAttribute(Qt::WA_TransparentForMouseEvents));
        QImage frame(300, 216, QImage::Format_RGB888);
        frame.fill(Qt::green);
        video->updateFrame(frame);
        const auto frameColour = [video] {
            const auto image = video->grab().toImage();
            return image.pixelColor(image.width() / 2, image.height() / 2);
        };
        QCOMPARE(frameColour(), QColor(Qt::green));
        const auto names = display.singerNames();
        settings.setRotationDisplayVideoOnLeft(false);
        display.applySettings();
        QVERIFY(video->geometry().center().x() > display.width() / 2);
        QVERIFY(qAbs(video->width() - 0.7 * panelWidth) <= 2);
        QCOMPARE(display.singerNames(), names);
        QCOMPARE(frameColour(), QColor(Qt::green));
        settings.setRotationDisplayVideoEnabled(false);
        display.applySettings();
        QVERIFY(video->isHidden());
        // A registered hidden view still retains frames, including a paused image.
        frame.fill(Qt::red);
        video->updateFrame(frame);
        settings.setRotationDisplayVideoEnabled(true);
        display.applySettings();
        QCOMPARE(frameColour(), QColor(Qt::red));
        QVERIFY(Settings().rotationDisplayVideoEnabled());
        QVERIFY(!Settings().rotationDisplayVideoOnLeft());
        RotationDisplay restored(model);
        restored.setDisplayVisible(true);
        QVERIFY(restored.videoDisplay()->geometry().center().x() > restored.width() / 2);
        restored.close();
        if (const auto path = qEnvironmentVariable("OPENKJ_ROTATION_VIDEO_PREVIEW"); !path.isEmpty()) {
            QImage preview(600, 432, QImage::Format_RGB888);
            preview.fill(QColor("#131c2c"));
            QPainter painter(&preview);
            painter.setPen(QColor("#57d9b2"));
            painter.setFont(QFont("Arial", 30, QFont::Bold));
            painter.drawText(preview.rect().adjusted(0, 50, 0, -180), Qt::AlignCenter, "CDG PREVIEW");
            painter.setPen(Qt::white);
            painter.setFont(QFont("Arial", 25));
            painter.drawText(preview.rect().adjusted(0, 180, 0, -50), Qt::AlignCenter, "Current lyric line");
            painter.end();
            video->updateFrame(preview);
            QVERIFY(display.grab().save(path));
        }
        video->clearFrame();
        QVERIFY(!video->hasActiveVideo());
        for (const auto size : {QSize(320, 240), QSize(1200, 360), QSize(600, 1000)}) {
            display.resize(size);
            QVERIFY(display.rect().contains(video->geometry()));
            QVERIFY(!display.grab().isNull());
        }
    }

    void tickerShowsTheFullRotationAndCentersTheVideo()
    {
        auto records = singers();
        records[4].paused = true;
        QStringList expected{"Drew"};
        for (int index = 0; index < 21; ++index) {
            const auto name = QString("Singer %1").arg(index + 1);
            okj::RotationSinger singer(200 + index, name, static_cast<int>(records.size()), false,
                                        QDateTime::currentDateTime());
            singer.cachedNextSongPath = QString("/test/extra-%1.zip").arg(index);
            records.append(singer);
            expected.append(name);
        }
        expected.append(QStringList{"Alex", "Morgan"});

        TableModelRotation model;
        model.onRotationLoaded(records);
        model.setCurrentSinger(105);
        Settings settings;
        settings.setRotationDisplaySingerCount(2);
        settings.setRotationDisplayVideoEnabled(true);
        settings.setRotationDisplayVideoOnLeft(false);
        settings.setRotationDisplayShowSummary(true);
        RotationDisplay display(model);
        display.resize(1100, 650);
        display.show();
        display.setCurrentSinger(105, "Morgan");
        QCOMPARE(display.singerNames(), QStringList({"Drew", "Singer 1"}));
        auto *video = display.videoDisplay();
        QVERIFY(video->geometry().center().x() > display.width() / 2);

        settings.setRotationDisplayTicker(true);
        display.applySettings();
        QVERIFY(Settings().rotationDisplayTicker());
        QCOMPARE(display.singerNames(), expected.mid(0, expected.size() - 1));
        QCOMPARE(display.currentSingerName(), QString("Morgan"));
        RotationDisplay restored(model);
        QCOMPARE(restored.singerNames(), expected);

        auto *summary = display.findChild<QLabel *>("rotationSummary");
        QVERIFY(summary && summary->isVisible());
        for (const auto size : {QSize(1100, 650), QSize(320, 240)}) {
            display.resize(size);
            const auto area = video->geometry();
            QVERIFY(!area.isEmpty());
            QVERIFY(display.rect().contains(area));
            QVERIFY(qAbs(area.center().x() - display.rect().center().x()) <= 1);
            QVERIFY(area.left() > 0 && area.right() < display.width() - 1);
            QVERIFY(summary->geometry().top() > area.bottom());
        }

        settings.setRotationDisplayShowEmptySingers(true);
        display.applySettings();
        expected.removeLast(); // Morgan is still performing.
        expected.prepend("Taylor");
        expected.append("Jamie");
        QCOMPARE(display.singerNames(), expected);

        settings.setRotationDisplayTicker(false);
        display.applySettings();
        QCOMPARE(display.singerNames(), QStringList({"Taylor", "Drew"}));
        QVERIFY(video->geometry().center().x() > display.width() / 2);
    }

    void tickerRepeatsAndMovesWithOneSinger()
    {
        TableModelRotation model;
        model.onRotationLoaded(singers().mid(0, 1));
        Settings settings;
        settings.setRotationDisplayTicker(true);
        settings.setRotationDisplayVideoEnabled(true);
        settings.setRotationDisplayShowSummary(true);
        settings.setRotationDisplayShowHeading(false);
        const auto restoreOpacity = qScopeGuard([&settings, opacity = settings.rotationDisplayRowOpacity()] {
            settings.setRotationDisplayRowOpacity(opacity);
        });
        settings.setRotationDisplayRowOpacity(60);
        RotationDisplay display(model);
        display.resize(1100, 650);
        display.show();
        QCOMPARE(display.singerNames(), QStringList({"Alex"}));
        auto *summary = display.findChild<QLabel *>("rotationSummary");
        QVERIFY(summary && summary->isVisible());
        const int top = display.videoDisplay()->geometry().bottom() + 1;
        const QRect strip(0, top, display.width(), summary->geometry().top() - top);
        QVERIFY(!strip.isEmpty());
        const auto grabStrip = [&] { return display.grab(strip).toImage(); };
        const auto first = grabStrip();
        QVERIFY(!first.isNull());

        // A single name must repeat across the strip from the first frame.
        const auto background = settings.rotationDisplayBackgroundColor();
        bool repeated = false;
        for (int y = 0; y < first.height() && !repeated; ++y) {
            int cards = 0;
            int run = 0;
            for (int x = 0; x < first.width(); ++x) {
                if (first.pixelColor(x, y) != background) {
                    ++run;
                } else {
                    if (run > 20 * first.devicePixelRatio())
                        ++cards;
                    run = 0;
                }
            }
            repeated = cards >= 3;
        }
        QVERIFY(repeated);
        QTRY_VERIFY_WITH_TIMEOUT(grabStrip() != first, 1500);
    }

    void tickerLabelAppearsOnceAfterTheLastSinger()
    {
        if (QGuiApplication::platformName() == QStringLiteral("cocoa"))
            QSKIP("This test positions the Qt animation used by the offscreen backend.");

        Settings settings;
        settings.setRotationDisplayTicker(true);
        TableModelRotation model;
        model.onRotationLoaded(timedSingers().mid(0, 2));
        RotationDisplay display(model);
        display.resize(1100, 650);
        display.show();
        auto *ticker = display.findChild<QWidget *>("rotationTickerStrip");
        auto *animation = display.findChild<QVariantAnimation *>("rotationTickerAnimation");
        QVERIFY(ticker && animation && ticker->isVisible());
        QCOMPARE(animation->state(), QAbstractAnimation::Running);
        animation->pause();
        const auto firstFrame = [&] {
            animation->setCurrentTime(0);
            return display.grab(ticker->geometry()).toImage();
        };
        const auto withoutLabel = firstFrame();
        const int originalDuration = animation->duration();

        settings.setRotationDisplayTickerLabel("  KJ  ");
        settings.sync();
        QCOMPARE(Settings().rotationDisplayTickerLabel(), QString("KJ"));
        display.applySettings();
        QCOMPARE(display.singerNames(), (QStringList{"A", "B"}));
        QCOMPARE(display.accessibleDescription(), QString("Up next: A, B. Ticker label: KJ"));
        const auto withLabel = firstFrame();
        // The two short names and the short label each fit the minimum card width.
        QVERIFY(qAbs(2 * animation->duration() - 3 * originalDuration) <= 3);
        const QRect singerCards(0, 0, qFloor(4 * ticker->height() * withLabel.devicePixelRatio()), withLabel.height());
        QCOMPARE(withLabel.copy(singerCards), withoutLabel.copy(singerCards));
        QVERIFY(withLabel != withoutLabel);

        settings.setRotationDisplayTicker(false);
        display.applySettings();
        QVERIFY(ticker->isHidden());
        QCOMPARE(display.accessibleDescription(), QString("Up next: A, B"));
        settings.setRotationDisplayTicker(true);
        display.applySettings();
        QCOMPARE(display.accessibleDescription(), QString("Up next: A, B. Ticker label: KJ"));
        animation->pause();

        settings.setRotationDisplayTickerLabel("   ");
        display.applySettings();
        QCOMPARE(animation->duration(), originalDuration);
        QCOMPARE(firstFrame(), withoutLabel);
        settings.setRotationDisplayTickerLabel("KJ");
        display.applySettings();
        model.onRotationLoaded({});
        QTRY_COMPARE(display.accessibleDescription(), QString("Waiting for singers"));
        QCOMPARE(animation->state(), QAbstractAnimation::Stopped);
    }

    void sharedBackgroundPlayback()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("background.mp4");
        QWidget singer, rotation;
        singer.resize(640, 360);
        rotation.resize(320, 240);
        BackgroundVideoOutput first(&singer), second(&rotation);
        first.setSource(path, BackgroundVideoOutput::Loading::Preload);
        second.setSource(path);
        second.setDimming(Qt::black, 128);
        QPointer<QMediaPlayer> player = first.player();
        QVERIFY(player);
        QCOMPARE(second.player(), player.data());
        first.setActive(true);
        second.setActive(true);
        QTRY_COMPARE(player->source(), QUrl::fromLocalFile(path));

        QSignalSpy singerFrames(&first, &BackgroundVideoOutput::frameReady);
        QSignalSpy rotationFrames(&second, &BackgroundVideoOutput::frameReady);
        const auto send = [&](QColor color) {
            QImage frame(160, 90, QImage::Format_RGB32);
            frame.fill(color);
            player->videoSink()->setVideoFrame(QVideoFrame(frame));
        };
        send(Qt::red);
        QTRY_COMPARE(singerFrames.size(), 1);
        QTRY_COMPARE(rotationFrames.size(), 1);
        const auto original = singerFrames.takeFirst().first().value<QImage>();
        const auto dimmed = rotationFrames.takeFirst().first().value<QImage>();
        QCOMPARE(original.deviceIndependentSize(), QSizeF(singer.size()));
        QCOMPARE(dimmed.deviceIndependentSize(), QSizeF(rotation.size()));
        QCOMPARE(original.pixelColor(0, 0), QColor(Qt::red));
        QCOMPARE(dimmed.pixelColor(0, 0), QColor(127, 0, 0));

        // Detach with an image in flight. Only the remaining display may publish it.
        send(Qt::green);
        first.setSource(directory.filePath("different.mp4"));
        first.setActive(true);
        QVERIFY(first.player() != player);
        QTRY_COMPARE(rotationFrames.size(), 1);
        QCOMPARE(singerFrames.size(), 0);
        QPointer<QMediaPlayer> other = first.player();
        first.setSource(path);
        QVERIFY(other.isNull());
        QCOMPARE(first.player(), player.data());
        first.setActive(true);
        second.setActive(false);
        send(Qt::blue);
        QTRY_COMPARE(singerFrames.size(), 1);
        QCOMPARE(singerFrames.first().first().value<QImage>().pixelColor(0, 0), QColor(Qt::blue));
        QCOMPARE(rotationFrames.size(), 1);
        second.setSource({});
        QVERIFY(player);
        first.setSource({});
        QVERIFY(player.isNull());
    }

    void videoBackgroundFramesDoNotAdvanceTheTicker()
    {
        if (QGuiApplication::platformName() == QStringLiteral("cocoa"))
            QSKIP("This test pauses the Qt animation used by the offscreen backend.");
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        Settings settings;
        settings.setRotationDisplayTicker(true);
        settings.setRotationDisplayBackgroundImage(directory.filePath("background.mp4"));
        TableModelRotation model;
        model.onRotationLoaded(singers().mid(0, 1));
        RotationDisplay display(model);
        display.resize(900, 500);
        display.show();

        auto *ticker = display.findChild<QWidget *>("rotationTickerStrip");
        auto *animation = display.findChild<QVariantAnimation *>("rotationTickerAnimation");
        auto *player = display.findChild<BackgroundVideoOutput *>()->player();
        QVERIFY(ticker && ticker->isVisible() && !ticker->geometry().isEmpty());
        QVERIFY(animation && player && player->videoSink());
        QTRY_COMPARE(player->source(), QUrl::fromLocalFile(settings.rotationDisplayBackgroundImage()));
        QTRY_COMPARE(animation->state(), QAbstractAnimation::Running);
        animation->pause();

        // Change the image above the strip while preserving its background pixels.
        QImage frame(display.size(), QImage::Format_RGB32);
        frame.fill(settings.rotationDisplayBackgroundColor());
        player->videoSink()->setVideoFrame(QVideoFrame(frame));
        const auto strip = ticker->geometry();
        const auto grabStrip = [&] { return display.grab(strip).toImage(); };
        QTRY_COMPARE(display.grab(QRect(0, 0, 1, 1)).toImage().pixelColor(0, 0),
                     settings.rotationDisplayBackgroundColor());
        const auto pausedStrip = grabStrip();
        QVERIFY(!pausedStrip.isNull());
        for (const auto color : {Qt::red, Qt::blue}) {
            QTest::qWait(25);
            QPainter painter(&frame);
            painter.fillRect(QRect(0, 0, frame.width(), strip.top() / 2), color);
            painter.end();
            player->videoSink()->setVideoFrame(QVideoFrame(frame));
            QTRY_COMPARE(display.grab(QRect(0, 0, 1, 1)).toImage().pixelColor(0, 0), QColor(color));
            QVERIFY(grabStrip() == pausedStrip);
        }

        animation->resume();
        QTRY_VERIFY_WITH_TIMEOUT(grabStrip() != pausedStrip, 1500);
    }

    void macTickerPresentsTheLatestBackgroundFrameAtRefresh()
    {
        if (QGuiApplication::platformName() != QStringLiteral("cocoa"))
            QSKIP("Requires native macOS display refresh callbacks.");
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        Settings settings;
        settings.setRotationDisplayTicker(true);
        settings.setRotationDisplayBackgroundImage(directory.filePath("background.mp4"));
        TableModelRotation model;
        model.onRotationLoaded(singers().mid(0, 1));
        RotationDisplay display(model);
        display.resize(900, 500);
        display.show();
        QVERIFY(QTest::qWaitForWindowExposed(&display));

        auto *player = display.findChild<BackgroundVideoOutput *>()->player();
        QVERIFY(player && player->videoSink());
        QTRY_COMPARE(player->source(), QUrl::fromLocalFile(settings.rotationDisplayBackgroundImage()));
        const auto backgroundPixel = [&] {
            return display.grab(QRect(0, 0, 1, 1)).toImage().pixelColor(0, 0);
        };
        const auto sendFrame = [&](Qt::GlobalColor color) {
            QImage frame(display.size(), QImage::Format_RGB32);
            frame.fill(color);
            player->videoSink()->setVideoFrame(QVideoFrame(frame));
        };
        sendFrame(Qt::red);
        sendFrame(Qt::blue);
        QCOMPARE(backgroundPixel(), settings.rotationDisplayBackgroundColor());
        QTRY_COMPARE(backgroundPixel(), QColor(Qt::blue));

        const auto source = player->source();
        display.hide();
        QCOMPARE(player->source(), source);
        display.show();
        QCOMPARE(backgroundPixel(), QColor(Qt::blue));
    }

    void closeFullscreenAndRestartPreserveIndependentState()
    {
        TableModelRotation model;
        model.onRotationLoaded(singers());
        Settings settings;
        RotationDisplay display(model);
        QSignalSpy visibility(&display, &RotationDisplay::visibilityChanged);
        display.setDisplayVisible(true);
        QTRY_VERIFY(display.isVisible());
        display.resize(520, 440);
        const auto windowedSize = display.size();
        display.showFullScreen(); // Also cover fullscreen initiated outside our own controls.
        QTRY_VERIFY(display.isFullScreen());
        QVERIFY(settings.rotationDisplayFullscreen());
        display.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&display));
        QTest::keyClick(&display, Qt::Key_Escape);
        QTRY_VERIFY(!display.isFullScreen());
        QCOMPARE(display.size(), windowedSize);
        QVERIFY(!settings.rotationDisplayFullscreen());
        display.close();
        QTRY_VERIFY(!display.isVisible());
        QVERIFY(!settings.rotationDisplayVisible());
        QVERIFY(visibility.size() >= 2);
        display.move(100000, 100000); // Simulate geometry saved on a missing display.
        display.setDisplayVisible(true);
        const auto screens = QGuiApplication::screens();
        QVERIFY(std::any_of(screens.cbegin(), screens.cend(),
                            [&display](QScreen *screen) {
            return screen->availableGeometry().intersects(display.frameGeometry());
        }));
        display.setFullscreen(true);
        display.saveForShutdown();
        QVERIFY(!display.isVisible());
        QVERIFY(settings.rotationDisplayVisible());
        QVERIFY(settings.rotationDisplayFullscreen());
        RotationDisplay reopened(model);
        reopened.setDisplayVisible(settings.rotationDisplayVisible());
        QTRY_VERIFY(reopened.isFullScreen());
        reopened.setFullscreen(false);
        QCOMPARE(reopened.size(), windowedSize);
        reopened.close();
        settings.setRotationDisplaySingerCount(500);
        QCOMPARE(Settings().rotationDisplaySingerCount(), 20);
        settings.setRotationDisplaySingerCount(-1);
        QCOMPARE(Settings().rotationDisplaySingerCount(), 1);
        settings.setRotationDisplayVisible(true);
        Settings::setSafeStartupMode(true);
        QVERIFY(!settings.rotationDisplayVisible());
        settings.setRotationDisplayVisible(false);
    }
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    spdlog::null_logger_mt("logger");
    RotationDisplayTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "rotation_display_test.moc"
