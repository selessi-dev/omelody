#include "mixengine.h"

#include <sqlite3.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace MixEngine {

namespace {

constexpr qint64 kSecondsPerDay = 86400;
constexpr qint64 kWindow30Days = 30 * kSecondsPerDay;
constexpr qint64 kWindow90Days = 90 * kSecondsPerDay;

// Eligibility constants from docs/discover/ALGORITHMIC_MIXES.md
constexpr int kSupermixMinTracks = 15;
constexpr int kSupermixMinDistinctPlayed = 5;
constexpr qint64 kSupermixMinListenedMs = 15LL * 60 * 1000; // 900,000 ms

constexpr int kReplayMinDistinctPlayed = 10;
constexpr qint64 kReplayMinListenedMs = 30LL * 60 * 1000; // 1,800,000 ms
constexpr int kReplayMinRecordedPlays = 15;

constexpr int kDiscoverMinTracks = 25;
constexpr int kDiscoverMinUnderplayed = 10;
constexpr qint64 kDiscoverMinListenedMs = 10LL * 60 * 1000; // 600,000 ms
constexpr int kDiscoverMinTasteAnchors = 5;

constexpr double kAffinitySmoothing = 3.0;

qint64 safeSubtract(qint64 a, qint64 b) {
    if (a < std::numeric_limits<qint64>::min() + b)
        return std::numeric_limits<qint64>::min();
    return a - b;
}

struct SplitMix64 {
    quint64 state;
    explicit SplitMix64(quint64 seed) : state(seed ^ UINT64_C(0x6a09e667f3bcc909)) {}
    quint64 next() {
        state += UINT64_C(0x9e3779b97f4a7c15);
        quint64 z = state;
        z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
        z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
        return z ^ (z >> 31);
    }
    double nextUnit() {
        return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0);
    }
};

// Deterministic per-track jitter in [0, 1) keyed by (seed, trackId).
double seededJitter(quint64 seed, qint64 trackId) {
    quint64 x = seed ^ (static_cast<quint64>(trackId) * UINT64_C(0x9e3779b97f4a7c15));
    x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
    x ^= x >> 31;
    return static_cast<double>(x >> 11) * (1.0 / 9007199254740992.0);
}

struct TrackRecord {
    qint64 id = 0;
    QString titleKey;
    QString artist;
    QString artistKey;
    QString albumKey;
    QString genre; // exact stored string
    int year = 0;
    int playCount = 0;
    qint64 lastPlayedAt = 0;
    bool hasLastPlayed = false;
    bool isFavorite = false;

    // Aggregated from play_history
    int totalHistoryPlays = 0;
    int plays30d = 0;
    int plays31To90d = 0;
    int playsOlder = 0;
    int completedAll = 0;
    int completed90d = 0;
    int skipped90d = 0;
    int skipped30d = 0;
    qint64 latestHistoryAt = 0;
};

struct AffinityAccumulator {
    double score = 0.0;
    double events = 0.0;
    QString displayName;
};

struct LibrarySnapshot {
    QVector<TrackRecord> tracks;
    QHash<qint64, int> indexById;

    // Eligibility summary metrics (non-excluded library + play_history)
    int totalTracks = 0;
    int distinctPlayedTracks = 0;
    int underplayedTracks = 0;
    int tasteAnchorTracks = 0;
    qint64 totalListenedMs = 0;
    int totalRecordedPlays = 0;

    // Layer 1 smoothed affinities (90d rolling window + favorite baseline)
    QHash<QString, double> genreAffinity;
    QHash<QString, double> artistAffinity;
    QHash<QString, QString> artistDisplayName;
    QString topPreferredGenre;
    QString topPreferredArtist;
    QSet<QString> recentCompletedGenres;
    QSet<QString> recentCompletedArtists;
};

bool loadSnapshot(sqlite3 *db, qint64 nowSeconds, LibrarySnapshot &snap, QString *error) {
    if (error)
        error->clear();
    if (!db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return false;
    }

    const qint64 cutoff30 = safeSubtract(nowSeconds, kWindow30Days);
    const qint64 cutoff90 = safeSubtract(nowSeconds, kWindow90Days);

    // 1. Load all non-excluded tracks with favorite status in a single pass.
    {
        sqlite3_stmt *stmt = nullptr;
        const char *sql =
            "SELECT t.id, COALESCE(t.artist, ''), COALESCE(t.genre, ''), COALESCE(t.year, 0), "
            "       t.play_count, t.last_played_at, "
            "       CASE WHEN f.track_id IS NOT NULL THEN 1 ELSE 0 END, "
            "       COALESCE(t.album, ''), COALESCE(t.title, '') "
            "FROM tracks t "
            "LEFT JOIN favorites f ON f.track_id = t.id "
            "WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = t.path)";
        int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr);
        if (rc != SQLITE_OK) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(db));
            return false;
        }
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            TrackRecord rec;
            rec.id = sqlite3_column_int64(stmt, 0);
            if (const auto *a = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1)))
                rec.artist = QString::fromUtf8(a, sqlite3_column_bytes(stmt, 1));
            rec.artistKey = normalizeArtistKey(rec.artist);
            if (const auto *g = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 2)))
                rec.genre = QString::fromUtf8(g, sqlite3_column_bytes(stmt, 2));
            rec.year = sqlite3_column_int(stmt, 3);
            rec.playCount = sqlite3_column_int(stmt, 4);
            if (sqlite3_column_type(stmt, 5) != SQLITE_NULL) {
                rec.hasLastPlayed = true;
                rec.lastPlayedAt = sqlite3_column_int64(stmt, 5);
            }
            rec.isFavorite = sqlite3_column_int(stmt, 6) != 0;
            if (const auto *alb = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 7)))
                rec.albumKey = normalizeArtistKey(QString::fromUtf8(alb, sqlite3_column_bytes(stmt, 7)));
            if (const auto *ttl = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 8)))
                rec.titleKey = normalizeArtistKey(QString::fromUtf8(ttl, sqlite3_column_bytes(stmt, 8)));

            const int idx = static_cast<int>(snap.tracks.size());
            snap.indexById.insert(rec.id, idx);
            snap.tracks.append(std::move(rec));
        }
        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(db));
            return false;
        }
    }

    snap.totalTracks = static_cast<int>(snap.tracks.size());

    // 2. Single sequential scan over play_history (avoids SQLite temp B-tree sort and random index lookups).
    {
        sqlite3_stmt *stmt = nullptr;
        const char *sql = "SELECT track_id, played_at, listened_ms, outcome FROM play_history";
        int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr);
        if (rc != SQLITE_OK) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(db));
            return false;
        }
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            ++snap.totalRecordedPlays;
            if (sqlite3_column_type(stmt, 2) != SQLITE_NULL)
                snap.totalListenedMs += qMax(qint64(0), sqlite3_column_int64(stmt, 2));

            const qint64 trackId = sqlite3_column_int64(stmt, 0);
            const auto it = snap.indexById.constFind(trackId);
            if (it == snap.indexById.constEnd())
                continue; // Excluded or deleted track; excluded before scoring and limits.

            TrackRecord &tr = snap.tracks[it.value()];
            ++tr.totalHistoryPlays;

            const qint64 playedAt = sqlite3_column_int64(stmt, 1);
            const bool inFuture = playedAt > nowSeconds;
            const bool in30d = !inFuture && playedAt >= cutoff30;
            const bool in31To90d = !inFuture && playedAt >= cutoff90 && playedAt < cutoff30;
            const bool in90d = in30d || in31To90d;

            if (in30d)
                ++tr.plays30d;
            else if (in31To90d)
                ++tr.plays31To90d;
            else if (!inFuture)
                ++tr.playsOlder;

            if (!inFuture && playedAt > tr.latestHistoryAt)
                tr.latestHistoryAt = playedAt;

            if (sqlite3_column_type(stmt, 3) != SQLITE_NULL) {
                const auto *raw = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 3));
                const int len = sqlite3_column_bytes(stmt, 3);
                if (raw && len == 9 && std::char_traits<char>::compare(raw, "completed", 9) == 0) {
                    ++tr.completedAll;
                    if (in90d)
                        ++tr.completed90d;
                } else if (raw && len == 7 && std::char_traits<char>::compare(raw, "skipped", 7) == 0) {
                    if (in90d)
                        ++tr.skipped90d;
                    if (in30d)
                        ++tr.skipped30d;
                }
            }
        }
        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(db));
            return false;
        }
    }

    // 3. Compute eligibility counts and Layer 1 historical affinity (90-day rolling window + favorite baseline).
    QHash<QString, AffinityAccumulator> genreAcc;
    QHash<QString, AffinityAccumulator> artistAcc;

    for (const TrackRecord &tr : snap.tracks) {
        if (tr.playCount > 0 || tr.totalHistoryPlays > 0)
            ++snap.distinctPlayedTracks;
        if (tr.playCount <= 2)
            ++snap.underplayedTracks;
        if (tr.isFavorite || tr.completedAll > 0)
            ++snap.tasteAnchorTracks;

        if (tr.completed90d > 0) {
            if (!tr.genre.isEmpty())
                snap.recentCompletedGenres.insert(tr.genre);
            if (!tr.artistKey.isEmpty())
                snap.recentCompletedArtists.insert(tr.artistKey);
        }

        const double trackScore = (tr.completed90d * 1.0) - (tr.skipped90d * 0.75) + (tr.isFavorite ? 0.5 : 0.0);
        const double trackEvents = static_cast<double>(tr.completed90d + tr.skipped90d) + (tr.isFavorite ? 1.0 : 0.0);

        if (!tr.genre.isEmpty() && trackEvents > 0.0) {
            auto &acc = genreAcc[tr.genre];
            acc.score += trackScore;
            acc.events += trackEvents;
            if (acc.displayName.isEmpty())
                acc.displayName = tr.genre;
        }
        if (!tr.artistKey.isEmpty()) {
            if (!snap.artistDisplayName.contains(tr.artistKey))
                snap.artistDisplayName.insert(tr.artistKey, tr.artist.trimmed());
            if (trackEvents > 0.0) {
                auto &acc = artistAcc[tr.artistKey];
                acc.score += trackScore;
                acc.events += trackEvents;
                if (acc.displayName.isEmpty())
                    acc.displayName = tr.artist.trimmed();
            }
        }
    }

    double bestGenreAff = 0.0;
    for (auto it = genreAcc.cbegin(); it != genreAcc.cend(); ++it) {
        const double aff = it.value().score / (it.value().events + kAffinitySmoothing);
        snap.genreAffinity.insert(it.key(), aff);
        if (aff > bestGenreAff || (aff == bestGenreAff && aff > 0.0 && it.key() < snap.topPreferredGenre)) {
            bestGenreAff = aff;
            snap.topPreferredGenre = it.key();
        }
    }

    double bestArtistAff = 0.0;
    for (auto it = artistAcc.cbegin(); it != artistAcc.cend(); ++it) {
        const double aff = it.value().score / (it.value().events + kAffinitySmoothing);
        snap.artistAffinity.insert(it.key(), aff);
        if (aff > bestArtistAff || (aff == bestArtistAff && aff > 0.0 && it.value().displayName < snap.topPreferredArtist)) {
            bestArtistAff = aff;
            snap.topPreferredArtist = it.value().displayName;
        }
    }

    return true;
}

MixEligibility buildEligibility(const LibrarySnapshot &snap, MixKind kind) {
    MixEligibility e;
    e.kind = kind;
    e.currentTracks = snap.totalTracks;
    e.currentListenedMs = snap.totalListenedMs;
    e.currentPlays = snap.totalRecordedPlays;

    switch (kind) {
    case MixKind::Supermix: {
        e.requiredTracks = kSupermixMinTracks;
        e.currentSecondary = snap.distinctPlayedTracks;
        e.requiredSecondary = kSupermixMinDistinctPlayed;
        e.requiredListenedMs = kSupermixMinListenedMs;
        const bool hasTracks = snap.totalTracks >= kSupermixMinTracks;
        const bool hasListening = snap.distinctPlayedTracks >= kSupermixMinDistinctPlayed
                                  || snap.totalListenedMs >= kSupermixMinListenedMs;
        e.eligible = hasTracks && hasListening;
        if (!hasTracks)
            e.unlockHintKey = QStringLiteral("need_tracks");
        else if (!hasListening)
            e.unlockHintKey = QStringLiteral("need_listening");
        break;
    }
    case MixKind::Replay: {
        e.currentTracks = snap.distinctPlayedTracks;
        e.requiredTracks = kReplayMinDistinctPlayed;
        e.currentSecondary = snap.totalRecordedPlays;
        e.requiredSecondary = kReplayMinRecordedPlays;
        e.requiredListenedMs = kReplayMinListenedMs;
        e.requiredPlays = kReplayMinRecordedPlays;
        const bool hasDistinct = snap.distinctPlayedTracks >= kReplayMinDistinctPlayed;
        const bool hasDepth = snap.totalListenedMs >= kReplayMinListenedMs
                              || snap.totalRecordedPlays >= kReplayMinRecordedPlays;
        e.eligible = hasDistinct && hasDepth;
        if (!hasDistinct)
            e.unlockHintKey = QStringLiteral("need_played_tracks");
        else if (!hasDepth)
            e.unlockHintKey = QStringLiteral("need_replay_depth");
        break;
    }
    case MixKind::Discover: {
        e.requiredTracks = kDiscoverMinTracks;
        e.currentSecondary = snap.underplayedTracks;
        e.requiredSecondary = kDiscoverMinUnderplayed;
        e.requiredListenedMs = kDiscoverMinListenedMs;
        e.requiredPlays = kDiscoverMinTasteAnchors;
        const bool hasTracks = snap.totalTracks >= kDiscoverMinTracks;
        const bool hasUnderplayed = snap.underplayedTracks >= kDiscoverMinUnderplayed;
        const bool hasTaste = snap.totalListenedMs >= kDiscoverMinListenedMs
                              || snap.tasteAnchorTracks >= kDiscoverMinTasteAnchors;
        e.eligible = hasTracks && hasUnderplayed && hasTaste;
        if (!hasTracks)
            e.unlockHintKey = QStringLiteral("need_tracks");
        else if (!hasUnderplayed)
            e.unlockHintKey = QStringLiteral("need_underplayed");
        else if (!hasTaste)
            e.unlockHintKey = QStringLiteral("need_taste_profile");
        break;
    }
    }
    return e;
}

struct AvoidedSet {
    QSet<QString> genres;
    QSet<QString> artists;
    QString primaryAvoidedTopic;
    bool steeredByArtist = false;

    bool isActive() const { return !genres.isEmpty() || !artists.isEmpty(); }
    bool isAvoided(const TrackRecord &tr) const {
        if (!genres.isEmpty() && !tr.genre.isEmpty() && genres.contains(tr.genre))
            return true;
        if (!artists.isEmpty() && !tr.artistKey.isEmpty() && artists.contains(tr.artistKey))
            return true;
        return false;
    }
};

AvoidedSet computeAvoided(const SessionFeedback &feedback, const LibrarySnapshot &snap) {
    AvoidedSet avoided;
    int maxGenreSkips = 0;
    for (auto it = feedback.genreSkips.cbegin(); it != feedback.genreSkips.cend(); ++it) {
        if (!it.key().isEmpty() && it.value() >= kSessionSkipThreshold) {
            avoided.genres.insert(it.key());
            if (it.value() > maxGenreSkips || (it.value() == maxGenreSkips && it.key() < avoided.primaryAvoidedTopic)) {
                maxGenreSkips = it.value();
                avoided.primaryAvoidedTopic = it.key();
            }
        }
    }
    if (avoided.genres.isEmpty()) {
        int maxArtistSkips = 0;
        for (auto it = feedback.artistSkips.cbegin(); it != feedback.artistSkips.cend(); ++it) {
            if (!it.key().isEmpty() && it.value() >= kSessionSkipThreshold) {
                avoided.artists.insert(it.key());
                const QString display = snap.artistDisplayName.value(it.key(), it.key());
                if (it.value() > maxArtistSkips || (it.value() == maxArtistSkips && display < avoided.primaryAvoidedTopic)) {
                    maxArtistSkips = it.value();
                    avoided.primaryAvoidedTopic = display;
                }
            }
        }
        if (!avoided.artists.isEmpty())
            avoided.steeredByArtist = true;
    }
    return avoided;
}

QString trackIdentityKey(const TrackRecord &tr) {
    if (tr.titleKey.isEmpty())
        return {};
    return tr.titleKey + QChar(0x1f) + tr.artistKey;
}

QString findPreferredTopic(const LibrarySnapshot &snap, const SessionFeedback &feedback,
                           const AvoidedSet &avoided, bool preferArtist) {
    if (!preferArtist) {
        QString bestGenre;
        double bestAff = 0.0;
        for (auto it = snap.genreAffinity.cbegin(); it != snap.genreAffinity.cend(); ++it) {
            if (it.value() <= 0.0)
                continue;
            if (avoided.genres.contains(it.key()))
                continue;
            if (feedback.genreSkips.value(it.key(), 0) > 0)
                continue;
            if (it.value() > bestAff || (it.value() == bestAff && it.key() < bestGenre)) {
                bestAff = it.value();
                bestGenre = it.key();
            }
        }
        // Keep topic types consistent (genre vs genre); never pair an avoided genre with an artist fallback.
        return bestGenre;
    }

    QString bestArtist;
    double bestAff = 0.0;
    for (auto it = snap.artistAffinity.cbegin(); it != snap.artistAffinity.cend(); ++it) {
        if (it.value() <= 0.0)
            continue;
        if (avoided.artists.contains(it.key()))
            continue;
        if (feedback.artistSkips.value(it.key(), 0) > 0)
            continue;
        const QString display = snap.artistDisplayName.value(it.key(), it.key());
        if (it.value() > bestAff || (it.value() == bestAff && display < bestArtist)) {
            bestAff = it.value();
            bestArtist = display;
        }
    }
    return bestArtist;
}

struct ScoredCandidate {
    int trackIndex = -1;
    double score = 0.0;
    qint64 tieId = 0;
};

void sortScoredDesc(QVector<ScoredCandidate> &list) {
    std::sort(list.begin(), list.end(), [](const ScoredCandidate &a, const ScoredCandidate &b) {
        if (a.score != b.score)
            return a.score > b.score;
        return a.tieId < b.tieId;
    });
}

// Reorders selected track indices in-place to eliminate consecutive same-artist tracks
// while preserving overall ranking as closely as possible.
void enforceNoConsecutiveArtists(QVector<int> &selected, const LibrarySnapshot &snap,
                                 const QString &precedingArtistKey = QString()) {
    const int n = static_cast<int>(selected.size());
    for (int i = 0; i < n; ++i) {
        const QString prevArtist = (i == 0) ? precedingArtistKey : snap.tracks[selected[i - 1]].artistKey;
        const QString curArtist = snap.tracks[selected[i]].artistKey;
        if (prevArtist.isEmpty() || curArtist.isEmpty() || curArtist != prevArtist)
            continue;
        // Find the nearest later element with a different artist.
        int swapIdx = -1;
        for (int j = i + 1; j < n; ++j) {
            const QString candArtist = snap.tracks[selected[j]].artistKey;
            if (candArtist.isEmpty() || candArtist != prevArtist) {
                swapIdx = j;
                break;
            }
        }
        if (swapIdx != -1) {
            const int moved = selected[swapIdx];
            selected.removeAt(swapIdx);
            selected.insert(i, moved);
        }
    }
}

// Removes any remaining consecutive same-artist violations if swapping wasn't possible
// (e.g. tail all same artist). Only drops when strict separation is impossible.
void dropRemainingConsecutiveDuplicates(QVector<int> &selected, const LibrarySnapshot &snap,
                                        const QString &precedingArtistKey = QString()) {
    QVector<int> cleaned;
    cleaned.reserve(selected.size());
    QString lastArtist = precedingArtistKey;
    for (int idx : selected) {
        const QString cur = snap.tracks[idx].artistKey;
        if (!lastArtist.isEmpty() && !cur.isEmpty() && cur == lastArtist)
            continue;
        cleaned.append(idx);
        lastArtist = cur;
    }
    selected = std::move(cleaned);
}

int maxArtistCapForKind(MixKind kind) {
    return kind == MixKind::Replay ? 3 : 2;
}

double trackTasteAffinity(const TrackRecord &tr, const LibrarySnapshot &snap,
                          const SessionFeedback &feedback) {
    double aff = 0.0;
    if (!tr.genre.isEmpty())
        aff += snap.genreAffinity.value(tr.genre, 0.0) * 1.4;
    if (!tr.artistKey.isEmpty())
        aff += snap.artistAffinity.value(tr.artistKey, 0.0) * 1.1;
    // Mild session penalty for a single skip (before threshold triggers full exclusion).
    if (!tr.genre.isEmpty() && feedback.genreSkips.value(tr.genre, 0) > 0)
        aff -= 0.4 * feedback.genreSkips.value(tr.genre, 0);
    if (!tr.artistKey.isEmpty() && feedback.artistSkips.value(tr.artistKey, 0) > 0)
        aff -= 0.4 * feedback.artistSkips.value(tr.artistKey, 0);
    return aff;
}

bool tryPickNext(const QVector<ScoredCandidate> &pool, int &cursor,
                 const LibrarySnapshot &snap,
                 const QSet<qint64> &usedIds,
                 const QSet<QString> &usedTitleKeys,
                 const QHash<QString, int> &artistCounts,
                 int maxPerArtist,
                 const QString &lastArtistKey,
                 int *pickedIdx) {
    // Prefer a candidate that does not repeat lastArtistKey, duplicates, and respects artist cap.
    int fallbackPos = -1;
    for (int i = cursor; i < pool.size(); ++i) {
        const int idx = pool[i].trackIndex;
        const TrackRecord &tr = snap.tracks[idx];
        if (usedIds.contains(tr.id))
            continue;
        const QString idKey = trackIdentityKey(tr);
        if (!idKey.isEmpty() && usedTitleKeys.contains(idKey))
            continue;
        if (!tr.artistKey.isEmpty() && artistCounts.value(tr.artistKey, 0) >= maxPerArtist)
            continue;
        if (!lastArtistKey.isEmpty() && !tr.artistKey.isEmpty() && tr.artistKey == lastArtistKey) {
            if (fallbackPos == -1)
                fallbackPos = i;
            continue;
        }
        *pickedIdx = idx;
        if (i == cursor)
            ++cursor;
        return true;
    }
    if (fallbackPos != -1) {
        *pickedIdx = pool[fallbackPos].trackIndex;
        return true;
    }
    return false;
}

MixResult generateSupermix(const LibrarySnapshot &snap, qint64 nowSeconds, quint64 seed,
                           const SessionFeedback &feedback, int targetSize) {
    MixResult res;
    res.kind = MixKind::Supermix;
    res.eligibility = buildEligibility(snap, MixKind::Supermix);
    if (!res.eligibility.eligible || targetSize <= 0)
        return res;

    const AvoidedSet avoided = computeAvoided(feedback, snap);
    const qint64 cutoff30 = safeSubtract(nowSeconds, kWindow30Days);

    QVector<ScoredCandidate> corePool;
    QVector<ScoredCandidate> momentumPool;
    QVector<ScoredCandidate> discoveryPool;
    QVector<ScoredCandidate> fallbackPool;

    for (int i = 0; i < snap.tracks.size(); ++i) {
        const TrackRecord &tr = snap.tracks[i];
        if (feedback.skippedTrackIds.contains(tr.id) || avoided.isAvoided(tr))
            continue;

        const double jitter = seededJitter(seed, tr.id) * 0.25;
        const double aff = trackTasteAffinity(tr, snap, feedback);
        const double skipRatio30 = tr.plays30d > 0 ? static_cast<double>(tr.skipped30d) / tr.plays30d : 0.0;

        // Bucket 1 (~40%): Core / Comfort (favorites and high-completion tracks with low recent skip ratio).
        if ((tr.isFavorite || tr.completedAll > 0) && skipRatio30 < 0.5) {
            double score = (tr.isFavorite ? 3.0 : 0.0)
                           + std::min(5.0, tr.completedAll * 1.2)
                           + (tr.completed90d * 0.6)
                           - (tr.skipped30d * 1.5)
                           + aff + jitter;
            corePool.append({i, score, tr.id});
        }

        // Bucket 2 (~35%): Current Momentum (played in last 30d, or other tracks by recently completed artists/genres).
        const bool matchesRecentGenre = !tr.genre.isEmpty() && snap.recentCompletedGenres.contains(tr.genre);
        const bool matchesRecentArtist = !tr.artistKey.isEmpty() && snap.recentCompletedArtists.contains(tr.artistKey);
        if (tr.plays30d > 0 || matchesRecentGenre || matchesRecentArtist) {
            double score = (tr.plays30d * 1.5)
                           + (tr.completed90d * 1.0)
                           + (matchesRecentArtist ? 1.4 : 0.0)
                           + (matchesRecentGenre ? 1.0 : 0.0)
                           - (tr.skipped30d * 1.5)
                           + aff + jitter;
            momentumPool.append({i, score, tr.id});
        }

        // Bucket 3 (~25%): Discovery / Rediscovery (underplayed play_count <= 2 or forgotten favorites > 30d).
        const bool isForgottenFav = tr.isFavorite && tr.hasLastPlayed && tr.lastPlayedAt < cutoff30;
        if (tr.playCount <= 2 || isForgottenFav) {
            double score = (isForgottenFav ? 2.5 : 0.5)
                           + (aff * 1.6)
                           + (tr.playCount == 0 ? 0.3 : 0.0)
                           + jitter;
            discoveryPool.append({i, score, tr.id});
        }

        // General fallback pool to ensure we can fill targetSize when buckets overlap.
        fallbackPool.append({i, aff + (tr.isFavorite ? 1.0 : 0.0) + jitter, tr.id});
    }

    sortScoredDesc(corePool);
    sortScoredDesc(momentumPool);
    sortScoredDesc(discoveryPool);
    sortScoredDesc(fallbackPool);

    const int coreQuota = static_cast<int>(std::round(targetSize * 0.40));
    const int momentumQuota = static_cast<int>(std::round(targetSize * 0.35));
    const int discoveryQuota = qMax(0, targetSize - coreQuota - momentumQuota);
    const int maxPerArtist = maxArtistCapForKind(MixKind::Supermix);

    QVector<int> selected;
    selected.reserve(targetSize);
    QSet<qint64> usedIds;
    QSet<QString> usedTitleKeys;
    QHash<QString, int> artistCounts;
    int coreUsed = 0, momentumUsed = 0, discoveryUsed = 0;
    int coreCur = 0, momentumCur = 0, discoveryCur = 0, fallbackCur = 0;

    auto commitIdx = [&](int idx) {
        const TrackRecord &tr = snap.tracks[idx];
        selected.append(idx);
        usedIds.insert(tr.id);
        const QString idKey = trackIdentityKey(tr);
        if (!idKey.isEmpty())
            usedTitleKeys.insert(idKey);
        if (!tr.artistKey.isEmpty())
            artistCounts[tr.artistKey] = artistCounts.value(tr.artistKey, 0) + 1;
    };

    // Interleave Core -> Momentum -> Discovery in round-robin until quotas or pools are exhausted.
    bool progress = true;
    while (selected.size() < targetSize && progress) {
        progress = false;
        const auto pickBucket = [&](const QVector<ScoredCandidate> &pool, int &cur, int &used, int quota) {
            if (selected.size() >= targetSize || used >= quota)
                return;
            const QString lastArtist = selected.isEmpty() ? QString() : snap.tracks[selected.last()].artistKey;
            int idx = -1;
            if (tryPickNext(pool, cur, snap, usedIds, usedTitleKeys, artistCounts, maxPerArtist, lastArtist, &idx)) {
                commitIdx(idx);
                ++used;
                progress = true;
            }
        };
        pickBucket(corePool, coreCur, coreUsed, coreQuota);
        pickBucket(momentumPool, momentumCur, momentumUsed, momentumQuota);
        pickBucket(discoveryPool, discoveryCur, discoveryUsed, discoveryQuota);
    }

    // Rollover remaining slots from any bucket, then fallbackPool.
    const QVector<ScoredCandidate> *rolloverPools[] = {&corePool, &momentumPool, &discoveryPool, &fallbackPool};
    int *rolloverCurs[] = {&coreCur, &momentumCur, &discoveryCur, &fallbackCur};
    for (int p = 0; p < 4 && selected.size() < targetSize; ++p) {
        while (selected.size() < targetSize) {
            const QString lastArtist = selected.isEmpty() ? QString() : snap.tracks[selected.last()].artistKey;
            int idx = -1;
            if (!tryPickNext(*rolloverPools[p], *rolloverCurs[p], snap, usedIds, usedTitleKeys, artistCounts, maxPerArtist, lastArtist, &idx))
                break;
            commitIdx(idx);
        }
    }

    enforceNoConsecutiveArtists(selected, snap);
    dropRemainingConsecutiveDuplicates(selected, snap);

    const int minRequired = qMin(kMinPlayableMixSize, targetSize);
    if (selected.size() < minRequired) {
        res.eligible = false;
        res.eligibility.eligible = false;
        res.eligibility.unlockHintKey = QStringLiteral("need_more_variety");
        return res;
    }

    res.eligible = true;
    res.trackIds.reserve(selected.size());
    for (int idx : selected)
        res.trackIds.append(snap.tracks[idx].id);

    if (avoided.isActive()) {
        res.reasonKey = avoided.steeredByArtist ? QStringLiteral("adapted_artist") : QStringLiteral("adapted_genre");
        res.avoidedTopic = avoided.primaryAvoidedTopic;
        res.preferredTopic = findPreferredTopic(snap, feedback, avoided, avoided.steeredByArtist);
    } else if (!snap.topPreferredGenre.isEmpty()) {
        res.reasonKey = QStringLiteral("supermix_genre");
        res.primaryTopic = snap.topPreferredGenre;
    } else {
        res.reasonKey = QStringLiteral("supermix_balanced");
    }
    return res;
}

MixResult generateReplayMix(const LibrarySnapshot &snap, qint64 /*nowSeconds*/, quint64 seed,
                            const SessionFeedback &feedback, int targetSize) {
    MixResult res;
    res.kind = MixKind::Replay;
    res.eligibility = buildEligibility(snap, MixKind::Replay);
    if (!res.eligibility.eligible || targetSize <= 0)
        return res;

    const AvoidedSet avoided = computeAvoided(feedback, snap);
    QVector<ScoredCandidate> pool;

    for (int i = 0; i < snap.tracks.size(); ++i) {
        const TrackRecord &tr = snap.tracks[i];
        if (tr.playCount <= 0 && tr.totalHistoryPlays <= 0)
            continue;
        if (feedback.skippedTrackIds.contains(tr.id) || avoided.isAvoided(tr))
            continue;

        // Exact spec formula:
        // plays in last 30d (x3.0), 31-90d (x1.5), >90d (x0.5)
        // +1.5 per completed event, +2.0 if favorited, -1.25 per skipped event in last 30d.
        int olderPlays = tr.playsOlder;
        const int recordedWindowSum = tr.plays30d + tr.plays31To90d + tr.playsOlder;
        if (tr.playCount > recordedWindowSum)
            olderPlays += (tr.playCount - recordedWindowSum);

        double score = (tr.plays30d * 3.0)
                       + (tr.plays31To90d * 1.5)
                       + (olderPlays * 0.5)
                       + (tr.completedAll * 1.5)
                       + (tr.isFavorite ? 2.0 : 0.0)
                       - (tr.skipped30d * 1.25);

        // Mild tie-breaker jitter so refreshing produces subtle variation among tied scores
        // without overturning strong ranking differences.
        score += seededJitter(seed, tr.id) * 0.05;
        pool.append({i, score, tr.id});
    }

    sortScoredDesc(pool);

    const int maxPerArtist = maxArtistCapForKind(MixKind::Replay);
    QVector<int> selected;
    selected.reserve(targetSize);
    QSet<qint64> usedIds;
    QSet<QString> usedTitleKeys;
    QHash<QString, int> artistCounts;
    int cur = 0;

    while (selected.size() < targetSize) {
        const QString lastArtist = selected.isEmpty() ? QString() : snap.tracks[selected.last()].artistKey;
        int idx = -1;
        if (!tryPickNext(pool, cur, snap, usedIds, usedTitleKeys, artistCounts, maxPerArtist, lastArtist, &idx))
            break;
        const TrackRecord &tr = snap.tracks[idx];
        selected.append(idx);
        usedIds.insert(tr.id);
        const QString idKey = trackIdentityKey(tr);
        if (!idKey.isEmpty())
            usedTitleKeys.insert(idKey);
        if (!tr.artistKey.isEmpty())
            artistCounts[tr.artistKey] = artistCounts.value(tr.artistKey, 0) + 1;
    }

    enforceNoConsecutiveArtists(selected, snap);
    dropRemainingConsecutiveDuplicates(selected, snap);

    const int minRequired = qMin(kMinPlayableMixSize, targetSize);
    if (selected.size() < minRequired) {
        res.eligible = false;
        res.eligibility.eligible = false;
        res.eligibility.unlockHintKey = QStringLiteral("need_more_variety");
        return res;
    }

    res.eligible = true;
    res.trackIds.reserve(selected.size());
    for (int idx : selected)
        res.trackIds.append(snap.tracks[idx].id);

    if (avoided.isActive()) {
        res.reasonKey = avoided.steeredByArtist ? QStringLiteral("adapted_artist") : QStringLiteral("adapted_genre");
        res.avoidedTopic = avoided.primaryAvoidedTopic;
        res.preferredTopic = findPreferredTopic(snap, feedback, avoided, avoided.steeredByArtist);
    } else {
        res.reasonKey = QStringLiteral("replay_rotation");
        res.primaryTopic = snap.topPreferredGenre;
    }
    return res;
}

MixResult generateDiscoverMix(const LibrarySnapshot &snap, qint64 nowSeconds, quint64 seed,
                              const SessionFeedback &feedback, int targetSize) {
    MixResult res;
    res.kind = MixKind::Discover;
    res.eligibility = buildEligibility(snap, MixKind::Discover);
    if (!res.eligibility.eligible || targetSize <= 0)
        return res;

    const AvoidedSet avoided = computeAvoided(feedback, snap);
    const qint64 cutoff90 = safeSubtract(nowSeconds, kWindow90Days);

    QVector<ScoredCandidate> affinityPool;
    QVector<ScoredCandidate> wildcardPool;

    for (int i = 0; i < snap.tracks.size(); ++i) {
        const TrackRecord &tr = snap.tracks[i];
        const bool isUnderplayed = tr.playCount <= 2;
        const bool isLongUnheard = tr.hasLastPlayed && tr.lastPlayedAt < cutoff90;
        if (!isUnderplayed && !isLongUnheard)
            continue;
        if (feedback.skippedTrackIds.contains(tr.id) || avoided.isAvoided(tr))
            continue;

        const double aff = trackTasteAffinity(tr, snap, feedback);
        const double jitter = seededJitter(seed, tr.id) * 0.20;
        const double unplayedBonus = tr.playCount == 0 ? 0.35 : (tr.playCount == 1 ? 0.20 : 0.05);
        const double score = (aff * 2.0) + unplayedBonus - (tr.skipped90d * 1.2) + jitter;

        affinityPool.append({i, score, tr.id});

        // Wildcard exploration pool: seeded random order, mildly penalizing high-skip tracks.
        const double wildScore = seededJitter(seed ^ UINT64_C(0x517cc1b727220a95), tr.id)
                                 - (tr.skipped90d * 0.5);
        wildcardPool.append({i, wildScore, tr.id});
    }

    sortScoredDesc(affinityPool);
    sortScoredDesc(wildcardPool);

    const int affinityQuota = static_cast<int>(std::round(targetSize * 0.80));
    const int wildcardQuota = qMax(0, targetSize - affinityQuota);
    const int maxPerArtist = maxArtistCapForKind(MixKind::Discover);

    QVector<int> selected;
    selected.reserve(targetSize);
    QSet<qint64> usedIds;
    QSet<QString> usedTitleKeys;
    QHash<QString, int> artistCounts;
    QSet<QString> firstTenGenres;
    QSet<QString> firstTenArtists;

    auto commitIdx = [&](int idx) {
        const TrackRecord &tr = snap.tracks[idx];
        selected.append(idx);
        usedIds.insert(tr.id);
        const QString idKey = trackIdentityKey(tr);
        if (!idKey.isEmpty())
            usedTitleKeys.insert(idKey);
        if (!tr.artistKey.isEmpty()) {
            artistCounts[tr.artistKey] = artistCounts.value(tr.artistKey, 0) + 1;
            if (selected.size() <= 10)
                firstTenArtists.insert(tr.artistKey);
        }
        if (!tr.genre.isEmpty() && selected.size() <= 10)
            firstTenGenres.insert(tr.genre);
    };

    // Helper that prefers distinct genres/artists across the first 10 tracks.
    auto pickDiscoverCandidate = [&](const QVector<ScoredCandidate> &pool, int &cur) -> int {
        const bool preferDistinctFirst10 = selected.size() < 10;
        const QString lastArtist = selected.isEmpty() ? QString() : snap.tracks[selected.last()].artistKey;
        if (preferDistinctFirst10) {
            for (int i = cur; i < pool.size(); ++i) {
                const int idx = pool[i].trackIndex;
                const TrackRecord &tr = snap.tracks[idx];
                if (usedIds.contains(tr.id))
                    continue;
                const QString idKey = trackIdentityKey(tr);
                if (!idKey.isEmpty() && usedTitleKeys.contains(idKey))
                    continue;
                if (!tr.artistKey.isEmpty() && artistCounts.value(tr.artistKey, 0) >= maxPerArtist)
                    continue;
                if (!tr.artistKey.isEmpty() && firstTenArtists.contains(tr.artistKey))
                    continue;
                if (!tr.genre.isEmpty() && firstTenGenres.contains(tr.genre))
                    continue;
                if (!lastArtist.isEmpty() && !tr.artistKey.isEmpty() && tr.artistKey == lastArtist)
                    continue;
                if (i == cur)
                    ++cur;
                return idx;
            }
            // Relax genre uniqueness before relaxing artist uniqueness in first 10.
            for (int i = cur; i < pool.size(); ++i) {
                const int idx = pool[i].trackIndex;
                const TrackRecord &tr = snap.tracks[idx];
                if (usedIds.contains(tr.id))
                    continue;
                const QString idKey = trackIdentityKey(tr);
                if (!idKey.isEmpty() && usedTitleKeys.contains(idKey))
                    continue;
                if (!tr.artistKey.isEmpty() && firstTenArtists.contains(tr.artistKey))
                    continue;
                if (!lastArtist.isEmpty() && !tr.artistKey.isEmpty() && tr.artistKey == lastArtist)
                    continue;
                if (i == cur)
                    ++cur;
                return idx;
            }
        }
        int idx = -1;
        if (tryPickNext(pool, cur, snap, usedIds, usedTitleKeys, artistCounts, maxPerArtist, lastArtist, &idx))
            return idx;
        return -1;
    };

    int affinityCur = 0, wildcardCur = 0;
    int affinityUsed = 0, wildcardUsed = 0;

    // Interleave roughly 4 affinity picks per 1 wildcard pick.
    while (selected.size() < targetSize) {
        const bool wantWildcard = wildcardUsed < wildcardQuota
                                  && (affinityUsed >= affinityQuota || (selected.size() % 5 == 4));
        int idx = -1;
        if (wantWildcard) {
            idx = pickDiscoverCandidate(wildcardPool, wildcardCur);
            if (idx != -1) {
                commitIdx(idx);
                ++wildcardUsed;
                continue;
            }
        }
        if (affinityUsed < affinityQuota) {
            idx = pickDiscoverCandidate(affinityPool, affinityCur);
            if (idx != -1) {
                commitIdx(idx);
                ++affinityUsed;
                continue;
            }
        }
        // Rollover to whichever pool still has candidates.
        idx = pickDiscoverCandidate(wildcardPool, wildcardCur);
        if (idx == -1)
            idx = pickDiscoverCandidate(affinityPool, affinityCur);
        if (idx == -1)
            break;
        commitIdx(idx);
    }

    enforceNoConsecutiveArtists(selected, snap);
    dropRemainingConsecutiveDuplicates(selected, snap);

    const int minRequired = qMin(kMinPlayableMixSize, targetSize);
    if (selected.size() < minRequired) {
        res.eligible = false;
        res.eligibility.eligible = false;
        res.eligibility.unlockHintKey = QStringLiteral("need_more_variety");
        return res;
    }

    res.eligible = true;
    res.trackIds.reserve(selected.size());
    for (int idx : selected)
        res.trackIds.append(snap.tracks[idx].id);

    if (avoided.isActive()) {
        res.reasonKey = avoided.steeredByArtist ? QStringLiteral("adapted_artist") : QStringLiteral("adapted_genre");
        res.avoidedTopic = avoided.primaryAvoidedTopic;
        res.preferredTopic = findPreferredTopic(snap, feedback, avoided, avoided.steeredByArtist);
    } else if (!snap.topPreferredGenre.isEmpty()) {
        res.reasonKey = QStringLiteral("discover_genre");
        res.primaryTopic = snap.topPreferredGenre;
    } else {
        res.reasonKey = QStringLiteral("discover_taste");
    }
    return res;
}

} // namespace

QString mixKindId(MixKind kind) {
    switch (kind) {
    case MixKind::Supermix: return QStringLiteral("supermix");
    case MixKind::Replay: return QStringLiteral("replay");
    case MixKind::Discover: return QStringLiteral("discover");
    }
    return QStringLiteral("supermix");
}

bool parseMixKind(const QString &id, MixKind *out) {
    if (id == QStringLiteral("supermix")) {
        if (out) *out = MixKind::Supermix;
        return true;
    }
    if (id == QStringLiteral("replay")) {
        if (out) *out = MixKind::Replay;
        return true;
    }
    if (id == QStringLiteral("discover")) {
        if (out) *out = MixKind::Discover;
        return true;
    }
    return false;
}

QString normalizeArtistKey(const QString &artist) {
    return artist.trimmed().toCaseFolded();
}

QVector<MixEligibility> evaluateEligibility(sqlite3 *db, qint64 nowSeconds, QString *error) {
    LibrarySnapshot snap;
    if (!loadSnapshot(db, nowSeconds, snap, error))
        return {};
    return {
        buildEligibility(snap, MixKind::Supermix),
        buildEligibility(snap, MixKind::Replay),
        buildEligibility(snap, MixKind::Discover),
    };
}

MixEligibility evaluateMixEligibility(sqlite3 *db, MixKind kind, qint64 nowSeconds, QString *error) {
    LibrarySnapshot snap;
    if (!loadSnapshot(db, nowSeconds, snap, error)) {
        MixEligibility empty;
        empty.kind = kind;
        return empty;
    }
    return buildEligibility(snap, kind);
}

MixResult generateMix(sqlite3 *db, MixKind kind, qint64 nowSeconds, quint64 seed,
                      const SessionFeedback &feedback, int targetSize, QString *error) {
    LibrarySnapshot snap;
    if (!loadSnapshot(db, nowSeconds, snap, error)) {
        MixResult empty;
        empty.kind = kind;
        return empty;
    }
    switch (kind) {
    case MixKind::Supermix:
        return generateSupermix(snap, nowSeconds, seed, feedback, targetSize);
    case MixKind::Replay:
        return generateReplayMix(snap, nowSeconds, seed, feedback, targetSize);
    case MixKind::Discover:
        return generateDiscoverMix(snap, nowSeconds, seed, feedback, targetSize);
    }
    return {};
}

QVector<MixResult> generateAllMixes(sqlite3 *db, qint64 nowSeconds, quint64 seed,
                                    const SessionFeedback &feedback, int targetSize, QString *error) {
    LibrarySnapshot snap;
    if (!loadSnapshot(db, nowSeconds, snap, error))
        return {};
    return {
        generateSupermix(snap, nowSeconds, seed, feedback, targetSize),
        generateReplayMix(snap, nowSeconds, seed ^ UINT64_C(0x9e3779b97f4a7c15), feedback, targetSize),
        generateDiscoverMix(snap, nowSeconds, seed ^ UINT64_C(0xbf58476d1ce4e5b9), feedback, targetSize),
    };
}

TailAdaptationResult adaptQueueTail(sqlite3 *db, MixKind kind, qint64 nowSeconds, quint64 seed,
                                    const QVector<qint64> &keptTrackIds,
                                    const QVector<qint64> &currentTailTrackIds,
                                    const SessionFeedback &feedback, QString *error) {
    TailAdaptationResult result;
    result.newTailTrackIds = currentTailTrackIds;

    LibrarySnapshot snap;
    if (!loadSnapshot(db, nowSeconds, snap, error))
        return result;

    const AvoidedSet avoided = computeAvoided(feedback, snap);
    if (!avoided.isActive() || currentTailTrackIds.isEmpty())
        return result;

    QSet<qint64> usedIds;
    QHash<QString, int> artistCounts;
    QString lastKeptArtist;
    int preferredDecade = 0;
    int decadeVotes = 0;

    for (qint64 id : keptTrackIds) {
        usedIds.insert(id);
        const auto it = snap.indexById.constFind(id);
        if (it != snap.indexById.constEnd()) {
            const TrackRecord &tr = snap.tracks[it.value()];
            if (!tr.artistKey.isEmpty()) {
                artistCounts[tr.artistKey] = artistCounts.value(tr.artistKey, 0) + 1;
                lastKeptArtist = tr.artistKey;
            }
            if (tr.year > 1900 && !feedback.skippedTrackIds.contains(tr.id)) {
                preferredDecade += (tr.year / 10) * 10;
                ++decadeVotes;
            }
        }
    }
    if (decadeVotes > 0)
        preferredDecade = ((preferredDecade / decadeVotes) / 10) * 10;

    // 1. Keep surviving unplayed tail tracks that are not excluded, not skipped, and not in avoided genre/artist.
    QSet<QString> usedTitleKeys;
    for (qint64 id : keptTrackIds) {
        const auto it = snap.indexById.constFind(id);
        if (it != snap.indexById.constEnd()) {
            const QString idKey = trackIdentityKey(snap.tracks[it.value()]);
            if (!idKey.isEmpty())
                usedTitleKeys.insert(idKey);
        }
    }
    QVector<int> newTail;
    newTail.reserve(currentTailTrackIds.size());
    QVector<int> removedTailIndices;
    int removedCount = 0;
    for (qint64 id : currentTailTrackIds) {
        const auto it = snap.indexById.constFind(id);
        if (it == snap.indexById.constEnd()) {
            ++removedCount;
            continue;
        }
        const TrackRecord &tr = snap.tracks[it.value()];
        if (usedIds.contains(tr.id) || feedback.skippedTrackIds.contains(tr.id) || avoided.isAvoided(tr)) {
            if (!usedIds.contains(tr.id) && !feedback.skippedTrackIds.contains(tr.id))
                removedTailIndices.append(it.value());
            ++removedCount;
            continue;
        }
        newTail.append(it.value());
        usedIds.insert(tr.id);
        const QString idKey = trackIdentityKey(tr);
        if (!idKey.isEmpty())
            usedTitleKeys.insert(idKey);
        if (!tr.artistKey.isEmpty())
            artistCounts[tr.artistKey] = artistCounts.value(tr.artistKey, 0) + 1;
    }

    if (removedCount == 0) {
        // Nothing in the remaining tail matched the avoided genre/artist.
        return result;
    }

    // 2. Build replacement candidates from preferred genres (positive historical affinity, zero session skips)
    //    with artist + decade proximity fallback for untagged libraries, plus graceful fallback pools so
    //    finite mixes never silently truncate when multiple genres have been skipped.
    QVector<ScoredCandidate> preferredPool;
    QVector<ScoredCandidate> secondaryPool;
    QVector<ScoredCandidate> lowSkipFallbackPool;
    const qint64 cutoff90 = safeSubtract(nowSeconds, kWindow90Days);

    for (int i = 0; i < snap.tracks.size(); ++i) {
        const TrackRecord &tr = snap.tracks[i];
        if (usedIds.contains(tr.id) || feedback.skippedTrackIds.contains(tr.id) || avoided.isAvoided(tr))
            continue;

        // Respect Discover mix pool preference when adapting Discover, but allow secondary fallback.
        const bool isDiscoverCandidate = (tr.playCount <= 2) || (tr.hasLastPlayed && tr.lastPlayedAt < cutoff90);
        const bool isReplayCandidate = (tr.playCount > 0 || tr.totalHistoryPlays > 0);

        const double genreAff = !tr.genre.isEmpty() ? snap.genreAffinity.value(tr.genre, 0.0) : 0.0;
        const double artistAff = !tr.artistKey.isEmpty() ? snap.artistAffinity.value(tr.artistKey, 0.0) : 0.0;
        const int sessionSkips = (tr.genre.isEmpty() ? 0 : feedback.genreSkips.value(tr.genre, 0))
                                 + (tr.artistKey.isEmpty() ? 0 : feedback.artistSkips.value(tr.artistKey, 0));
        const bool zeroSessionSkips = (sessionSkips == 0);

        double score = (genreAff * 2.2) + (artistAff * 1.5)
                       + (tr.isFavorite ? 0.8 : 0.0)
                       + (tr.completed90d * 0.4)
                       - (tr.skipped30d * 1.0)
                       - (sessionSkips * 0.75)
                       + seededJitter(seed, tr.id) * 0.15;

        if (avoided.steeredByArtist && preferredDecade > 0 && tr.year > 1900) {
            const int trackDecade = (tr.year / 10) * 10;
            if (trackDecade == preferredDecade)
                score += 0.6;
            else if (std::abs(trackDecade - preferredDecade) <= 10)
                score += 0.25;
        }

        if (kind == MixKind::Discover && isDiscoverCandidate)
            score += 0.5;
        else if (kind == MixKind::Replay && isReplayCandidate)
            score += 0.5;

        const bool isPreferred = zeroSessionSkips
                                 && ((!avoided.steeredByArtist && genreAff > 0.0)
                                     || (avoided.steeredByArtist && artistAff > 0.0)
                                     || (!avoided.steeredByArtist && tr.genre.isEmpty() && artistAff > 0.0));

        if (isPreferred)
            preferredPool.append({i, score, tr.id});
        else if (zeroSessionSkips)
            secondaryPool.append({i, score, tr.id});
        else
            lowSkipFallbackPool.append({i, score, tr.id});
    }

    sortScoredDesc(preferredPool);
    sortScoredDesc(secondaryPool);
    sortScoredDesc(lowSkipFallbackPool);

    const int desiredTailSize = static_cast<int>(currentTailTrackIds.size());
    const int maxPerArtist = maxArtistCapForKind(kind);
    int prefCur = 0, secCur = 0, fallbackCur = 0;

    auto appendTailIdx = [&](int idx) {
        const TrackRecord &tr = snap.tracks[idx];
        newTail.append(idx);
        usedIds.insert(tr.id);
        const QString idKey = trackIdentityKey(tr);
        if (!idKey.isEmpty())
            usedTitleKeys.insert(idKey);
        if (!tr.artistKey.isEmpty())
            artistCounts[tr.artistKey] = artistCounts.value(tr.artistKey, 0) + 1;
    };

    while (newTail.size() < desiredTailSize) {
        const QString lastArtist = newTail.isEmpty() ? lastKeptArtist : snap.tracks[newTail.last()].artistKey;
        int idx = -1;
        if (!tryPickNext(preferredPool, prefCur, snap, usedIds, usedTitleKeys, artistCounts, maxPerArtist, lastArtist, &idx)
            && !tryPickNext(secondaryPool, secCur, snap, usedIds, usedTitleKeys, artistCounts, maxPerArtist, lastArtist, &idx)
            && !tryPickNext(lowSkipFallbackPool, fallbackCur, snap, usedIds, usedTitleKeys, artistCounts, maxPerArtist, lastArtist, &idx)) {
            break;
        }
        appendTailIdx(idx);
    }

    // If non-avoided replacement candidates are exhausted on a finite mix (e.g. small library where many
    // genres were skipped), relax artist cap on non-avoided fallback pools before preserving tail length
    // with the least-penalized removed tracks so curated mixes never abruptly lose half their queue.
    if (kind != MixKind::Supermix && newTail.size() < desiredTailSize) {
        int relaxedCur = 0;
        const int relaxedCap = qMax(maxPerArtist + 2, desiredTailSize);
        while (newTail.size() < desiredTailSize) {
            const QString lastArtist = newTail.isEmpty() ? lastKeptArtist : snap.tracks[newTail.last()].artistKey;
            int idx = -1;
            if (!tryPickNext(lowSkipFallbackPool, relaxedCur, snap, usedIds, usedTitleKeys, artistCounts, relaxedCap, lastArtist, &idx))
                break;
            appendTailIdx(idx);
        }
        for (int idx : removedTailIndices) {
            if (newTail.size() >= desiredTailSize)
                break;
            const TrackRecord &tr = snap.tracks[idx];
            if (usedIds.contains(tr.id))
                continue;
            appendTailIdx(idx);
        }
    }

    enforceNoConsecutiveArtists(newTail, snap, lastKeptArtist);
    dropRemainingConsecutiveDuplicates(newTail, snap, lastKeptArtist);

    QVector<qint64> outIds;
    outIds.reserve(newTail.size());
    for (int idx : newTail)
        outIds.append(snap.tracks[idx].id);

    result.newTailTrackIds = std::move(outIds);
    result.adapted = true;
    result.avoidedTopic = avoided.primaryAvoidedTopic;
    result.preferredTopic = findPreferredTopic(snap, feedback, avoided, avoided.steeredByArtist);
    result.steeredByArtist = avoided.steeredByArtist;
    return result;
}

ContinuationResult generateContinuationBatch(sqlite3 *db, MixKind kind, qint64 nowSeconds, quint64 seed,
                                             const QVector<qint64> &recentQueueTrackIds,
                                             const SessionFeedback &feedback,
                                             int batchSize, QString *error) {
    ContinuationResult result;
    if (batchSize <= 0)
        return result;

    LibrarySnapshot snap;
    if (!loadSnapshot(db, nowSeconds, snap, error) || snap.tracks.isEmpty())
        return result;

    const AvoidedSet avoided = computeAvoided(feedback, snap);
    const qint64 cutoff90 = safeSubtract(nowSeconds, kWindow90Days);

    // Map each recently queued track to its distance from the end of the queue (1 = very last track).
    const int recentCount = static_cast<int>(recentQueueTrackIds.size());
    QHash<qint64, int> distFromEndById;
    distFromEndById.reserve(recentCount);
    for (int i = 0; i < recentCount; ++i)
        distFromEndById.insert(recentQueueTrackIds[i], recentCount - i);

    // Protect the active unplayed tail (last kMixLowWaterMark items) from immediate duplication,
    // and maintain a sliding cooldown window scaled to library size so small libraries cycle gracefully.
    const int tailGuard = qMin(recentCount, kMixLowWaterMark);
    const int hardCooldown = qMin(recentCount,
                                  qMin(200, qMax(tailGuard, (snap.totalTracks * 55) / 100)));

    // Extract boundary context from the end of the current queue for seamless flow bridging.
    int prevIdx = -1;
    QVector<QString> recentArtists;
    QVector<QString> recentAlbums;
    QString streakGenre;
    int genreStreak = 0;
    for (int i = qMax(0, recentCount - 4); i < recentCount; ++i) {
        const auto it = snap.indexById.constFind(recentQueueTrackIds[i]);
        if (it == snap.indexById.constEnd())
            continue;
        prevIdx = it.value();
        const TrackRecord &tr = snap.tracks[prevIdx];
        if (!tr.artistKey.isEmpty())
            recentArtists.append(tr.artistKey);
        if (!tr.albumKey.isEmpty())
            recentAlbums.append(tr.albumKey);
        if (!tr.genre.isEmpty()) {
            if (tr.genre == streakGenre) {
                ++genreStreak;
            } else {
                streakGenre = tr.genre;
                genreStreak = 1;
            }
        } else {
            streakGenre.clear();
            genreStreak = 0;
        }
    }

    struct RadioCandidate {
        int trackIndex = -1;
        double baseScore = 0.0;
        int distFromEnd = 0;
        qint64 tieId = 0;
    };

    QVector<RadioCandidate> freshPool;
    QVector<RadioCandidate> cooldownPool;
    QVector<RadioCandidate> tailGuardPool;
    QVector<RadioCandidate> avoidedFallbackPool;
    freshPool.reserve(snap.tracks.size());

    for (int i = 0; i < snap.tracks.size(); ++i) {
        const TrackRecord &tr = snap.tracks[i];
        const int dist = distFromEndById.value(tr.id, 0);
        const bool inTailGuard = (dist > 0 && dist <= tailGuard);
        const bool inHardCooldown = (dist > 0 && dist <= hardCooldown);
        const bool wasSkipped = feedback.skippedTrackIds.contains(tr.id);
        const bool isAvoided = avoided.isAvoided(tr);

        const double genreAff = !tr.genre.isEmpty() ? snap.genreAffinity.value(tr.genre, 0.0) : 0.0;
        const double artistAff = !tr.artistKey.isEmpty() ? snap.artistAffinity.value(tr.artistKey, 0.0) : 0.0;

        // Bidirectional live session taste signals (positive completions + negative skips).
        const int compGenre = !tr.genre.isEmpty() ? feedback.completedGenres.value(tr.genre, 0) : 0;
        const int compArtist = !tr.artistKey.isEmpty() ? feedback.completedArtists.value(tr.artistKey, 0) : 0;
        const int skipGenre = !tr.genre.isEmpty() ? feedback.genreSkips.value(tr.genre, 0) : 0;
        const int skipArtist = !tr.artistKey.isEmpty() ? feedback.artistSkips.value(tr.artistKey, 0) : 0;

        const double liveBoost = 0.48 * std::log1p(static_cast<double>(compGenre))
                                 + 0.38 * std::log1p(static_cast<double>(compArtist))
                                 - 0.80 * static_cast<double>(skipGenre)
                                 - 1.00 * static_cast<double>(skipArtist);

        const double jitter = seededJitter(seed, tr.id);
        double score = 0.0;

        switch (kind) {
        case MixKind::Supermix: {
            const double completionRatio = (tr.completed90d + tr.skipped90d > 0)
                                               ? static_cast<double>(tr.completed90d) / static_cast<double>(tr.completed90d + tr.skipped90d)
                                               : 0.5;
            const double freshness = (tr.playCount <= 2) ? 0.65 : (tr.hasLastPlayed && tr.lastPlayedAt < cutoff90 ? 0.40 : 0.0);
            score = (tr.isFavorite ? 1.35 : 0.0)
                    + (genreAff * 1.90) + (artistAff * 1.45)
                    + (0.55 * std::log1p(static_cast<double>(tr.plays30d)))
                    + (0.35 * std::log1p(static_cast<double>(tr.completed90d)))
                    + (completionRatio * 0.60)
                    + freshness
                    - (tr.skipped30d * 0.90)
                    + liveBoost
                    + jitter * 0.55;
            break;
        }
        case MixKind::Replay: {
            const bool played = (tr.playCount > 0 || tr.totalHistoryPlays > 0);
            score = (played ? 1.20 : -0.60)
                    + (tr.isFavorite ? 1.60 : 0.0)
                    + (0.85 * std::log1p(static_cast<double>(tr.plays30d)))
                    + (0.55 * std::log1p(static_cast<double>(tr.plays31To90d)))
                    + (0.50 * std::log1p(static_cast<double>(tr.completedAll)))
                    + (genreAff * 1.10) + (artistAff * 1.20)
                    - (tr.skipped30d * 1.10)
                    + liveBoost
                    + jitter * 0.40;
            break;
        }
        case MixKind::Discover: {
            const bool isUnderplayed = (tr.playCount <= 2);
            const bool isDusty = (tr.hasLastPlayed && tr.lastPlayedAt < cutoff90);
            score = (isUnderplayed ? 1.75 : (isDusty ? 1.05 : -0.55))
                    + (genreAff * 2.00) + (artistAff * 1.60)
                    + (tr.isFavorite && isDusty ? 0.80 : 0.0)
                    - (0.35 * std::log1p(static_cast<double>(tr.plays30d)))
                    - (tr.skipped30d * 1.00)
                    + liveBoost
                    + jitter * 0.65;
            break;
        }
        }

        // Soft recency decay for tracks heard earlier in the same session (outside hard cooldown).
        if (dist > 0 && !inHardCooldown)
            score -= 1.25 / std::log2(static_cast<double>(dist) + 2.0);
        if (feedback.completedTrackIds.contains(tr.id))
            score -= 0.45;

        if (wasSkipped || isAvoided) {
            score -= wasSkipped ? 6.0 : 4.5;
            avoidedFallbackPool.append({i, score, dist, tr.id});
        } else if (inTailGuard) {
            tailGuardPool.append({i, score - 2.0, dist, tr.id});
        } else if (inHardCooldown) {
            cooldownPool.append({i, score, dist, tr.id});
        } else {
            freshPool.append({i, score, dist, tr.id});
        }
    }

    auto sortByScore = [](QVector<RadioCandidate> &pool) {
        std::sort(pool.begin(), pool.end(), [](const RadioCandidate &a, const RadioCandidate &b) {
            if (a.baseScore != b.baseScore)
                return a.baseScore > b.baseScore;
            return a.tieId < b.tieId;
        });
    };
    sortByScore(freshPool);
    // For cooldown cycling on small libraries, prefer the least-recently-played tracks first, then score.
    std::sort(cooldownPool.begin(), cooldownPool.end(), [](const RadioCandidate &a, const RadioCandidate &b) {
        const double aRank = a.baseScore + 1.8 * std::log1p(static_cast<double>(a.distFromEnd));
        const double bRank = b.baseScore + 1.8 * std::log1p(static_cast<double>(b.distFromEnd));
        if (aRank != bRank)
            return aRank > bRank;
        return a.tieId < b.tieId;
    });
    sortByScore(tailGuardPool);
    sortByScore(avoidedFallbackPool);

    const int nonAvoidedAvailable = static_cast<int>(freshPool.size() + cooldownPool.size() + tailGuardPool.size());
    // If every genre in a small library was skipped, prefer tracks outside the primary avoided topic
    // (or with higher historical affinity) rather than mixing the avoided topic right back in.
    QVector<RadioCandidate> softAvoidedPool;
    if (nonAvoidedAvailable == 0 && !avoidedFallbackPool.isEmpty() && !avoided.primaryAvoidedTopic.isEmpty()) {
        QVector<RadioCandidate> hardAvoidedPool;
        for (const RadioCandidate &c : avoidedFallbackPool) {
            const TrackRecord &tr = snap.tracks[c.trackIndex];
            const bool matchesPrimary = avoided.steeredByArtist
                                            ? (snap.artistDisplayName.value(tr.artistKey, tr.artistKey) == avoided.primaryAvoidedTopic)
                                            : (tr.genre == avoided.primaryAvoidedTopic);
            if (!matchesPrimary)
                softAvoidedPool.append(c);
            else
                hardAvoidedPool.append(c);
        }
        if (!softAvoidedPool.isEmpty()) {
            avoidedFallbackPool = std::move(hardAvoidedPool);
        }
    }
    const int preferredAvailable = nonAvoidedAvailable > 0
                                       ? nonAvoidedAvailable
                                       : (!softAvoidedPool.isEmpty()
                                              ? static_cast<int>(softAvoidedPool.size())
                                              : static_cast<int>(avoidedFallbackPool.size()));
    const int desiredCount = qMin(batchSize, preferredAvailable);
    QSet<qint64> pickedInWave;
    pickedInWave.reserve(desiredCount);
    QSet<QString> pickedTitleKeys;
    pickedTitleKeys.reserve(desiredCount + tailGuard);
    for (int i = qMax(0, recentCount - tailGuard); i < recentCount; ++i) {
        const auto it = snap.indexById.constFind(recentQueueTrackIds[i]);
        if (it != snap.indexById.constEnd()) {
            const QString idKey = trackIdentityKey(snap.tracks[it.value()]);
            if (!idKey.isEmpty())
                pickedTitleKeys.insert(idKey);
        }
    }
    QHash<QString, int> waveArtistCounts;
    QVector<int> selectedIndices;
    selectedIndices.reserve(desiredCount);

    auto pickBestFromPool = [&](QVector<RadioCandidate> &pool, bool markCycled) -> bool {
        if (pool.isEmpty())
            return false;
        const int window = qMin(static_cast<int>(pool.size()), 36);
        int bestPos = -1;
        double bestEff = -std::numeric_limits<double>::infinity();

        for (int p = 0; p < window; ++p) {
            const RadioCandidate &cand = pool[p];
            const TrackRecord &tr = snap.tracks[cand.trackIndex];
            if (pickedInWave.contains(tr.id))
                continue;
            const QString idKey = trackIdentityKey(tr);
            if (!idKey.isEmpty() && pickedTitleKeys.contains(idKey))
                continue;

            double eff = cand.baseScore;
            if (prevIdx >= 0) {
                const TrackRecord &prev = snap.tracks[prevIdx];
                // Artist diversity: strongly prevent consecutive same-artist and dampen recent repeats.
                if (!tr.artistKey.isEmpty()) {
                    if (tr.artistKey == prev.artistKey)
                        eff -= 5.0;
                    else if (recentArtists.contains(tr.artistKey))
                        eff -= 1.4;
                    eff -= 0.70 * static_cast<double>(waveArtistCounts.value(tr.artistKey, 0));
                }
                // Album spread: avoid back-to-back or tight album clumping.
                if (!tr.albumKey.isEmpty()) {
                    if (tr.albumKey == prev.albumKey)
                        eff -= 2.5;
                    else if (recentAlbums.contains(tr.albumKey))
                        eff -= 1.0;
                }
                // Vibe continuity bridge with genre-streak cap so the station flows & evolves.
                if (!tr.genre.isEmpty() && !prev.genre.isEmpty() && tr.genre == prev.genre) {
                    eff += (genreStreak < 3) ? 0.42 : -0.65;
                }
                if (tr.year > 1900 && prev.year > 1900 && std::abs(tr.year - prev.year) <= 10) {
                    eff += 0.22;
                }
            }

            if (bestPos < 0 || eff > bestEff) {
                bestEff = eff;
                bestPos = p;
            }
        }

        if (bestPos < 0)
            return false;

        const int chosenIdx = pool[bestPos].trackIndex;
        pool.removeAt(bestPos);

        const TrackRecord &chosen = snap.tracks[chosenIdx];
        selectedIndices.append(chosenIdx);
        pickedInWave.insert(chosen.id);
        const QString chosenIdKey = trackIdentityKey(chosen);
        if (!chosenIdKey.isEmpty())
            pickedTitleKeys.insert(chosenIdKey);
        prevIdx = chosenIdx;
        if (!chosen.artistKey.isEmpty()) {
            waveArtistCounts[chosen.artistKey] = waveArtistCounts.value(chosen.artistKey, 0) + 1;
            recentArtists.append(chosen.artistKey);
            if (recentArtists.size() > 4)
                recentArtists.removeFirst();
        }
        if (!chosen.albumKey.isEmpty()) {
            recentAlbums.append(chosen.albumKey);
            if (recentAlbums.size() > 3)
                recentAlbums.removeFirst();
        }
        if (!chosen.genre.isEmpty()) {
            if (chosen.genre == streakGenre) {
                ++genreStreak;
            } else {
                streakGenre = chosen.genre;
                genreStreak = 1;
            }
        } else {
            streakGenre.clear();
            genreStreak = 0;
        }
        if (markCycled)
            result.cycledLibrary = true;
        return true;
    };

    while (selectedIndices.size() < desiredCount) {
        if (pickBestFromPool(freshPool, false))
            continue;
        if (pickBestFromPool(cooldownPool, true))
            continue;
        if (pickBestFromPool(tailGuardPool, true))
            continue;
        if (nonAvoidedAvailable == 0 && pickBestFromPool(softAvoidedPool, true))
            continue;
        if (nonAvoidedAvailable == 0 && softAvoidedPool.isEmpty() && pickBestFromPool(avoidedFallbackPool, true))
            continue;
        break;
    }

    result.trackIds.reserve(selectedIndices.size());
    for (int idx : selectedIndices)
        result.trackIds.append(snap.tracks[idx].id);
    return result;
}

} // namespace MixEngine
