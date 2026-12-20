#include "lyrics.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>
#include <taglib/fileref.h>
#include <taglib/tpropertymap.h>

namespace {

constexpr qint64 kMaxLyricsBytes = 512 * 1024;

QString readBoundedUtf8File(const QString &path) {
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile() || info.isSymLink() || info.size() <= 0 || info.size() > kMaxLyricsBytes)
        return {};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    const QByteArray raw = f.read(kMaxLyricsBytes + 1);
    if (raw.size() > kMaxLyricsBytes)
        return {};
    return QString::fromUtf8(raw);
}

QString findDirectSidecarLrc(const QString &audioPath) {
    const QFileInfo info(audioPath);
    if (!info.exists())
        return {};
    const QString parentCanon = QDir(info.absolutePath()).canonicalPath();
    if (parentCanon.isEmpty())
        return {};
    const QString direct = info.absolutePath() + QLatin1Char('/') + info.completeBaseName() + QStringLiteral(".lrc");
    const QFileInfo directInfo(direct);
    if (!directInfo.exists() || !directInfo.isFile() || directInfo.isSymLink())
        return {};
    const QString directCanon = directInfo.canonicalFilePath();
    if (directCanon.isEmpty() || QFileInfo(directCanon).absolutePath() != parentCanon)
        return {};
    return directCanon;
}

QString findSidecarLrc(const QString &audioPath) {
    const QString direct = findDirectSidecarLrc(audioPath);
    if (!direct.isEmpty())
        return direct;

    const QFileInfo info(audioPath);
    if (!info.exists())
        return {};
    const QString parentCanon = QDir(info.absolutePath()).canonicalPath();
    if (parentCanon.isEmpty())
        return {};

    // Case-insensitive stem fallback
    const QString wantedStem = info.completeBaseName().toLower();
    QDir dir(info.absolutePath());
    for (const QFileInfo &entry : dir.entryInfoList(QDir::Files | QDir::Readable | QDir::NoSymLinks)) {
        if (entry.isSymLink())
            continue;
        if (entry.suffix().compare(QStringLiteral("lrc"), Qt::CaseInsensitive) == 0
            && entry.completeBaseName().toLower() == wantedStem) {
            const QString entryCanon = entry.canonicalFilePath();
            if (!entryCanon.isEmpty() && QFileInfo(entryCanon).absolutePath() == parentCanon)
                return entryCanon;
        }
    }
    return {};
}

QString extractEmbeddedLyrics(const QString &audioPath) {
    const QByteArray local = QFile::encodeName(audioPath);
    TagLib::FileRef ref(local.constData(), false);
    if (ref.isNull())
        return {};

    const TagLib::PropertyMap props = ref.properties();
    static const char *kKeys[] = {"LYRICS", "SYNCEDLYRICS", "UNSYNCEDLYRICS", "USLT", "©lyr"};
    for (const char *key : kKeys) {
        const auto it = props.find(key);
        if (it != props.end() && !it->second.isEmpty()) {
            const QString text = QString::fromUtf8(it->second.front().toCString(true)).trimmed();
            if (!text.isEmpty())
                return text;
        }
    }
    return {};
}

} // namespace

QString LyricsParser::cacheFilePath(const QString &cacheDir, const QString &audioPath) {
    if (cacheDir.isEmpty() || audioPath.isEmpty())
        return {};
    const QByteArray hash =
        QCryptographicHash::hash(audioPath.toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
    return cacheDir + QLatin1Char('/') + QString::fromLatin1(hash) + QStringLiteral(".lrc");
}

bool LyricsParser::saveCachedLyrics(const QString &cacheDir, const QString &audioPath, const QString &rawText) {
    const QString trimmed = rawText.trimmed();
    if (cacheDir.isEmpty() || audioPath.isEmpty() || trimmed.isEmpty())
        return false;
    const QByteArray utf8 = trimmed.toUtf8();
    if (utf8.size() > kMaxLyricsBytes)
        return false;
    QDir().mkpath(cacheDir);
    const QString path = cacheFilePath(cacheDir, audioPath);
    QFile::remove(path + QStringLiteral(".miss"));
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    if (f.write(utf8) != utf8.size()) {
        f.cancelWriting();
        return false;
    }
    return f.commit();
}

bool LyricsParser::hasLocalOrCachedLyrics(const QString &audioPath, const QString &cacheDir) {
    if (audioPath.isEmpty())
        return false;
    if (!cacheDir.isEmpty() && QFileInfo::exists(cacheFilePath(cacheDir, audioPath)))
        return true;
    if (!findSidecarLrc(audioPath).isEmpty())
        return true;
    return !extractEmbeddedLyrics(audioPath).isEmpty();
}

void LyricsParser::markLyricsUnavailable(const QString &cacheDir, const QString &audioPath) {
    if (cacheDir.isEmpty() || audioPath.isEmpty())
        return;
    QDir().mkpath(cacheDir);
    QSaveFile f(cacheFilePath(cacheDir, audioPath) + QStringLiteral(".miss"));
    f.setDirectWriteFallback(false);
    if (f.open(QIODevice::WriteOnly))
        f.commit();
}

bool LyricsParser::wasRecentlyUnavailable(const QString &cacheDir, const QString &audioPath, int maxAgeDays) {
    if (cacheDir.isEmpty() || audioPath.isEmpty())
        return false;
    const QFileInfo info(cacheFilePath(cacheDir, audioPath) + QStringLiteral(".miss"));
    if (!info.exists())
        return false;
    return info.lastModified().daysTo(QDateTime::currentDateTime()) < maxAgeDays;
}

LoadedLyrics LyricsParser::parseText(const QString &rawText, const QString &sourceLabel) {
    LoadedLyrics out;
    out.source = sourceLabel;
    if (rawText.trimmed().isEmpty())
        return out;

    static const QRegularExpression timeTag(QStringLiteral(R"(\[(\d{1,3}):(\d{2})(?:[.:](\d{1,3}))?\])"));
    static const QRegularExpression metaTag(QStringLiteral(R"(^\[[a-zA-Z]+:.*\]$)"));

    double offsetSeconds = 0.0;
    QVector<LyricLine> syncedLines;
    QVector<LyricLine> plainLines;

    const QStringList rawLines = rawText.split(QRegularExpression(QStringLiteral(R"(\r\n|\r|\n)")));
    for (const QString &rawLine : rawLines) {
        const QString trimmed = rawLine.trimmed();
        if (trimmed.isEmpty())
            continue;

        // Handle [offset:+/-ms] LRC header
        if (trimmed.startsWith(QStringLiteral("[offset:"), Qt::CaseInsensitive) && trimmed.endsWith(']')) {
            const QString num = trimmed.mid(8, trimmed.size() - 9).trimmed();
            bool ok = false;
            const double ms = num.toDouble(&ok);
            if (ok)
                offsetSeconds = ms / 1000.0;
            continue;
        }

        QVector<double> timestamps;
        auto it = timeTag.globalMatch(trimmed);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            const int mins = m.captured(1).toInt();
            const int secs = m.captured(2).toInt();
            const QString fracStr = m.captured(3);
            double frac = 0.0;
            if (!fracStr.isEmpty()) {
                if (fracStr.size() == 1)
                    frac = fracStr.toDouble() / 10.0;
                else if (fracStr.size() == 2)
                    frac = fracStr.toDouble() / 100.0;
                else
                    frac = fracStr.toDouble() / 1000.0;
            }
            timestamps.append(qMax(0.0, mins * 60.0 + secs + frac + offsetSeconds));
        }

        if (!timestamps.isEmpty()) {
            QString lyricText = trimmed;
            lyricText.remove(timeTag);
            lyricText = lyricText.trimmed();
            if (lyricText.isEmpty())
                continue;
            for (double ts : timestamps)
                syncedLines.append({ts, lyricText});
        } else if (!metaTag.match(trimmed).hasMatch()) {
            plainLines.append({-1.0, trimmed});
        }
    }

    if (!syncedLines.isEmpty()) {
        std::stable_sort(syncedLines.begin(), syncedLines.end(),
                         [](const LyricLine &a, const LyricLine &b) { return a.timeSeconds < b.timeSeconds; });
        out.lines = std::move(syncedLines);
        out.synced = true;
    } else {
        out.lines = std::move(plainLines);
        out.synced = false;
    }
    return out;
}

LoadedLyrics LyricsParser::loadFastLocalOrCached(const QString &audioPath, const QString &cacheDir) {
    if (audioPath.isEmpty())
        return {};

    // Fast path 1: exact <stem>.lrc sidecar (single stat).
    const QString directSidecar = findDirectSidecarLrc(audioPath);
    if (!directSidecar.isEmpty()) {
        LoadedLyrics parsed = parseText(readBoundedUtf8File(directSidecar), QStringLiteral("sidecar"));
        if (!parsed.lines.isEmpty())
            return parsed;
    }

    // Fast path 2: cached LRCLIB lyrics (single stat; avoids directory scan and TagLib open).
    if (!cacheDir.isEmpty()) {
        const QString cached = cacheFilePath(cacheDir, audioPath);
        if (QFileInfo::exists(cached)) {
            LoadedLyrics parsed = parseText(readBoundedUtf8File(cached), QStringLiteral("lrclib"));
            if (!parsed.lines.isEmpty())
                return parsed;
        }
    }
    return {};
}

LoadedLyrics LyricsParser::loadSlowEmbeddedOrFallback(const QString &audioPath) {
    if (audioPath.isEmpty())
        return {};

    const QString directSidecar = findDirectSidecarLrc(audioPath);
    const QString sidecar = findSidecarLrc(audioPath);
    if (!sidecar.isEmpty() && sidecar != directSidecar) {
        LoadedLyrics parsed = parseText(readBoundedUtf8File(sidecar), QStringLiteral("sidecar"));
        if (!parsed.lines.isEmpty())
            return parsed;
    }

    const QString embedded = extractEmbeddedLyrics(audioPath);
    if (!embedded.isEmpty()) {
        LoadedLyrics parsed = parseText(embedded, QStringLiteral("embedded"));
        if (!parsed.lines.isEmpty())
            return parsed;
    }
    return {};
}

LoadedLyrics LyricsParser::loadForAudioFile(const QString &audioPath, const QString &cacheDir) {
    LoadedLyrics fast = loadFastLocalOrCached(audioPath, cacheDir);
    if (!fast.lines.isEmpty())
        return fast;
    return loadSlowEmbeddedOrFallback(audioPath);
}

LyricsModel::LyricsModel(QObject *parent) : QAbstractListModel(parent) {}

int LyricsModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_lines.size());
}

QVariant LyricsModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_lines.size())
        return {};
    const LyricLine &line = m_lines[index.row()];
    switch (role) {
    case TimeSecondsRole:
        return line.timeSeconds;
    case TextRole:
        return line.text;
    case ActiveRole:
        return m_synced && index.row() == m_activeIndex;
    default:
        return {};
    }
}

QHash<int, QByteArray> LyricsModel::roleNames() const {
    return {
        {TimeSecondsRole, "timeSeconds"},
        {TextRole, "text"},
        {ActiveRole, "active"},
    };
}

void LyricsModel::setLyrics(const LoadedLyrics &lyrics) {
    beginResetModel();
    m_lines = lyrics.lines;
    m_synced = lyrics.synced;
    m_source = lyrics.source;
    m_activeIndex = -1;
    endResetModel();
    emit changed();
    emit activeIndexChanged();
}

void LyricsModel::clear() {
    if (m_lines.isEmpty() && !m_synced && m_activeIndex == -1)
        return;
    beginResetModel();
    m_lines.clear();
    m_synced = false;
    m_source.clear();
    m_activeIndex = -1;
    endResetModel();
    emit changed();
    emit activeIndexChanged();
}

QString LyricsModel::previousLine() const {
    if (!m_synced || m_activeIndex <= 0 || m_activeIndex - 1 >= m_lines.size())
        return {};
    return m_lines[m_activeIndex - 1].text;
}

QString LyricsModel::activeLine() const {
    if (!m_synced || m_activeIndex < 0 || m_activeIndex >= m_lines.size())
        return {};
    return m_lines[m_activeIndex].text;
}

QString LyricsModel::nextLine() const {
    if (!m_synced)
        return {};
    const int idx = m_activeIndex < 0 ? 0 : m_activeIndex + 1;
    if (idx < 0 || idx >= m_lines.size())
        return {};
    return m_lines[idx].text;
}

void LyricsModel::updatePosition(double positionSeconds) {
    if (!m_synced || m_lines.isEmpty())
        return;

    int next = -1;
    for (int i = 0; i < m_lines.size(); ++i) {
        if (m_lines[i].timeSeconds <= positionSeconds + 0.15)
            next = i;
        else
            break;
    }

    if (next == m_activeIndex)
        return;

    const int prev = m_activeIndex;
    m_activeIndex = next;
    if (prev >= 0 && prev < m_lines.size())
        emit dataChanged(index(prev), index(prev), {ActiveRole});
    if (next >= 0 && next < m_lines.size())
        emit dataChanged(index(next), index(next), {ActiveRole});
    emit activeIndexChanged();
}
