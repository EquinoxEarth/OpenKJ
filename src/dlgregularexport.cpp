/*
 * Copyright (c) 2013-2019 Thomas Isaac Lightburn
 *
 *
 * This file is part of OpenKJ.
 *
 * OpenKJ is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "dlgregularexport.h"
#include "ui_dlgregularexport.h"
#include <QFileDialog>
#include <QHash>
#include <QStandardPaths>
#include <QMessageBox>
#include <QSqlError>
#include <QSqlQuery>
#include <QSet>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <QSaveFile>
#include "regularpathmapping.h"

DlgRegularExport::DlgRegularExport(TableModelKaraokeSongs &karaokeSongsModel, QWidget *parent) :
        m_karaokeSongsModel(karaokeSongsModel),
        QDialog(parent),
    ui(new Ui::DlgRegularExport)
{
    ui->setupUi(this);
    m_historySingersModel.loadSingers();
    ui->tableViewRegulars->setModel(&m_historySingersModel);
    ui->tableViewRegulars->hideColumn(0);
    ui->tableViewRegulars->hideColumn(2);
    ui->tableViewRegulars->hideColumn(3);
    ui->tableViewRegulars->hideColumn(4);
    ui->tableViewRegulars->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
}

DlgRegularExport::~DlgRegularExport()
{
    delete ui;
}

void DlgRegularExport::on_pushButtonClose_clicked()
{
    close();
}

void DlgRegularExport::on_pushButtonExport_clicked()
{
    std::vector<int> singerIds;
    for (const auto &index : ui->tableViewRegulars->selectionModel()->selectedRows())
        singerIds.push_back(index.data().toInt());
    if (!singerIds.empty())
        chooseExportFile(singerIds, false);
}

void DlgRegularExport::on_pushButtonExportAll_clicked()
{
    std::vector<int> singerIds;
    for (const auto &singer : m_historySingersModel.singers())
        singerIds.push_back(singer.historySingerId);
    if (!singerIds.empty() || ui->checkBoxIncludeVenues->isChecked())
        chooseExportFile(singerIds, true);
}

void DlgRegularExport::chooseExportFile(const std::vector<int> &singerIds, bool exportAll)
{
    const bool includeVenues = ui->checkBoxIncludeVenues->isChecked();
    const auto defaultPath = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
        + "/KhRegularSingersExport.json";
    QFileDialog::Options options;
#ifdef Q_OS_LINUX
    options |= QFileDialog::DontUseNativeDialog;
#endif
    const auto path = QFileDialog::getSaveFileName(this, tr("Select file to save regulars to"), defaultPath,
                                                  tr("JSON files (*.json)"), nullptr, options);
    if (!path.isEmpty() && exportSingers(singerIds, path, includeVenues, exportAll)) {
        QMessageBox::information(this, tr("Export complete"), tr("Regular singer export complete."));
        ui->tableViewRegulars->clearSelection();
    }
}

bool DlgRegularExport::exportSingers(const std::vector<int> &historySingerIds, const QString &savePath,
                                     bool includeVenues, bool exportAll)
{
    QSaveFile outfile(savePath);
    QMap<QString, QString> roots;
    QSqlQuery rootQuery("SELECT DISTINCT path FROM sourceDirs ORDER BY path");
    while (rootQuery.next()) {
        const QString path = RegularPaths::normalized(rootQuery.value(0).toString());
        if (!RegularPaths::absolute(path) || roots.values().contains(path)) continue;
        const QString key = roots.isEmpty() ? QStringLiteral("karaokeroot")
            : QStringLiteral("karaokeroot%1").arg(roots.size() + 1);
        roots.insert(key, path);
    }
    QJsonObject rootObject;
    for (auto it = roots.begin(); it != roots.end(); ++it)
        rootObject.insert(it.key(), it.value());
    QHash<int, QJsonArray> singerVenues;
    QJsonArray venueNames;
    QJsonObject venueTags;
    if (includeVenues) {
        const QSet<int> selected(historySingerIds.begin(), historySingerIds.end());
        QSet<int> exportedVenueIds;
        QSqlQuery memberships;
        if (memberships.exec("SELECT link.singerId, venue.id, venue.name FROM regularVenueSingers link "
                             "JOIN regularVenues venue ON venue.id = link.venueId ORDER BY venue.name, venue.id")) {
            while (memberships.next()) {
                if (const int singerId = memberships.value(0).toInt(); selected.contains(singerId)) {
                    exportedVenueIds.insert(memberships.value(1).toInt());
                    singerVenues[singerId].append(memberships.value(2).toString());
                }
            }
        }
        if (memberships.lastError().isValid()) {
            QMessageBox::warning(this, tr("Export failed"), memberships.lastError().text());
            return false;
        }
        QString error;
        const auto venues = m_historySingersModel.venues(&error);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, tr("Export failed"), error);
            return false;
        }
        for (const auto &venue : venues) {
            if (!exportAll && !exportedVenueIds.contains(venue.id))
                continue;
            venueNames.append(venue.name);
            if (!venue.tag.isEmpty())
                venueTags.insert(venue.name, venue.tag);
        }
    }
    QJsonArray jArr;
    std::for_each(historySingerIds.begin(), historySingerIds.end(), [&] (auto singerId) {
         QJsonObject jSinger;
         auto singer = m_historySingersModel.getSinger(singerId);
         jSinger.insert("name", singer.name);
         if (includeVenues)
             jSinger.insert("venues", singerVenues.value(singerId));
         auto songs = m_historySongsModel.getSingerSongs(singer.historySingerId);
         QJsonArray jSongs;
         std::for_each(songs.begin(), songs.end(), [&jSongs, &roots] (okj::HistorySong song) {
            QJsonObject jSong;
            jSong.insert("filepath", RegularPaths::encode(song.filePath, roots));
            jSong.insert("artist", song.artist);
            jSong.insert("title", song.title);
            jSong.insert("songid", song.songid);
            jSong.insert("keychange", song.keyChange);
            jSong.insert("plays", song.plays);
            jSong.insert("lastplay", song.lastPlayed.toString(Qt::ISODateWithMs));
            jSongs.append(jSong);
         });
         jSinger.insert("songs", jSongs);
         jArr.append(jSinger);
    });
    QJsonObject backup{{"formatVersion", 2}, {"roots", rootObject}, {"singers", jArr}};
    if (includeVenues) {
        backup.insert("venues", venueNames);
        if (!venueTags.isEmpty())
            backup.insert("venueTags", venueTags);
    }
    const QJsonDocument jDoc(backup);
    const QByteArray contents = jDoc.toJson(QJsonDocument::Indented);
    if (!outfile.open(QFile::WriteOnly) || outfile.write(contents) != contents.size() || !outfile.commit()) {
        QMessageBox::warning(this, tr("Export failed"), outfile.errorString());
        return false;
    }
    return true;
}


void DlgRegularExport::closeEvent([[maybe_unused]]QCloseEvent *event)
{
    deleteLater();
}


void DlgRegularExport::done(int)
{
    deleteLater();
}
