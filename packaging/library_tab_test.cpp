#include "databaseschema.h"
#include "librarytab.h"
#include "settings.h"

#include <QApplication>
#include <QCheckBox>
#include <QFile>
#include <QGroupBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <algorithm>
#include <memory>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/null_sink.h>

namespace {

const auto connectionName = QStringLiteral("library-tab-test");

QPushButton *button(QWidget *parent, const QString &text)
{
    for (auto *widget : parent->findChildren<QPushButton *>()) {
        if (widget->text() == text)
            return widget;
    }
    return nullptr;
}

QTableView *table(QWidget *parent, const QString &accessibleName)
{
    for (auto *view : parent->findChildren<QTableView *>()) {
        if (view->accessibleName() == accessibleName)
            return view;
    }
    return nullptr;
}

QByteArray fixtureAudio()
{
    // Two 8-bit samples, mono PCM at 8 kHz.
    return QByteArray::fromHex("524946462600000057415645666d74201000000001000100401f0000401f00000100080064617461020000008080");
}

}

class LibraryTabTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_directory;
    QSqlDatabase m_database;
    QString m_source;
    std::unique_ptr<Settings> m_settings;
    QVariantList m_savedCompanies;
    bool m_savedCompanySort{};

    bool writeMedia(const QString &filename, const QByteArray &bytes) const
    {
        QFile file(m_source + u'/' + filename);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
    }

    int excluded(int id) const
    {
        QSqlQuery query(m_database);
        query.prepare("SELECT healthExcluded FROM dbSongs WHERE songid = ?");
        query.addBindValue(id);
        return query.exec() && query.next() ? query.value(0).toInt() : -1;
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QLocale::setDefault(QLocale::c());
        spdlog::null_logger_mt("logger");
        QVERIFY(m_directory.isValid());
#ifdef Q_OS_LINUX
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_directory.filePath("settings"));
#endif
    }

    void init()
    {
        m_settings = std::make_unique<Settings>();
        m_savedCompanySort = m_settings->librarySortByCompany();
        m_savedCompanies = m_settings->libraryCompanies();
        m_settings->setLibraryCompanyPriority(false, {});

        m_source = m_directory.filePath(QString::fromLatin1(QTest::currentTestFunction()));
        m_database = QSqlDatabase::addDatabase("QSQLITE", connectionName);
        const auto error = okj::openAndMigrateDatabase(m_database, m_source + "/openkj.sqlite");
        QVERIFY2(error.isEmpty(), qPrintable(error));

        QSqlQuery source(m_database);
        QVERIFY(source.prepare("INSERT INTO sourceDirs (path) VALUES (?)"));
        source.addBindValue(m_source);
        QVERIFY2(source.exec(), qPrintable(source.lastError().text()));

        const QStringList names{"first", "copy", "different", "missing-audio"};
        const QStringList songIds{"SC101", "sc102", "CB103", "CB104"};
        auto differentAudio = fixtureAudio();
        differentAudio[44] = char(0x90);
        QVERIFY(writeMedia("first.wav", fixtureAudio()));
        QVERIFY(writeMedia("copy.wav", fixtureAudio()));
        QVERIFY(writeMedia("different.wav", differentAudio));

        QSqlQuery song(m_database);
        QVERIFY(song.prepare("INSERT INTO dbSongs (songid, artist, title, discid, path, filename) VALUES (?, ?, ?, ?, ?, ?)"));
        for (int index = 0; index < names.size(); ++index) {
            const auto filename = names[index] + ".cdg";
            QVERIFY(writeMedia(filename, QByteArray(96, '\0')));
            song.bindValue(0, index + 1);
            song.bindValue(1, index == 1 ? QStringLiteral("ada  group") : QStringLiteral("Ada Group"));
            song.bindValue(2, index == 3 ? QStringLiteral("Lonely Track") : QStringLiteral("Good Song"));
            song.bindValue(3, songIds[index]);
            song.bindValue(4, m_source + u'/' + filename);
            song.bindValue(5, filename);
            QVERIFY2(song.exec(), qPrintable(song.lastError().text()));
        }
    }

    void cleanup()
    {
        m_database.close();
        m_database = {};
        QSqlDatabase::removeDatabase(connectionName);
        m_settings->setLibraryCompanyPriority(m_savedCompanySort, m_savedCompanies);
        m_settings.reset();
    }

    void sectionsAndExactCopies()
    {
        LibraryTab tab(m_database, *m_settings);
        tab.resize(1120, 600);
        tab.show();
        auto *pages = tab.findChild<QTabWidget *>("libraryWorkTabs");
        auto *companies = tab.findChild<QGroupBox *>("libraryCompanyPriority");
        QVERIFY(pages && companies);
        QCOMPARE(pages->count(), 2);
        QCOMPARE(pages->tabText(0), QStringLiteral("Duplicates"));
        QCOMPARE(pages->tabText(1), QStringLiteral("Problem Files"));
        QCOMPARE(companies->title(), QStringLiteral("Company Priority"));
        auto *companySort = companies->findChild<QCheckBox *>();
        QVERIFY(companySort && companySort->isVisible());
        const auto tabsRight = pages->mapTo(&tab, QPoint(pages->width(), 0)).x();
        QVERIFY(companies->mapTo(&tab, QPoint()).x() >= tabsRight);
        pages->setCurrentIndex(1);
        QVERIFY(pages->widget(1)->isVisible());
        QVERIFY(companySort->isVisible());
        pages->setCurrentIndex(0);
        QVERIFY(pages->widget(0)->isVisible());
        QVERIFY(companySort->isVisible());

        auto *manage = button(&tab, "Manage Sources…");
        QVERIFY(manage);
        QSignalSpy sources(&tab, &LibraryTab::manageSourcesRequested);
        manage->click();
        QCOMPARE(sources.count(), 1);

        auto *duplicates = pages->widget(0);
        const auto labels = tab.findChildren<QLabel *>();
        auto *groups = table(duplicates, "Songs with multiple versions");
        auto *versions = table(duplicates, "Versions of the selected song");
        auto *verify = button(duplicates, "Verify Exact Copies");
        QVERIFY(groups && versions && verify);
        QCOMPARE(groups->model()->headerData(3, Qt::Horizontal).toString(), QStringLiteral("Repeat"));
        QCOMPARE(groups->model()->headerData(3, Qt::Horizontal, Qt::ToolTipRole).toString(),
                 QStringLiteral("Two or more versions share the same company prefix."));
        QCOMPARE(groups->horizontalHeader()->sectionResizeMode(3), QHeaderView::ResizeToContents);
        QVERIFY(!groups->horizontalHeader()->stretchLastSection());
        QTRY_COMPARE(groups->model()->rowCount(), 1);
        QVERIFY(std::any_of(labels.cbegin(), labels.cend(), [](const QLabel *label) {
            return label->text().startsWith(QStringLiteral("4 tracks in database"));
        }));
        QCOMPARE(groups->model()->index(0, 1).data().toString(), QStringLiteral("Good Song"));
        QCOMPARE(groups->model()->index(0, 2).data().toInt(), 3);
        QCOMPARE(groups->model()->index(0, 3).data().toString(), QStringLiteral("Yes"));
        groups->selectRow(0);
        QCOMPARE(versions->model()->rowCount(), 3);
        QVERIFY(verify->isEnabled());
        verify->click();
        QTRY_VERIFY(verify->isEnabled());
        QHash<QString, QString> results;
        for (int row = 0; row < versions->model()->rowCount(); ++row) {
            const auto songId = versions->model()->index(row, 0).data().toString();
            results.insert(songId, versions->model()->index(row, 2).data().toString());
        }
        QCOMPARE(results.value("SC101"), QStringLiteral("Copy set 1"));
        QCOMPARE(results.value("sc102"), QStringLiteral("Copy set 1"));
        QCOMPARE(results.value("CB103"), QStringLiteral("No exact match"));
    }

    void companyPriorityPersistsAcrossTabInstances()
    {
        LibraryTab tab(m_database, *m_settings);
        tab.show();
        auto *companiesPage = tab.findChild<QGroupBox *>("libraryCompanyPriority");
        QVERIFY(companiesPage && companiesPage->isVisible());
        auto *companies = companiesPage->findChild<QTreeWidget *>("libraryCompanyTree");
        auto *sort = companiesPage->findChild<QCheckBox *>();
        auto *moveUp = companiesPage->findChild<QPushButton *>("moveCompanyUp");
        QVERIFY(companies && sort && moveUp);
        QCOMPARE(companies->dragDropMode(), QAbstractItemView::InternalMove);
        QCOMPARE(companies->selectionMode(), QAbstractItemView::ExtendedSelection);
        QTRY_COMPARE(companies->topLevelItemCount(), 2);
        QCOMPARE(tab.companyPriority(), okj::CompanyPriority({{"CB"}, {"SC"}}));
        QVERIFY(!tab.companySortEnabled());

        QSignalSpy changed(&tab, &LibraryTab::companyPriorityChanged);
        companies->setCurrentItem(companies->topLevelItem(1));
        QVERIFY(moveUp->isEnabled());
        moveUp->click();
        sort->click();
        QCOMPARE(changed.count(), 2);
        const okj::CompanyPriority expected{{"SC"}, {"CB"}};
        QCOMPARE(tab.companyPriority(), expected);
        QVERIFY(tab.companySortEnabled());
        QVERIFY(m_settings->librarySortByCompany());
        const auto savedCompanies = m_settings->libraryCompanies();
        QCOMPARE(savedCompanies.size(), 2);
        QCOMPARE(savedCompanies.first().toMap().value("prefixes").toStringList(), expected.first());

        m_settings->sync();
        Settings reloadedSettings;
        LibraryTab reopened(m_database, reloadedSettings);
        QVERIFY(reopened.companySortEnabled());
        QCOMPARE(reopened.companyPriority(), expected);
    }

    void companyFoldersKeepPrefixAndSelectionOrder()
    {
        // A saved company with several prefixes from the original flat list becomes a folder.
        m_settings->setLibraryCompanyPriority(true, {
            QVariantMap{{"name", "House mixes"}, {"prefixes", QStringList{"ZZ", "XY", "US"}}},
            QVariantMap{{"name", "AA"}, {"prefixes", QStringList{"AA"}}},
            QVariantMap{{"name", "BB"}, {"prefixes", QStringList{"BB"}}},
        });
        LibraryTab tab(m_database, *m_settings);
        tab.show();
        auto *panel = tab.findChild<QGroupBox *>("libraryCompanyPriority");
        QVERIFY(panel);
        auto *companies = panel->findChild<QTreeWidget *>("libraryCompanyTree");
        auto *newFolder = button(panel, "New Folder…");
        auto *moveTop = panel->findChild<QPushButton *>("moveCompanyToTop");
        QVERIFY(companies && newFolder && moveTop);
        QTRY_COMPARE(companies->topLevelItemCount(), 5);
        QCOMPARE(tab.companyPriority(), okj::CompanyPriority({{"ZZ", "XY", "US"}, {"AA"}, {"BB"}, {"CB"}, {"SC"}}));
        auto *legacy = companies->topLevelItem(0);
        QVERIFY(legacy->text(0).startsWith(QStringLiteral("House mixes")));
        QCOMPARE(legacy->childCount(), 3);
        legacy->setExpanded(true);

        const auto select = [companies](QTreeWidgetItem *first, QTreeWidgetItem *second) {
            companies->setCurrentItem(first, 0, QItemSelectionModel::ClearAndSelect);
            second->setSelected(true);
        };
        select(legacy->child(2), legacy->child(0));
        QCOMPARE(companies->selectedItems().size(), 2);
        QVERIFY(moveTop->isEnabled());
        moveTop->click();
        QCOMPARE(tab.companyPriority().first(), QStringList({"ZZ", "US", "XY"}));
        QCOMPARE(companies->selectedItems().size(), 2);
        QVERIFY(companies->topLevelItem(0)->isExpanded());

        // Select in reverse click order to verify that grouping follows row order.
        select(companies->topLevelItem(4), companies->topLevelItem(1));
        QVERIFY(newFolder->isEnabled());
        bool namedFolder = false;
        QTimer::singleShot(0, &tab, [&] {
            auto *modal = QApplication::activeModalWidget();
            if (auto *dialog = qobject_cast<QInputDialog *>(modal)) {
                dialog->setTextValue("Favorites");
                namedFolder = true;
                dialog->accept();
            } else if (auto *dialog = qobject_cast<QDialog *>(modal))
                dialog->reject();
        });
        newFolder->click();
        QVERIFY(namedFolder);
        QCOMPARE(tab.companyPriority(), okj::CompanyPriority({{"ZZ", "US", "XY"}, {"AA", "SC"}, {"BB"}, {"CB"}}));
        auto *favorites = companies->topLevelItem(1);
        QVERIFY(favorites->text(0).startsWith(QStringLiteral("Favorites")));
        QCOMPARE(favorites->childCount(), 2);

        select(companies->topLevelItem(3), favorites);
        QCOMPARE(companies->selectedItems().size(), 2);
        QVERIFY(moveTop->isEnabled());
        moveTop->click();
        const okj::CompanyPriority expected{{"AA", "SC"}, {"CB"}, {"ZZ", "US", "XY"}, {"BB"}};
        QCOMPARE(tab.companyPriority(), expected);
        QCOMPARE(companies->selectedItems().size(), 2);

        m_settings->sync();
        Settings reloadedSettings;
        LibraryTab reopened(m_database, reloadedSettings);
        QCOMPARE(reopened.companyPriority(), expected);
        auto *reopenedCompanies = reopened.findChild<QTreeWidget *>("libraryCompanyTree");
        QVERIFY(reopenedCompanies);
        QVERIFY(reopenedCompanies->topLevelItem(0)->text(0).startsWith(QStringLiteral("Favorites")));
        QCOMPARE(reopenedCompanies->topLevelItem(0)->childCount(), 2);
    }

    void resetCompanyPriorityRestoresCatalogDefaults()
    {
        m_settings->setLibraryCompanyPriority(true, {
            QVariantMap{{"name", "Favorites"}, {"folder", true}, {"prefixes", QStringList{"ZZ", "SC"}},
                        {"prefixNames", QVariantMap{{"SC", "Sound Choice"}}}},
            QVariantMap{{"name", "Chartbuster"}, {"folder", false}, {"prefixes", QStringList{"CB"}}},
            QVariantMap{{"name", "Manual Company"}, {"folder", false}, {"prefixes", QStringList{"QQ"}}},
        });
        LibraryTab tab(m_database, *m_settings);
        tab.show();
        auto *companies = tab.findChild<QTreeWidget *>("libraryCompanyTree");
        auto *reset = tab.findChild<QPushButton *>("resetCompanyPriority");
        auto *refresh = button(&tab, "Refresh");
        QVERIFY(companies && reset && refresh);
        QTRY_VERIFY(refresh->isEnabled());
        QVERIFY(reset->isEnabled());

        const okj::CompanyPriority grouped{{"ZZ", "SC"}, {"CB"}, {"QQ"}};
        QCOMPARE(tab.companyPriority(), grouped);
        QSignalSpy changed(&tab, &LibraryTab::companyPriorityChanged);
        const auto answerReset = [&](QMessageBox::StandardButton answer) {
            QTimer::singleShot(0, &tab, [answer] {
                if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    if (auto *choice = dialog->button(answer))
                        choice->click();
                    else
                        dialog->reject();
                }
            });
            reset->click();
        };
        answerReset(QMessageBox::Cancel);
        QCOMPARE(changed.count(), 0);
        QCOMPARE(tab.companyPriority(), grouped);
        QCOMPARE(companies->topLevelItem(0)->childCount(), 2);

        answerReset(QMessageBox::Yes);
        const okj::CompanyPriority alphabetical{{"CB"}, {"SC"}};
        QCOMPARE(changed.count(), 1);
        QCOMPARE(tab.companyPriority(), alphabetical);
        QCOMPARE(companies->topLevelItemCount(), 2);
        QCOMPARE(companies->topLevelItem(0)->childCount(), 0);
        QVERIFY(companies->topLevelItem(0)->text(0).startsWith(QStringLiteral("CB ·")));
        QVERIFY(companies->topLevelItem(1)->text(0).startsWith(QStringLiteral("SC ·")));
        QVERIFY(tab.companySortEnabled());
        QVERIFY(!reset->isEnabled());

        m_settings->sync();
        Settings reloadedSettings;
        LibraryTab reopened(m_database, reloadedSettings);
        QCOMPARE(reopened.companyPriority(), alphabetical);
        QVERIFY(reopened.companySortEnabled());
        auto *reopenedCompanies = reopened.findChild<QTreeWidget *>("libraryCompanyTree");
        QVERIFY(reopenedCompanies);
        QCOMPARE(reopenedCompanies->topLevelItemCount(), 2);
        QVERIFY(reopenedCompanies->topLevelItem(0)->text(0).startsWith(QStringLiteral("CB ·")));
        QVERIFY(reopenedCompanies->topLevelItem(1)->text(0).startsWith(QStringLiteral("SC ·")));
    }

    void resetCompanyPriorityRecognizesAnAliasInAnAlphabeticalList()
    {
        m_settings->setLibraryCompanyPriority(true, {
            QVariantMap{{"name", "Chartbuster"}, {"folder", false}, {"prefixes", QStringList{"CB"}}},
            QVariantMap{{"name", "SC"}, {"folder", false}, {"prefixes", QStringList{"SC"}}},
        });
        LibraryTab tab(m_database, *m_settings);
        auto *reset = tab.findChild<QPushButton *>("resetCompanyPriority");
        QVERIFY(reset);
        QVERIFY(!reset->isEnabled());
        tab.show();
        QTRY_VERIFY(reset->isEnabled());
    }

    void problemCheckExcludeRestoreAndRecheck()
    {
        LibraryTab tab(m_database, *m_settings);
        tab.show();
        auto *pages = tab.findChild<QTabWidget *>("libraryWorkTabs");
        QVERIFY(pages);
        pages->setCurrentIndex(1);
        auto *page = pages->currentWidget();
        auto *check = button(page, "Check Library");
        auto *problems = table(page, "Karaoke tracks needing review");
        auto *recheck = button(page, "Recheck");
        QVERIFY(check && problems && recheck);
        QTRY_VERIFY(check->isEnabled());
        QCOMPARE(problems->model()->rowCount(), 0);
        check->click();
        QTRY_COMPARE(problems->model()->rowCount(), 1);
        QCOMPARE(problems->model()->index(0, 2).data().toString(), QStringLiteral("CB104"));
        QCOMPARE(problems->model()->index(0, 3).data().toString(), QStringLiteral("CD+G audio file missing"));
        QCOMPARE(problems->model()->index(0, 4).data().toString(), QStringLiteral("Find or replace the matching audio"));
        problems->selectRow(0);

        const auto path = m_source + "/missing-audio.cdg";
        QSignalSpy changed(&tab, &LibraryTab::trackChanged);
        auto *exclude = button(page, "Exclude from Library…");
        QVERIFY(exclude && exclude->isEnabled());
        QString confirmedPath;
        QTimer::singleShot(0, &tab, [&] {
            if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                confirmedPath = dialog->informativeText();
                if (auto *yes = dialog->button(QMessageBox::Yes))
                    yes->click();
                else
                    dialog->reject();
            }
        });
        exclude->click();
        QCOMPARE(confirmedPath, path);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.first().first().toInt(), 4);
        QCOMPARE(excluded(4), 1);
        QVERIFY(QFile::exists(path));
        QTRY_COMPARE(exclude->text(), QStringLiteral("Restore to Library"));
        QVERIFY(exclude->isEnabled());
        exclude->click();
        QCOMPARE(changed.count(), 2);
        QCOMPARE(changed.last().first().toInt(), 4);
        QCOMPARE(excluded(4), 0);
        QVERIFY(QFile::exists(path));
        QTRY_VERIFY(recheck->isEnabled());
        QCOMPARE(problems->model()->index(0, 2).data().toString(), QStringLiteral("CB104"));

        QVERIFY(writeMedia("missing-audio.wav", fixtureAudio()));
        recheck->click();
        QTRY_COMPARE(problems->model()->rowCount(), 0);
    }
};

QTEST_MAIN(LibraryTabTest)
#include "library_tab_test.moc"
