#include "scanner.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMutexLocker>
#include <QSaveFile>
#include <QSet>

#include <algorithm>
#include <taglib/audioproperties.h>
#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/tpropertymap.h>
#include <taglib/tvariant.h>

namespace {

constexpr qint64 kMaxArtworkBytes = 20 * 1024 * 1024;
constexpr int kMaxCachedDimension = 600;
constexpr int kMaxDecodedDimension = 8192;

bool isAllowedImageFormat(const QByteArray &fmt) {
    const QByteArray lower = fmt.toLower();
    return lower == "jpeg" || lower == "jpg" || lower == "png" || lower == "gif" || lower == "webp";
}

QString cleanTagString(const TagLib::String &value) {
    return QString::fromUtf8(value.toCString(true)).trimmed();
}

int parseLeadingNumber(const QString &value) {
    const QString part = value.section('/', 0, 0).trimmed();
    bool ok = false;
    const int n = part.toInt(&ok);
    return (ok && n > 0) ? n : 0;
}

QString firstProperty(const TagLib::PropertyMap &props, const char *key) {
    const auto it = props.find(key);
    if (it == props.end() || it->second.isEmpty())
        return {};
    return cleanTagString(it->second.front());
}

QString extensionForMime(const QString &mime) {
    const QString lower = mime.section(';', 0, 0).trimmed().toLower();
    if (lower == "image/jpeg" || lower == "image/jpg")
        return QStringLiteral("jpg");
    if (lower == "image/png")
        return QStringLiteral("png");
    if (lower == "image/gif")
        return QStringLiteral("gif");
    if (lower == "image/webp")
        return QStringLiteral("webp");
    return {};
}

QByteArray extractEmbeddedPicture(const TagLib::FileRef &ref, QString *extOut) {
    const auto pictures = ref.complexProperties("PICTURE");
    if (pictures.isEmpty())
        return {};

    const TagLib::VariantMap *chosen = nullptr;
    for (const auto &pic : pictures) {
        const auto typeIt = pic.find("pictureType");
        if (typeIt != pic.end() && typeIt->second.type() == TagLib::Variant::String) {
            const QString type = cleanTagString(typeIt->second.toString()).toLower();
            if (type.contains("front")) {
                chosen = &pic;
                break;
            }
        }
    }
    if (!chosen)
        chosen = &pictures.front();

    const auto dataIt = chosen->find("data");
    if (dataIt == chosen->end() || dataIt->second.type() != TagLib::Variant::ByteVector)
        return {};

    const TagLib::ByteVector raw = dataIt->second.toByteVector();
    if (raw.isEmpty() || static_cast<qint64>(raw.size()) > kMaxArtworkBytes)
        return {};

    if (extOut) {
        const auto mimeIt = chosen->find("mimeType");
        if (mimeIt != chosen->end() && mimeIt->second.type() == TagLib::Variant::String)
            *extOut = extensionForMime(cleanTagString(mimeIt->second.toString()));
    }
    return QByteArray(raw.data(), static_cast<int>(raw.size()));
}

} // namespace

ArtworkCache::ArtworkCache(QString directory) : m_directory(std::move(directory)) {}

QString ArtworkCache::computeAccent(const QImage &image) {
    if (image.isNull())
        return {};
    const QImage tiny = image.scaled(48, 48, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                            .convertToFormat(QImage::Format_RGB888);
    const int w = tiny.width();
    const int h = tiny.height();
    if (w <= 0 || h <= 0)
        return {};

    // Cluster chromatic pixels into 12 hue buckets weighted by saturation & mid-range luminance
    // so dark borders / black backgrounds don't muddy vibrant covers into brown/gray.
    constexpr int kBuckets = 12;
    double bucketW[kBuckets]{};
    double bucketR[kBuckets]{};
    double bucketG[kBuckets]{};
    double bucketB[kBuckets]{};

    double fallbackR = 0.0, fallbackG = 0.0, fallbackB = 0.0, fallbackW = 0.0;

    for (int y = 0; y < h; ++y) {
        const uchar *line = tiny.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            const int r = line[x * 3 + 0];
            const int g = line[x * 3 + 1];
            const int b = line[x * 3 + 2];

            const QColor c(r, g, b);
            const float hue = c.hslHueF();
            const float sat = c.hslSaturationF();
            const float light = c.lightnessF();

            // Mid-tone grayscale fallback weight (avoids pure black/white borders).
            const double grayW = (light >= 0.14f && light <= 0.88f) ? 1.0 : 0.15;
            fallbackR += r * grayW;
            fallbackG += g * grayW;
            fallbackB += b * grayW;
            fallbackW += grayW;

            if (hue < 0.0f || sat < 0.16f || light < 0.11f || light > 0.90f)
                continue;

            const double lumPref = qMax(0.15, 1.0 - std::abs(static_cast<double>(light) - 0.50) * 1.45);
            const double weight = static_cast<double>(sat) * static_cast<double>(sat) * lumPref;
            const int idx = qBound(0, static_cast<int>(hue * kBuckets) % kBuckets, kBuckets - 1);
            bucketW[idx] += weight;
            bucketR[idx] += r * weight;
            bucketG[idx] += g * weight;
            bucketB[idx] += b * weight;
        }
    }

    int bestBucket = -1;
    double bestWeight = 0.0;
    for (int i = 0; i < kBuckets; ++i) {
        if (bucketW[i] > bestWeight) {
            bestWeight = bucketW[i];
            bestBucket = i;
        }
    }

    QColor chosen;
    if (bestBucket >= 0 && bestWeight >= 2.0) {
        const int r = qBound(0, static_cast<int>(bucketR[bestBucket] / bestWeight + 0.5), 255);
        const int g = qBound(0, static_cast<int>(bucketG[bestBucket] / bestWeight + 0.5), 255);
        const int b = qBound(0, static_cast<int>(bucketB[bestBucket] / bestWeight + 0.5), 255);
        chosen = QColor(r, g, b);
        float ch = 0.0f, cs = 0.0f, cl = 0.0f;
        chosen.getHslF(&ch, &cs, &cl);
        if (ch >= 0.0f) {
            cs = qBound(0.52f, cs, 0.94f);
            cl = qBound(0.42f, cl, 0.64f);
            chosen = QColor::fromHslF(ch, cs, cl);
        }
    } else if (fallbackW > 0.0) {
        const int r = qBound(0, static_cast<int>(fallbackR / fallbackW + 0.5), 255);
        const int g = qBound(0, static_cast<int>(fallbackG / fallbackW + 0.5), 255);
        const int b = qBound(0, static_cast<int>(fallbackB / fallbackW + 0.5), 255);
        chosen = QColor(r, g, b);
    } else {
        return {};
    }

    return QStringLiteral("#%1%2%3")
        .arg(chosen.red(), 2, 16, QChar('0'))
        .arg(chosen.green(), 2, 16, QChar('0'))
        .arg(chosen.blue(), 2, 16, QChar('0'));
}

ArtworkResult ArtworkCache::storeBytes(const QByteArray &data, const QString &extensionHint) {
    if (data.isEmpty() || data.size() > kMaxArtworkBytes)
        return {};

    const QString hash = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
    static const QSet<QString> kAllowedExts = {
        QStringLiteral("jpg"), QStringLiteral("png"), QStringLiteral("gif"), QStringLiteral("webp")
    };
    const QString loweredHint = extensionHint.trimmed().toLower();
    const QString ext = kAllowedExts.contains(loweredHint) ? loweredHint : QStringLiteral("jpg");

    // Fast path: already cached on disk (and likely accent already in memory).
    const QString cachedJpg = m_directory + QLatin1Char('/') + hash + QStringLiteral(".jpg");
    const QString cachedOrig = m_directory + QLatin1Char('/') + hash + QLatin1Char('.') + ext;
    {
        QMutexLocker lock(&m_mutex);
        const QString existingPath = QFileInfo::exists(cachedJpg) ? cachedJpg
                                                                  : (QFileInfo::exists(cachedOrig) ? cachedOrig : QString());
        if (!existingPath.isEmpty()) {
            auto it = m_accentCache.find(hash);
            if (it != m_accentCache.end())
                return {existingPath, it.value()};
            // Compute accent once from the already-downscaled cached file.
            QImage img(existingPath);
            const QString accent = computeAccent(img);
            m_accentCache.insert(hash, accent);
            return {existingPath, accent};
        }
    }

    // Allowlist raster image formats and cap decoded dimensions BEFORE reading pixels
    // so SVG / malformed headers cannot invoke unexpected plugins or blow memory.
    QBuffer buf;
    buf.setData(data);
    buf.open(QIODevice::ReadOnly);
    QImageReader reader(&buf);
    if (!isAllowedImageFormat(reader.format()))
        return {};
    const QSize declaredSize = reader.size();
    if (!declaredSize.isValid() || declaredSize.width() <= 0 || declaredSize.height() <= 0
        || declaredSize.width() > kMaxDecodedDimension || declaredSize.height() > kMaxDecodedDimension) {
        return {};
    }
    reader.setAutoTransform(true);
    QImage image = reader.read();
    if (image.isNull())
        return {};

    const QString accent = computeAccent(image);

    // Downscale oversized covers so list/grid thumbnails decode instantaneously in QML.
    if (image.width() > kMaxCachedDimension || image.height() > kMaxCachedDimension) {
        image = image.scaled(kMaxCachedDimension, kMaxCachedDimension, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    QDir().mkpath(m_directory);
    const QString targetPath = cachedJpg;
    {
        QMutexLocker lock(&m_mutex);
        if (!QFileInfo::exists(targetPath)) {
            QSaveFile save(targetPath);
            save.setDirectWriteFallback(false);
            if (save.open(QIODevice::WriteOnly)) {
                if (image.save(&save, "JPG", 88))
                    save.commit();
                else
                    save.cancelWriting();
            }
        }
        m_accentCache.insert(hash, accent);
    }

    if (!QFileInfo::exists(targetPath))
        return {};
    return {targetPath, accent};
}

ArtworkResult ArtworkCache::storeRemote(const QByteArray &data, const QString &contentType) {
    const QString ext = extensionForMime(contentType);
    if (ext.isEmpty())
        return {};
    return storeBytes(data, ext);
}

ArtworkResult ArtworkCache::storeSidecar(const QString &directoryPath) {
    static const QSet<QString> kNames = {
        QStringLiteral("cover"),
        QStringLiteral("folder"),
        QStringLiteral("front"),
        QStringLiteral("album"),
    };
    static const QSet<QString> kExts = {
        QStringLiteral("jpg"),
        QStringLiteral("jpeg"),
        QStringLiteral("png"),
        QStringLiteral("gif"),
        QStringLiteral("webp"),
    };

    QDir dir(directoryPath);
    const QString parentCanon = dir.canonicalPath();
    if (parentCanon.isEmpty())
        return {};
    const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::Readable | QDir::NoSymLinks);
    for (const QFileInfo &info : entries) {
        if (info.isSymLink())
            continue;
        const QString stem = info.completeBaseName().toLower();
        const QString ext = info.suffix().toLower();
        if (!kNames.contains(stem) || !kExts.contains(ext))
            continue;
        if (info.size() <= 0 || info.size() > kMaxArtworkBytes)
            continue;
        const QString canon = info.canonicalFilePath();
        if (canon.isEmpty() || QFileInfo(canon).absolutePath() != parentCanon)
            continue;
        QFile f(canon);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray bytes = f.read(kMaxArtworkBytes + 1);
        if (bytes.isEmpty() || bytes.size() > kMaxArtworkBytes)
            continue;
        ArtworkResult res = storeBytes(bytes, ext == QStringLiteral("jpeg") ? QStringLiteral("jpg") : ext);
        if (!res.path.isEmpty())
            return res;
    }
    return {};
}

ArtworkResult ArtworkCache::storeLocalFile(const QString &filePath) {
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile() || info.size() <= 0 || info.size() > kMaxArtworkBytes)
        return {};
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray bytes = f.read(kMaxArtworkBytes + 1);
    if (bytes.isEmpty() || bytes.size() > kMaxArtworkBytes)
        return {};
    const QString ext = info.suffix().toLower();
    return storeBytes(bytes, ext == QStringLiteral("jpeg") ? QStringLiteral("jpg") : ext);
}

int ArtworkCache::pruneUnused(const QSet<QString> &referencedPaths) {
    QMutexLocker lock(&m_mutex);
    QDir dir(m_directory);
    if (!dir.exists())
        return 0;
    int removed = 0;
    for (const QFileInfo &info : dir.entryInfoList(QDir::Files)) {
        const QString fullPath = info.absoluteFilePath();
        if (!referencedPaths.contains(fullPath)) {
            if (QFile::remove(fullPath)) {
                m_accentCache.remove(info.completeBaseName());
                ++removed;
            }
        }
    }
    return removed;
}

bool LibraryScanner::isSupportedExtension(const QString &filePath) {
    static const QSet<QString> kSupported = {
        QStringLiteral("aac"),  QStringLiteral("aiff"), QStringLiteral("alac"), QStringLiteral("ape"),
        QStringLiteral("flac"), QStringLiteral("m4a"),  QStringLiteral("m4b"),  QStringLiteral("mp3"),
        QStringLiteral("oga"),  QStringLiteral("ogg"),  QStringLiteral("opus"), QStringLiteral("wav"),
        QStringLiteral("wma"),
    };
    const QString ext = QFileInfo(filePath).suffix().toLower();
    return kSupported.contains(ext);
}

ScanOutcome LibraryScanner::scanFolder(const QString &rootPath, ArtworkCache &artwork,
                                       const QHash<QString, Track> &cached) {
    ScanOutcome outcome;
    outcome.report.root = rootPath;

    const QFileInfo rootInfo(rootPath);
    if (!rootInfo.exists() || !rootInfo.isDir()) {
        outcome.error = QStringLiteral("The selected music folder does not exist or is not a directory: %1").arg(rootPath);
        return outcome;
    }

    const QString canonicalRoot = rootInfo.canonicalFilePath();
    if (canonicalRoot.isEmpty()) {
        outcome.error = QStringLiteral("The selected music folder does not exist or is not a directory: %1").arg(rootPath);
        return outcome;
    }
    const QString canonicalPrefix = canonicalRoot.endsWith(QLatin1Char('/'))
                                        ? canonicalRoot
                                        : (canonicalRoot + QLatin1Char('/'));

    QSet<QString> seenPaths;
    QHash<QString, ArtworkResult> sidecarByDir;

    QDirIterator it(rootPath, QDir::Files | QDir::Readable | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString filePath = it.next();
        if (!isSupportedExtension(filePath))
            continue;

        const QFileInfo info(filePath);
        if (info.isSymLink())
            continue;
        outcome.report.discovered += 1;
        const QString canonical = info.canonicalFilePath();
        if (canonical.isEmpty() || !canonical.startsWith(canonicalPrefix)) {
            outcome.report.warnings << QStringLiteral("%1: could not resolve path").arg(filePath);
            continue;
        }
        if (seenPaths.contains(canonical))
            continue;

        const qint64 fileSize = info.size();
        const qint64 modifiedAt = info.lastModified().toMSecsSinceEpoch();

        // Reuse unchanged tracks directly from the SQLite scan cache (unless audio
        // quality metadata has not been populated yet for legacy cached rows).
        auto cachedIt = cached.constFind(canonical);
        if (cachedIt != cached.constEnd() && modifiedAt > 0 && cachedIt->fileSize == fileSize
            && cachedIt->modifiedAt == modifiedAt
            && (!cachedIt->codec.isEmpty() || cachedIt->bitrate > 0 || cachedIt->sampleRate > 0)) {
            Track reused = cachedIt.value();
            // If cached artwork file was pruned, fall back to re-reading.
            if (reused.artworkPath.isEmpty() || QFileInfo::exists(reused.artworkPath)) {
                seenPaths.insert(canonical);
                outcome.tracks.append(std::move(reused));
                continue;
            }
        }

        // Read metadata read-only with TagLib. Never modifies source media files.
        const QByteArray localPath = QFile::encodeName(canonical);
        TagLib::FileRef ref(localPath.constData(), true, TagLib::AudioProperties::Fast);
        if (ref.isNull()) {
            outcome.report.warnings << QStringLiteral("%1: unsupported or unreadable audio file").arg(info.fileName());
            continue;
        }

        Track track;
        track.path = canonical;
        track.fileSize = fileSize;
        track.modifiedAt = modifiedAt;

        const QString fallbackTitle = info.completeBaseName().isEmpty() ? info.fileName() : info.completeBaseName();
        if (TagLib::Tag *tag = ref.tag()) {
            track.title = cleanTagString(tag->title());
            track.artist = cleanTagString(tag->artist());
            track.album = cleanTagString(tag->album());
            track.genre = cleanTagString(tag->genre());
            track.year = static_cast<int>(tag->year());
            track.trackNumber = static_cast<int>(tag->track());
        }
        if (track.title.isEmpty())
            track.title = fallbackTitle;

        const TagLib::PropertyMap props = ref.properties();
        track.albumArtist = firstProperty(props, "ALBUMARTIST");
        if (track.albumArtist.isEmpty())
            track.albumArtist = firstProperty(props, "ALBUM ARTIST");
        if (track.trackNumber <= 0)
            track.trackNumber = parseLeadingNumber(firstProperty(props, "TRACKNUMBER"));
        track.discNumber = parseLeadingNumber(firstProperty(props, "DISCNUMBER"));

        if (TagLib::AudioProperties *audioProps = ref.audioProperties()) {
            track.durationSeconds = audioProps->lengthInSeconds();
            track.bitrate = audioProps->bitrate();
            track.sampleRate = audioProps->sampleRate();
        }
        track.codec = info.suffix().toUpper();

        // Extract embedded front cover first; otherwise check per-directory sidecar once.
        QString extHint;
        const QByteArray picBytes = extractEmbeddedPicture(ref, &extHint);
        ArtworkResult art;
        if (!picBytes.isEmpty()) {
            art = artwork.storeBytes(picBytes, extHint);
        } else {
            const QString dirPath = info.absolutePath();
            auto sideIt = sidecarByDir.constFind(dirPath);
            if (sideIt == sidecarByDir.constEnd()) {
                art = artwork.storeSidecar(dirPath);
                sidecarByDir.insert(dirPath, art);
            } else {
                art = sideIt.value();
            }
        }
        track.artworkPath = art.path;
        track.artworkAccent = art.accent;

        seenPaths.insert(canonical);
        outcome.tracks.append(std::move(track));
    }

    std::sort(outcome.tracks.begin(), outcome.tracks.end(), [](const Track &a, const Track &b) {
        return a.title.compare(b.title, Qt::CaseInsensitive) < 0;
    });

    outcome.report.indexed = static_cast<int>(outcome.tracks.size());
    outcome.report.skipped = qMax(0, outcome.report.discovered - outcome.report.indexed);
    outcome.ok = true;
    return outcome;
}

bool LibraryScanner::writeTrackTags(const QString &filePath, Track &track, QString *error) {
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile() || info.isSymLink()) {
        if (error)
            *error = QStringLiteral("Audio file does not exist or is not a regular file: %1").arg(filePath);
        return false;
    }
    const QString canonical = info.canonicalFilePath();
    if (canonical.isEmpty() || canonical != filePath || !isSupportedExtension(canonical)) {
        if (error)
            *error = QStringLiteral("Unsupported audio file for tag editing.");
        return false;
    }

    const QByteArray localPath = QFile::encodeName(canonical);
    TagLib::FileRef ref(localPath.constData(), false);
    if (ref.isNull() || !ref.tag()) {
        if (error)
            *error = QStringLiteral("Could not open audio file for tag editing.");
        return false;
    }

    TagLib::Tag *tag = ref.tag();
    tag->setTitle(TagLib::String(track.title.toUtf8().constData(), TagLib::String::UTF8));
    tag->setArtist(TagLib::String(track.artist.toUtf8().constData(), TagLib::String::UTF8));
    tag->setAlbum(TagLib::String(track.album.toUtf8().constData(), TagLib::String::UTF8));
    tag->setGenre(TagLib::String(track.genre.toUtf8().constData(), TagLib::String::UTF8));
    tag->setYear(static_cast<unsigned int>(qMax(0, track.year)));
    tag->setTrack(static_cast<unsigned int>(qMax(0, track.trackNumber)));

    TagLib::PropertyMap props = ref.properties();
    if (track.albumArtist.isEmpty())
        props.erase("ALBUMARTIST");
    else
        props.replace("ALBUMARTIST", TagLib::String(track.albumArtist.toUtf8().constData(), TagLib::String::UTF8));

    if (track.discNumber <= 0)
        props.erase("DISCNUMBER");
    else
        props.replace("DISCNUMBER", TagLib::String(QString::number(track.discNumber).toUtf8().constData(), TagLib::String::UTF8));
    ref.setProperties(props);

    if (!ref.save()) {
        if (error)
            *error = QStringLiteral("Could not write tags to file. Check file permissions.");
        return false;
    }

    const QFileInfo updatedInfo(canonical);
    track.fileSize = updatedInfo.size();
    track.modifiedAt = updatedInfo.lastModified().toMSecsSinceEpoch();
    return true;
}
