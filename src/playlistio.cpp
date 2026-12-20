#include "playlistio.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTextStream>
#include <QUrl>

#include "database.h"

bool PlaylistIO::exportM3u8(const QString &filePath, const QVector<Track> &tracks, QString *error) {
    const QFileInfo outInfo(filePath);
    const QDir baseDir(outInfo.absolutePath());

    QSaveFile file(filePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error)
            *error = QStringLiteral("Could not open playlist file for writing: %1").arg(file.errorString());
        return false;
    }

    QTextStream out(&file);
    out << "#EXTM3U\n";
    for (const Track &t : tracks) {
        const int dur = t.durationSeconds >= 0 ? t.durationSeconds : -1;
        QString display = t.artist.isEmpty() ? t.title : (t.artist + QStringLiteral(" - ") + t.title);
        display.replace('\r', ' ').replace('\n', ' ');
        out << "#EXTINF:" << dur << ',' << display << '\n';

        const QString rel = baseDir.relativeFilePath(t.path);
        // Prefer relative path when it stays reasonably local; otherwise use absolute.
        QString writtenPath = (!rel.isEmpty() && !rel.startsWith(QStringLiteral("../../../../"))) ? rel : t.path;
        writtenPath.remove('\r').remove('\n');
        out << writtenPath << '\n';
    }
    out.flush();

    if (!file.commit()) {
        if (error)
            *error = QStringLiteral("Could not save playlist file: %1").arg(file.errorString());
        return false;
    }
    return true;
}

M3uImportReport PlaylistIO::importM3u8(const QString &filePath, Database &database) {
    M3uImportReport report;
    constexpr qint64 kMaxPlaylistBytes = 10 * 1024 * 1024;
    constexpr int kMaxPlaylistLines = 50000;
    const QFileInfo inInfo(filePath);
    if (!inInfo.exists() || !inInfo.isFile() || inInfo.isSymLink()) {
        report.error = QStringLiteral("Playlist file does not exist.");
        return report;
    }
    if (inInfo.size() > kMaxPlaylistBytes) {
        report.error = QStringLiteral("Playlist file is too large to import.");
        return report;
    }

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        report.error = QStringLiteral("Could not read playlist file.");
        return report;
    }

    QString baseName = inInfo.completeBaseName().trimmed();
    if (baseName.isEmpty())
        baseName = QStringLiteral("Imported playlist");

    // Ensure unique playlist name if one already exists with the same name.
    QString candidateName = baseName;
    QString err;
    Playlist created = database.createPlaylist(candidateName, &err);
    for (int suffix = 2; created.id <= 0 && suffix <= 50; ++suffix) {
        err.clear();
        candidateName = QStringLiteral("%1 (%2)").arg(baseName).arg(suffix);
        created = database.createPlaylist(candidateName, &err);
    }
    if (created.id <= 0) {
        report.error = err.isEmpty() ? QStringLiteral("Could not create playlist.") : err;
        return report;
    }

    report.playlistId = created.id;
    report.playlistName = created.name;

    const QDir baseDir(inInfo.absolutePath());
    QTextStream in(&file);
    int linesRead = 0;
    qint64 bytesRead = 0;
    while (!in.atEnd() && linesRead < kMaxPlaylistLines && bytesRead < kMaxPlaylistBytes) {
        ++linesRead;
        const QString rawLine = in.readLine(4096);
        bytesRead += rawLine.toUtf8().size() + 1;
        QString line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;

        QString resolved = line;
        if (resolved.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive))
            resolved = QUrl(resolved).toLocalFile();
        else if (QFileInfo(resolved).isRelative())
            resolved = baseDir.absoluteFilePath(resolved);

        const QString canonical = QFileInfo(resolved).canonicalFilePath();
        bool found = false;
        const Track track = canonical.isEmpty() ? Track{} : database.trackByPath(canonical, &found);
        if (found) {
            if (database.addToPlaylist(created.id, track.id))
                ++report.imported;
        } else {
            ++report.missing;
        }
    }

    report.ok = true;
    return report;
}
