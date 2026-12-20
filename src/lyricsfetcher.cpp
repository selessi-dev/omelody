#include "lyricsfetcher.h"

#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>
#include <QtConcurrent>

#include <cmath>

#include "artworkfetcher.h"
#include "lyrics.h"
#include "netguard.h"

namespace {

constexpr int kBatchConcurrency = 6;
constexpr int kMaxBatchTracks = 500;

QString cleanTrackTitle(const QString &title) {
    QString s = title.trimmed();
    static const QRegularExpression junk(
        QStringLiteral(R"(\s*[\(\[]\s*(?:feat\.?|ft\.?|featuring|official\s+audio|official\s+video|official\s+music\s+video|lyrics?|lyric\s+video|audio|hd|hq|explicit|clean|remastered?[^\)\]]*)[\)\]]\s*$)"),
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

} // namespace

LyricsFetcher::LyricsFetcher(QString cacheDir, QObject *parent)
    : QObject(parent), m_cacheDir(std::move(cacheDir)) {}

LyricsFetcher::~LyricsFetcher() = default;

void LyricsFetcher::setNetworkProvider(std::function<QNetworkAccessManager *()> provider) {
    m_networkProvider = std::move(provider);
}

QNetworkAccessManager &LyricsFetcher::network() {
    if (m_networkProvider) {
        if (QNetworkAccessManager *shared = m_networkProvider())
            return *shared;
    }
    if (!m_ownedNetwork)
        m_ownedNetwork = std::make_unique<QNetworkAccessManager>();
    return *m_ownedNetwork;
}

QString LyricsFetcher::selectBestCandidate(const QVector<QVariantMap> &candidates, const Track &wanted,
                                           bool *outSynced) {
    if (outSynced)
        *outSynced = false;

    const QString wantedTitle = cleanTrackTitle(wanted.title);
    const QString wantedArtist = ArtworkFetcher::primaryArtist(wanted.artist);

    QString bestText;
    bool bestSynced = false;
    double bestScore = 0.0;

    for (const QVariantMap &cand : candidates) {
        const QString synced = cand.value(QStringLiteral("syncedLyrics")).toString().trimmed();
        const QString plain = cand.value(QStringLiteral("plainLyrics")).toString().trimmed();
        if (synced.isEmpty() && plain.isEmpty())
            continue;

        const QString cTitle = cand.value(QStringLiteral("trackName")).toString();
        const QString cArtist = cand.value(QStringLiteral("artistName")).toString();
        const double cDur = cand.value(QStringLiteral("duration")).toDouble();

        double score = ArtworkFetcher::matchScore(wantedTitle, wantedArtist, cleanTrackTitle(cTitle), cArtist);
        if (score < 0.72)
            continue;

        if (wanted.durationSeconds > 0 && cDur > 0.0) {
            const double diff = std::abs(cDur - static_cast<double>(wanted.durationSeconds));
            if (diff > 15.0)
                continue;
            if (diff <= 3.0)
                score += 0.14;
            else if (diff <= 7.0)
                score += 0.06;
            else
                score -= 0.08;
        }

        // Strongly prefer timestamped synced lyrics for live follow-along.
        if (!synced.isEmpty())
            score += 0.25;

        if (score > bestScore) {
            bestScore = score;
            bestSynced = !synced.isEmpty();
            bestText = bestSynced ? synced : plain;
        }
    }

    if (outSynced)
        *outSynced = bestSynced;
    return bestText;
}

void LyricsFetcher::fetchForTrack(const Track &track) {
    cancelSingle();
    if (track.id <= 0 || track.title.trimmed().isEmpty())
        return;

    m_singleTrackId = track.id;
    emit singleStateChanged();
    queryGetApi(track, false);
}

void LyricsFetcher::cancelSingle() {
    const bool wasRunning = m_singleTrackId > 0;
    m_singleTrackId = 0;
    if (m_singleReply) {
        QNetworkReply *r = m_singleReply;
        m_singleReply = nullptr;
        r->abort();
    }
    if (wasRunning)
        emit singleStateChanged();
}

void LyricsFetcher::finishSingle(qint64 trackId, bool found, bool synced) {
    if (m_singleTrackId == trackId) {
        m_singleTrackId = 0;
        m_singleReply = nullptr;
        emit singleStateChanged();
    }
    emit trackLyricsReady(trackId, found, synced);
}

void LyricsFetcher::startBatch(const QVector<Track> &tracks, bool skipRecentlyUnavailable) {
    if (m_batchRunning)
        return;

    m_pending.clear();
    m_report = LyricsFetchReport{};
    m_nextIndex = 0;
    m_inFlight = 0;
    m_progressCurrent = 0;
    m_progressTotal = 0;
    m_batchCancel = false;
    m_batchRunning = true;
    m_batchPreparing = true;
    const quint64 gen = ++m_batchGeneration;
    emit batchProgressChanged();

    // Filter candidates off the GUI thread so sidecar/embedded lyric checks never freeze the UI.
    const QString cacheDir = m_cacheDir;
    auto *watcher = new QFutureWatcher<QVector<Track>>(this);
    connect(watcher, &QFutureWatcher<QVector<Track>>::finished, this, [this, watcher, gen] {
        QVector<Track> pending = watcher->result();
        watcher->deleteLater();
        if (gen != m_batchGeneration)
            return;
        m_batchPreparing = false;
        if (m_batchCancel) {
            finishBatch(true);
            return;
        }
        m_pending = std::move(pending);
        m_progressTotal = static_cast<int>(m_pending.size());
        emit batchProgressChanged();
        if (m_pending.isEmpty()) {
            finishBatch(false);
            return;
        }
        pumpBatch();
    });

    watcher->setFuture(QtConcurrent::run([tracks, cacheDir, skipRecentlyUnavailable]() {
        QVector<Track> pending;
        pending.reserve(qMin(static_cast<int>(tracks.size()), kMaxBatchTracks));
        for (const Track &t : tracks) {
            if (pending.size() >= kMaxBatchTracks)
                break;
            if (t.title.trimmed().isEmpty() || t.artist.trimmed().isEmpty()
                || t.artist == QStringLiteral("Unknown artist")) {
                continue;
            }
            // Fast stat check first before inspecting sidecars or audio tags.
            if (skipRecentlyUnavailable && LyricsParser::wasRecentlyUnavailable(cacheDir, t.path))
                continue;
            if (LyricsParser::hasLocalOrCachedLyrics(t.path, cacheDir))
                continue;
            pending.append(t);
        }
        return pending;
    }));
}

void LyricsFetcher::cancelBatch() {
    if (!m_batchRunning)
        return;
    m_batchCancel = true;
    if (m_batchPreparing) {
        ++m_batchGeneration;
        m_batchPreparing = false;
        finishBatch(true);
        return;
    }
    const QList<QNetworkReply *> replies = m_batchReplies.values();
    for (QNetworkReply *reply : replies)
        reply->abort();
    if (m_inFlight <= 0)
        finishBatch(true);
}

void LyricsFetcher::pumpBatch() {
    if (m_batchCancel) {
        if (m_inFlight <= 0)
            finishBatch(true);
        return;
    }

    while (m_inFlight < kBatchConcurrency && m_nextIndex < m_pending.size()) {
        const Track track = m_pending[m_nextIndex++];
        ++m_report.considered;
        ++m_inFlight;
        queryGetApi(track, true);
    }

    emit batchProgressChanged();
    if (m_inFlight == 0 && m_nextIndex >= m_pending.size())
        finishBatch(false);
}

void LyricsFetcher::completeBatchOne() {
    --m_inFlight;
    ++m_progressCurrent;
    emit batchProgressChanged();
    if (m_batchCancel) {
        if (m_inFlight <= 0)
            finishBatch(true);
        return;
    }
    pumpBatch();
}

void LyricsFetcher::finishBatch(bool wasCanceled) {
    if (!m_batchRunning)
        return;
    m_batchRunning = false;
    m_batchCancel = false;
    m_batchReplies.clear();
    m_inFlight = 0;
    emit batchProgressChanged();
    emit batchFinished(m_report, wasCanceled);
}

void LyricsFetcher::queryGetApi(const Track &track, bool isBatch) {
    const QString artist = ArtworkFetcher::primaryArtist(track.artist);
    const QString title = cleanTrackTitle(track.title);
    if (artist.isEmpty() || artist == QStringLiteral("Unknown artist") || title.isEmpty()) {
        if (isBatch) {
            ++m_report.unavailable;
            completeBatchOne();
        } else {
            finishSingle(track.id, false, false);
        }
        return;
    }

    QUrl url(QStringLiteral("https://lrclib.net/api/get"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("track_name"), title);
    query.addQueryItem(QStringLiteral("artist_name"), artist);
    if (!track.album.isEmpty() && track.album != QStringLiteral("Unknown album"))
        query.addQueryItem(QStringLiteral("album_name"), ArtworkFetcher::cleanAlbumTitle(track.album));
    if (track.durationSeconds > 0)
        query.addQueryItem(QStringLiteral("duration"), QString::number(track.durationSeconds));
    url.setQuery(query);

    QNetworkRequest req = NetGuard::prepareRequest(url, 9000);

    QNetworkReply *reply = network().get(req);
    NetGuard::enforceRedirectPolicy(reply, [](const QUrl &u) {
        return NetGuard::isAllowedApiUrl(u, {QStringLiteral("lrclib.net")});
    });
    NetGuard::enforceResponseSizeCap(reply, NetGuard::kMaxJsonResponseBytes);
    if (isBatch)
        m_batchReplies.insert(reply);
    else
        m_singleReply = reply;

    connect(reply, &QNetworkReply::finished, this, [this, reply, track, isBatch] {
        if (isBatch)
            m_batchReplies.remove(reply);
        else if (m_singleReply == reply)
            m_singleReply = nullptr;
        reply->deleteLater();

        if ((isBatch && m_batchCancel) || (!isBatch && m_singleTrackId != track.id)) {
            if (isBatch)
                completeBatchOne();
            return;
        }

        if (reply->error() == QNetworkReply::NoError) {
            bool overflow = false;
            const QByteArray payload = NetGuard::readBounded(reply, NetGuard::kMaxJsonResponseBytes, &overflow);
            const QJsonObject obj = overflow ? QJsonObject{} : QJsonDocument::fromJson(payload).object();
            const QString synced = obj.value(QStringLiteral("syncedLyrics")).toString().trimmed();
            const QString plain = obj.value(QStringLiteral("plainLyrics")).toString().trimmed();
            if (!synced.isEmpty() || !plain.isEmpty()) {
                const bool isSynced = !synced.isEmpty();
                const QString text = isSynced ? synced : plain;
                const bool saved = LyricsParser::saveCachedLyrics(m_cacheDir, track.path, text);
                if (isBatch) {
                    if (saved)
                        isSynced ? ++m_report.syncedFound : ++m_report.plainFound;
                    else
                        ++m_report.failed;
                    completeBatchOne();
                } else {
                    finishSingle(track.id, saved, isSynced);
                }
                return;
            }
            if (obj.value(QStringLiteral("instrumental")).toBool()) {
                LyricsParser::markLyricsUnavailable(m_cacheDir, track.path);
                if (isBatch) {
                    ++m_report.unavailable;
                    completeBatchOne();
                } else {
                    finishSingle(track.id, false, false);
                }
                return;
            }
        }

        // Exact /api/get missed (e.g. album or duration differed slightly) -> fallback to /api/search.
        querySearchApi(track, isBatch);
    });
}

void LyricsFetcher::querySearchApi(const Track &track, bool isBatch) {
    if ((isBatch && m_batchCancel) || (!isBatch && m_singleTrackId != track.id)) {
        if (isBatch)
            completeBatchOne();
        return;
    }

    const QString artist = ArtworkFetcher::primaryArtist(track.artist);
    const QString title = cleanTrackTitle(track.title);

    QUrl url(QStringLiteral("https://lrclib.net/api/search"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), artist + QLatin1Char(' ') + title);
    url.setQuery(query);

    QNetworkRequest req = NetGuard::prepareRequest(url, 9000);

    QNetworkReply *reply = network().get(req);
    NetGuard::enforceRedirectPolicy(reply, [](const QUrl &u) {
        return NetGuard::isAllowedApiUrl(u, {QStringLiteral("lrclib.net")});
    });
    NetGuard::enforceResponseSizeCap(reply, NetGuard::kMaxJsonResponseBytes);
    if (isBatch)
        m_batchReplies.insert(reply);
    else
        m_singleReply = reply;

    connect(reply, &QNetworkReply::finished, this, [this, reply, track, isBatch] {
        if (isBatch)
            m_batchReplies.remove(reply);
        else if (m_singleReply == reply)
            m_singleReply = nullptr;
        reply->deleteLater();

        if ((isBatch && m_batchCancel) || (!isBatch && m_singleTrackId != track.id)) {
            if (isBatch)
                completeBatchOne();
            return;
        }

        if (reply->error() != QNetworkReply::NoError) {
            if (isBatch) {
                ++m_report.failed;
                completeBatchOne();
            } else {
                finishSingle(track.id, false, false);
            }
            return;
        }

        bool overflow = false;
        const QByteArray payload = NetGuard::readBounded(reply, NetGuard::kMaxJsonResponseBytes, &overflow);
        const QJsonArray arr = overflow ? QJsonArray{} : QJsonDocument::fromJson(payload).array();
        QVector<QVariantMap> candidates;
        candidates.reserve(arr.size());
        for (const QJsonValue &v : arr)
            candidates.append(v.toObject().toVariantMap());

        bool synced = false;
        const QString text = selectBestCandidate(candidates, track, &synced);
        if (!text.isEmpty() && LyricsParser::saveCachedLyrics(m_cacheDir, track.path, text)) {
            if (isBatch) {
                synced ? ++m_report.syncedFound : ++m_report.plainFound;
                completeBatchOne();
            } else {
                finishSingle(track.id, true, synced);
            }
        } else {
            LyricsParser::markLyricsUnavailable(m_cacheDir, track.path);
            if (isBatch) {
                ++m_report.unavailable;
                completeBatchOne();
            } else {
                finishSingle(track.id, false, false);
            }
        }
    });
}
