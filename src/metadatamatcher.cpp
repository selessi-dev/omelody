#include "metadatamatcher.h"

#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrlQuery>
#include <QtConcurrent>

#include <cmath>

#include "artworkfetcher.h"
#include "netguard.h"

namespace {

constexpr int kConcurrency = 6;
constexpr int kMaxTracksPerRun = 400;

QString cleanTrackQueryTitle(const QString &title) {
    QString s = title.trimmed();
    // Strip leading track numbers like "01 - " or "03. "
    static const QRegularExpression leadNum(QStringLiteral(R"(^\s*\d{1,3}\s*[-._)]\s*)"));
    s.remove(leadNum);

    static const QRegularExpression junk(
        QStringLiteral(R"(\s*[\(\[]\s*(?:feat\.?|ft\.?|featuring|official\s+audio|official\s+video|official\s+music\s+video|lyrics?|lyric\s+video|audio|hd|hq|explicit|clean|remaster[^\)\]]*)[\)\]]\s*$)"),
        QRegularExpression::CaseInsensitiveOption);
    for (int i = 0; i < 3; ++i) {
        const QString before = s;
        s.remove(junk);
        s = s.trimmed();
        if (s == before)
            break;
    }
    return s.isEmpty() ? title.trimmed() : s;
}

int parseYearPrefix(const QString &dateStr) {
    if (dateStr.size() < 4)
        return 0;
    bool ok = false;
    const int y = dateStr.left(4).toInt(&ok);
    return (ok && y >= 1900 && y <= 2100) ? y : 0;
}

} // namespace

MetadataMatcher::MetadataMatcher(Database &database, ArtworkCache &cache, QObject *parent)
    : QObject(parent), m_database(database), m_cache(cache) {}

MetadataMatcher::~MetadataMatcher() {
    m_cancelRequested = true;
    const auto watchers = m_activeWatchers;
    m_activeWatchers.clear();
    for (auto *watcher : watchers) {
        if (!watcher)
            continue;
        watcher->disconnect(this);
        if (watcher->isRunning())
            watcher->waitForFinished();
    }
}

void MetadataMatcher::setNetworkProvider(std::function<QNetworkAccessManager *()> provider) {
    m_networkProvider = std::move(provider);
}

QNetworkAccessManager &MetadataMatcher::network() {
    if (m_networkProvider) {
        if (QNetworkAccessManager *shared = m_networkProvider())
            return *shared;
    }
    if (!m_ownedNetwork)
        m_ownedNetwork = std::make_unique<QNetworkAccessManager>();
    return *m_ownedNetwork;
}

TrackMatchHint MetadataMatcher::extractSearchHint(const Track &track) {
    TrackMatchHint hint;
    const bool hasArtist = !track.artist.trimmed().isEmpty() && track.artist != QStringLiteral("Unknown artist");
    if (hasArtist) {
        hint.artist = ArtworkFetcher::primaryArtist(track.artist);
        hint.title = cleanTrackQueryTitle(track.title);
        return hint;
    }

    // Fallback: try parsing "Artist - Title" from either title or filename stem.
    QString raw = track.title.trimmed();
    if (raw.isEmpty() && !track.path.isEmpty())
        raw = QFileInfo(track.path).completeBaseName();

    static const QRegularExpression leadNum(QStringLiteral(R"(^\s*\d{1,3}\s*[-._)]\s*)"));
    raw.remove(leadNum);

    static const QRegularExpression dashSplit(QStringLiteral(R"(\s+[-–—]\s+)"));
    const QStringList parts = raw.split(dashSplit, Qt::SkipEmptyParts);
    if (parts.size() >= 2) {
        hint.artist = ArtworkFetcher::primaryArtist(parts[0].trimmed());
        hint.title = cleanTrackQueryTitle(parts.mid(1).join(QStringLiteral(" - ")));
    } else {
        hint.title = cleanTrackQueryTitle(raw);
    }
    return hint;
}

double MetadataMatcher::scoreCandidate(const Track &wanted, const TrackMatchHint &hint,
                                       const TrackMetadataCandidate &cand) {
    if (cand.title.trimmed().isEmpty() || cand.album.trimmed().isEmpty())
        return 0.0;

    // Enforce strict duration tolerance so remixes/live versions are never mis-linked.
    double durationBonus = 0.0;
    if (wanted.durationSeconds > 0 && cand.durationSeconds > 0) {
        const int diff = std::abs(wanted.durationSeconds - cand.durationSeconds);
        if (diff > 10)
            return 0.0;
        if (diff <= 3)
            durationBonus = 0.12;
        else if (diff <= 6)
            durationBonus = 0.05;
        else
            durationBonus = -0.06;
    }

    const QString cleanCandTitle = cleanTrackQueryTitle(cand.title);
    double baseScore = 0.0;
    if (!hint.artist.isEmpty()) {
        baseScore = ArtworkFetcher::matchScore(hint.title, hint.artist, cleanCandTitle, cand.artist);
    } else {
        // Without a known artist, require an exact normalized title match AND tight duration match.
        if (ArtworkFetcher::normalizedKey(hint.title) == ArtworkFetcher::normalizedKey(cleanCandTitle)
            && wanted.durationSeconds > 0 && cand.durationSeconds > 0
            && std::abs(wanted.durationSeconds - cand.durationSeconds) <= 4) {
            baseScore = 0.80;
        }
    }

    if (baseScore < 0.72)
        return 0.0;
    return baseScore + durationBonus;
}

void MetadataMatcher::startBatch(bool unattendedBackground) {
    if (m_running)
        return;
    QVector<Track> candidates = m_database.tracksNeedingAlbumMetadata();
    if (unattendedBackground) {
        // Privacy guard: in unattended background runs, skip completely untagged
        // recordings whose title is just the raw local filename stem.
        QVector<Track> filtered;
        filtered.reserve(candidates.size());
        for (const Track &t : candidates) {
            const bool hasArtist = !t.artist.trimmed().isEmpty() && t.artist != QStringLiteral("Unknown artist");
            const QString stem = QFileInfo(t.path).completeBaseName().trimmed();
            const bool isRawFilename = !stem.isEmpty() && t.title.trimmed().compare(stem, Qt::CaseInsensitive) == 0;
            if (!hasArtist && isRawFilename)
                continue;
            filtered.append(t);
        }
        candidates = std::move(filtered);
    }
    startTracks(std::move(candidates));
}

void MetadataMatcher::matchSingleTrack(const Track &track) {
    if (m_running || track.id <= 0)
        return;
    startTracks({track});
}

void MetadataMatcher::startTracks(QVector<Track> tracks) {
    m_report = MetadataMatchReport{};
    m_pending.clear();
    const int count = qMin(static_cast<int>(tracks.size()), kMaxTracksPerRun);
    m_pending.reserve(count);
    for (int i = 0; i < count; ++i)
        m_pending.append(tracks[i]);

    m_nextIndex = 0;
    m_inFlight = 0;
    m_progressCurrent = 0;
    m_progressTotal = static_cast<int>(m_pending.size());
    m_cancelRequested = false;
    m_running = true;
    emit progressChanged();

    if (m_pending.isEmpty()) {
        finishRun(false);
        return;
    }
    pumpQueue();
}

void MetadataMatcher::cancel() {
    if (!m_running)
        return;
    m_cancelRequested = true;
    const QList<QNetworkReply *> replies = m_activeReplies.values();
    for (QNetworkReply *reply : replies)
        reply->abort();
    if (m_inFlight <= 0)
        finishRun(true);
}

void MetadataMatcher::pumpQueue() {
    if (m_cancelRequested) {
        if (m_inFlight <= 0)
            finishRun(true);
        return;
    }

    while (m_inFlight < kConcurrency && m_nextIndex < m_pending.size()) {
        const Track track = m_pending[m_nextIndex++];
        const TrackMatchHint hint = extractSearchHint(track);
        if (hint.title.isEmpty()) {
            ++m_report.unavailable;
            ++m_progressCurrent;
            continue;
        }
        ++m_report.considered;
        ++m_inFlight;
        queryDeezerTrack(track, hint);
    }

    emit progressChanged();
    if (m_inFlight == 0 && m_nextIndex >= m_pending.size())
        finishRun(false);
}

void MetadataMatcher::completeOne() {
    --m_inFlight;
    ++m_progressCurrent;
    emit progressChanged();
    if (m_cancelRequested) {
        if (m_inFlight <= 0)
            finishRun(true);
        return;
    }
    pumpQueue();
}

void MetadataMatcher::finishRun(bool wasCanceled) {
    if (!m_running)
        return;
    m_running = false;
    m_cancelRequested = false;
    m_activeReplies.clear();
    m_inFlight = 0;
    emit progressChanged();
    emit finished(m_report, wasCanceled);
}

void MetadataMatcher::queryDeezerTrack(const Track &track, const TrackMatchHint &hint) {
    const QString term = hint.artist.isEmpty() ? hint.title : (hint.artist + QLatin1Char(' ') + hint.title);

    QUrl url(QStringLiteral("https://api.deezer.com/search/track"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), term);
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("12"));
    url.setQuery(query);

    QNetworkRequest req = NetGuard::prepareRequest(url, 9000);

    QNetworkReply *reply = network().get(req);
    NetGuard::enforceRedirectPolicy(reply, [](const QUrl &u) {
        return NetGuard::isAllowedApiUrl(u, {QStringLiteral("api.deezer.com")});
    });
    NetGuard::enforceResponseSizeCap(reply, NetGuard::kMaxJsonResponseBytes);
    m_activeReplies.insert(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, track, hint] {
        m_activeReplies.remove(reply);
        reply->deleteLater();
        if (m_cancelRequested) {
            completeOne();
            return;
        }

        TrackMetadataCandidate best;
        double bestScore = 0.0;
        if (reply->error() == QNetworkReply::NoError) {
            bool overflow = false;
            const QByteArray payload = NetGuard::readBounded(reply, NetGuard::kMaxJsonResponseBytes, &overflow);
            const QJsonArray data =
                overflow ? QJsonArray{}
                         : QJsonDocument::fromJson(payload).object().value(QStringLiteral("data")).toArray();
            for (const QJsonValue &val : data) {
                const QJsonObject item = val.toObject();
                const QJsonObject artistObj = item.value(QStringLiteral("artist")).toObject();
                const QJsonObject albumObj = item.value(QStringLiteral("album")).toObject();

                TrackMetadataCandidate cand;
                cand.title = item.value(QStringLiteral("title")).toString();
                cand.artist = artistObj.value(QStringLiteral("name")).toString();
                cand.albumArtist = cand.artist;
                cand.album = albumObj.value(QStringLiteral("title")).toString();
                cand.durationSeconds = item.value(QStringLiteral("duration")).toInt(-1);
                cand.trackNumber = item.value(QStringLiteral("track_position")).toInt(0);
                cand.artworkUrl = albumObj.value(QStringLiteral("cover_xl")).toString();
                if (cand.artworkUrl.isEmpty())
                    cand.artworkUrl = albumObj.value(QStringLiteral("cover_big")).toString();

                const double score = scoreCandidate(track, hint, cand);
                if (score > bestScore) {
                    bestScore = score;
                    best = cand;
                }
            }
        }

        if (bestScore >= 0.78) {
            applyCandidate(track, best);
        } else {
            queryItunesTrack(track, hint);
        }
    });
}

void MetadataMatcher::queryItunesTrack(const Track &track, const TrackMatchHint &hint) {
    if (m_cancelRequested) {
        completeOne();
        return;
    }

    const QString term = hint.artist.isEmpty() ? hint.title : (hint.artist + QLatin1Char(' ') + hint.title);

    QUrl url(QStringLiteral("https://itunes.apple.com/search"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("term"), term);
    query.addQueryItem(QStringLiteral("entity"), QStringLiteral("song"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("12"));
    url.setQuery(query);

    QNetworkRequest req = NetGuard::prepareRequest(url, 9000);

    QNetworkReply *reply = network().get(req);
    NetGuard::enforceRedirectPolicy(reply, [](const QUrl &u) {
        return NetGuard::isAllowedApiUrl(u, {QStringLiteral("itunes.apple.com")});
    });
    NetGuard::enforceResponseSizeCap(reply, NetGuard::kMaxJsonResponseBytes);
    m_activeReplies.insert(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, track, hint] {
        m_activeReplies.remove(reply);
        reply->deleteLater();
        if (m_cancelRequested) {
            completeOne();
            return;
        }

        TrackMetadataCandidate best;
        double bestScore = 0.0;
        if (reply->error() == QNetworkReply::NoError) {
            bool overflow = false;
            const QByteArray payload = NetGuard::readBounded(reply, NetGuard::kMaxJsonResponseBytes, &overflow);
            const QJsonArray results =
                overflow ? QJsonArray{}
                         : QJsonDocument::fromJson(payload).object().value(QStringLiteral("results")).toArray();
            for (const QJsonValue &val : results) {
                const QJsonObject item = val.toObject();
                TrackMetadataCandidate cand;
                cand.title = item.value(QStringLiteral("trackName")).toString();
                cand.artist = item.value(QStringLiteral("artistName")).toString();
                cand.albumArtist = cand.artist;
                cand.album = item.value(QStringLiteral("collectionName")).toString();
                cand.year = parseYearPrefix(item.value(QStringLiteral("releaseDate")).toString());
                cand.trackNumber = item.value(QStringLiteral("trackNumber")).toInt(0);
                const int ms = item.value(QStringLiteral("trackTimeMillis")).toInt(0);
                cand.durationSeconds = ms > 0 ? (ms + 500) / 1000 : -1;
                cand.artworkUrl = item.value(QStringLiteral("artworkUrl100")).toString();
                cand.artworkUrl.replace(QStringLiteral("100x100bb"), QStringLiteral("600x600bb"));

                const double score = scoreCandidate(track, hint, cand);
                if (score > bestScore) {
                    bestScore = score;
                    best = cand;
                }
            }
        }

        if (bestScore >= 0.78) {
            applyCandidate(track, best);
        } else {
            ++m_report.unavailable;
            completeOne();
        }
    });
}

void MetadataMatcher::applyCandidate(const Track &track, const TrackMetadataCandidate &cand) {
    Track patched = track;
    if (patched.album.trimmed().isEmpty() || patched.album == QStringLiteral("Unknown album"))
        patched.album = cand.album.trimmed();
    if (patched.artist.trimmed().isEmpty() || patched.artist == QStringLiteral("Unknown artist"))
        patched.artist = cand.artist.trimmed();
    if (patched.albumArtist.trimmed().isEmpty() || patched.albumArtist == QStringLiteral("Unknown artist"))
        patched.albumArtist = cand.albumArtist.trimmed();
    if (patched.year <= 0 && cand.year > 0)
        patched.year = cand.year;
    if (patched.trackNumber <= 0 && cand.trackNumber > 0)
        patched.trackNumber = cand.trackNumber;

    const QUrl coverUrl(cand.artworkUrl);
    // If the track already has artwork or no safe cover URL was returned, save metadata immediately.
    if (!patched.artworkPath.isEmpty() || !NetGuard::isSafeArtworkUrl(coverUrl)) {
        if (m_database.applyMatchedTrackMetadata(track.id, patched))
            ++m_report.matched;
        else
            ++m_report.failed;
        completeOne();
        return;
    }

    QNetworkRequest req = NetGuard::prepareRequest(coverUrl, 10000);

    QNetworkReply *reply = network().get(req);
    NetGuard::enforceRedirectPolicy(reply, [](const QUrl &u) { return NetGuard::isSafeArtworkUrl(u); });
    NetGuard::enforceResponseSizeCap(reply, NetGuard::kMaxArtworkResponseBytes);
    m_activeReplies.insert(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, trackId = track.id, patched]() mutable {
        m_activeReplies.remove(reply);
        reply->deleteLater();
        if (m_cancelRequested) {
            completeOne();
            return;
        }

        bool overflow = false;
        const QString contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString();
        const QByteArray rawBytes =
            reply->error() == QNetworkReply::NoError
                ? NetGuard::readBounded(reply, NetGuard::kMaxArtworkResponseBytes, &overflow)
                : QByteArray{};

        if (overflow || rawBytes.isEmpty()) {
            if (m_database.applyMatchedTrackMetadata(trackId, patched))
                ++m_report.matched;
            else
                ++m_report.failed;
            completeOne();
            return;
        }

        auto *watcher = new QFutureWatcher<ArtworkResult>(this);
        m_activeWatchers.insert(watcher);
        connect(watcher, &QFutureWatcher<ArtworkResult>::finished, this,
                [this, watcher, trackId, patched]() mutable {
                    m_activeWatchers.remove(watcher);
                    const ArtworkResult art = watcher->result();
                    watcher->deleteLater();
                    if (m_cancelRequested || !m_running) {
                        completeOne();
                        return;
                    }
                    if (!art.path.isEmpty()) {
                        patched.artworkPath = art.path;
                        patched.artworkAccent = art.accent;
                    }
                    if (m_database.applyMatchedTrackMetadata(trackId, patched))
                        ++m_report.matched;
                    else
                        ++m_report.failed;
                    completeOne();
                });
        watcher->setFuture(QtConcurrent::run([cache = &m_cache, rawBytes, contentType]() {
            return cache->storeRemote(rawBytes, contentType);
        }));
    });
}
