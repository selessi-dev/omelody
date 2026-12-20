#include "homerecommendations.h"

#include <QRandomGenerator>
#include <QSet>
#include <QDateTime>
#include <QTimeZone>

#include <sqlite3.h>

#include <algorithm>
#include <limits>

namespace HomeRecommendations {

QVector<qint64> diverseArtistIds(const QVector<ArtistCandidate> &candidates, int limit) {
    QVector<qint64> result, fallback;
    QSet<qint64> seen;
    QSet<QString> artists;
    for (const auto &candidate : candidates) {
        if (seen.contains(candidate.id))
            continue;
        seen.insert(candidate.id);
        const QString artist = candidate.artist.trimmed().toCaseFolded();
        if (!artist.isEmpty() && !artists.contains(artist)) {
            artists.insert(artist);
            result.append(candidate.id);
        } else {
            fallback.append(candidate.id);
        }
    }
    result += fallback;
    result.resize(qMin(qMax(0, limit), int(result.size())));
    return result;
}

namespace {

QVector<qint64> onThisDayIds(sqlite3 *db, int limit, qint64 now, QString *error, const QTimeZone &zone) {
    QVector<qint64> result;
    const QDate today = QDateTime::fromSecsSinceEpoch(now, zone).date();
    if (!today.isValid()) {
        if (error) *error = QStringLiteral("Invalid local date");
        return result;
    }
    bool hasHistory = false;
    qint64 oldestPlayedAt = 0;
    {
        sqlite3_stmt *minStmt = nullptr;
        int minRc = sqlite3_prepare_v2(db, "SELECT MIN(played_at) FROM play_history", -1, &minStmt, nullptr);
        if (minRc == SQLITE_OK) {
            minRc = sqlite3_step(minStmt);
            if (minRc == SQLITE_ROW && sqlite3_column_type(minStmt, 0) != SQLITE_NULL) {
                hasHistory = true;
                oldestPlayedAt = sqlite3_column_int64(minStmt, 0);
            }
            sqlite3_finalize(minStmt);
        } else {
            if (error) *error = QString::fromUtf8(sqlite3_errmsg(db));
            return result;
        }
    }
    if (!hasHistory)
        return result;

    sqlite3_stmt *stmt = nullptr;
    int rc = sqlite3_prepare_v2(db,
        "SELECT t.id, MAX(h.played_at) AS latest FROM play_history h "
        "JOIN tracks t ON t.id=h.track_id "
        "WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = t.path) "
        "AND h.played_at >= ?1 AND h.played_at < ?2 "
        "GROUP BY t.id ORDER BY latest DESC, t.id ASC LIMIT ?3", -1, &stmt, nullptr);
    QSet<qint64> seen;
    // Bound even corrupt or implausibly old history; February 29 has no
    // counterpart in non-leap years.
    for (int age = 1; rc == SQLITE_OK && age <= 100 && result.size() < limit; ++age) {
        const QDate date(today.year() - age, today.month(), today.day());
        if (!date.isValid()) continue;
        const QDateTime start = date.startOfDay(zone);
        // The following civil date can be skipped entirely (e.g. Apia in
        // 2011); endOfDay finds the last instant of this date instead.
        const QDateTime end = date.endOfDay(zone);
        if (!start.isValid() || !end.isValid()) continue;
        if (end.toSecsSinceEpoch() < oldestPlayedAt)
            break;
        rc = sqlite3_bind_int64(stmt, 1, start.toSecsSinceEpoch());
        if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 2, end.toSecsSinceEpoch() + 1);
        if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 3, limit);
        if (rc == SQLITE_OK) {
            while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
                const qint64 id = sqlite3_column_int64(stmt, 0);
                if (!seen.contains(id) && result.size() < limit) {
                    seen.insert(id);
                    result.append(id);
                }
            }
            if (rc == SQLITE_DONE) rc = sqlite3_reset(stmt);
        }
    }
    if (rc != SQLITE_OK) {
        if (error) *error = QString::fromUtf8(sqlite3_errmsg(db));
        result.clear();
    }
    sqlite3_finalize(stmt);
    return result;
}

QVector<qint64> dailyMixIds(sqlite3 *db, int limit, qint64 now, QString *error) {
    QVector<qint64> result;
    sqlite3_stmt *stmt = nullptr;
    int rc = sqlite3_prepare_v2(db,
        "SELECT (SELECT id FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) ORDER BY id LIMIT 1), "
        "(SELECT id FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) ORDER BY id DESC LIMIT 1)", -1, &stmt, nullptr);
    if (rc == SQLITE_OK)
        rc = sqlite3_step(stmt);
    if (rc != SQLITE_ROW) {
        if (error) *error = QString::fromUtf8(sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return result;
    }
    if (sqlite3_column_type(stmt, 0) == SQLITE_NULL) {
        sqlite3_finalize(stmt);
        return result;
    }
    constexpr quint64 sign = quint64(1) << 63;
    const quint64 low = quint64(sqlite3_column_int64(stmt, 0)) ^ sign;
    const quint64 high = quint64(sqlite3_column_int64(stmt, 1)) ^ sign;
    sqlite3_finalize(stmt);
    stmt = nullptr;
    rc = sqlite3_prepare_v2(db,
                            "SELECT id, artist FROM tracks WHERE id >= ?1 "
                            "AND NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) "
                            "ORDER BY id LIMIT 1",
                            -1, &stmt, nullptr);
    // SplitMix64 has a specified, platform-independent sequence; floor division
    // also gives the correct UTC day for timestamps before the epoch.
    const qint64 day = now / 86400 - (now % 86400 < 0 ? 1 : 0);
    quint64 state = quint64(day) ^ UINT64_C(0x6a09e667f3bcc909);
    QSet<qint64> seen;
    QSet<QString> artists;
    QVector<qint64> repeats;
    for (int probe = 0; rc == SQLITE_OK && probe < limit * 8; ++probe) {
        state += UINT64_C(0x9e3779b97f4a7c15);
        quint64 random = state;
        random = (random ^ (random >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
        random = (random ^ (random >> 27)) * UINT64_C(0x94d049bb133111eb);
        random ^= random >> 31;
        const quint64 span = high - low + 1;
        // Always include the minimum as a candidate, including for one-track
        // libraries and very sparse ID ranges.
        const quint64 ordered = probe == 0 ? low : low + (span ? random % span : random);
        const qint64 id = ordered < sign ? std::numeric_limits<qint64>::min() + qint64(ordered)
                                         : qint64(ordered - sign);
        rc = sqlite3_bind_int64(stmt, 1, id);
        if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
        if (rc == SQLITE_ROW) {
            const qint64 found = sqlite3_column_int64(stmt, 0);
            if (!seen.contains(found)) {
                seen.insert(found);
                const QString artist = QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1))).trimmed().toCaseFolded();
                if (!artist.isEmpty() && !artists.contains(artist)) {
                    artists.insert(artist);
                    result.append(found);
                } else {
                    repeats.append(found);
                }
            }
            rc = sqlite3_reset(stmt);
        } else if (rc == SQLITE_DONE) {
            rc = sqlite3_reset(stmt);
        }
    }
    if (rc != SQLITE_OK) {
        if (error) *error = QString::fromUtf8(sqlite3_errmsg(db));
        result.clear();
    } else {
        for (qint64 id : repeats)
            result.append(id);
        result.resize(qMin(limit, int(result.size())));
    }
    sqlite3_finalize(stmt);
    return result;
}

QVector<qint64> underplayedIds(sqlite3 *db, int limit, QString *error) {
    QVector<qint64> result;
    sqlite3_stmt *stmt = nullptr;
    int rc = sqlite3_prepare_v2(db,
        "SELECT (SELECT id FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) ORDER BY id ASC LIMIT 1), "
        "(SELECT id FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) ORDER BY id DESC LIMIT 1)", -1, &stmt, nullptr);
    if (rc == SQLITE_OK)
        rc = sqlite3_step(stmt);
    if (rc != SQLITE_ROW) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return result;
    }
    if (sqlite3_column_type(stmt, 0) == SQLITE_NULL) {
        sqlite3_finalize(stmt);
        return result;
    }
    // Flip the sign bit to map the signed ID range monotonically onto uint64.
    constexpr quint64 sign = quint64(1) << 63;
    const quint64 low = quint64(sqlite3_column_int64(stmt, 0)) ^ sign;
    const quint64 high = quint64(sqlite3_column_int64(stmt, 1)) ^ sign;
    sqlite3_finalize(stmt);
    stmt = nullptr;
    rc = sqlite3_prepare_v2(db,
        "SELECT id, play_count, artist FROM tracks WHERE id >= ?1 "
        "AND NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) "
        "ORDER BY id LIMIT 1",
        -1, &stmt, nullptr);
    QSet<qint64> seen;
    QSet<QString> sampledArtists;
    QVector<ArtistCandidate> candidates;
    // A fixed budget prevents sparse IDs or ineligible tracks from causing
    // unbounded retries. Probe exactly one indexed row, never a range scan.
    for (int probe = 0; rc == SQLITE_OK && probe < limit * 8; ++probe) {
        const quint64 span = high - low + 1;
        const quint64 random = QRandomGenerator::global()->generate64();
        const quint64 ordered = probe == 0 ? low : low + (span ? random % span : random);
        // Convert back without implementation-defined unsigned-to-signed overflow.
        const qint64 id = ordered < sign
                              ? std::numeric_limits<qint64>::min() + qint64(ordered)
                              : qint64(ordered - sign);
        rc = sqlite3_bind_int64(stmt, 1, id);
        if (rc == SQLITE_OK)
            rc = sqlite3_step(stmt);
        if (rc == SQLITE_ROW) {
            const qint64 found = sqlite3_column_int64(stmt, 0);
            if (sqlite3_column_int64(stmt, 1) <= 2 && !seen.contains(found)) {
                seen.insert(found);
                const QString artist = QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(stmt, 2)));
                candidates.append({found, artist});
                const QString key = artist.trimmed().toCaseFolded();
                if (!key.isEmpty())
                    sampledArtists.insert(key);
            }
            rc = sqlite3_reset(stmt);
        } else if (rc == SQLITE_DONE) {
            rc = sqlite3_reset(stmt);
        }
        // Take at least two probes per requested track so the mandatory minimum
        // is not the only candidate when the first track has a known artist.
        if (probe + 1 >= limit * 2 && sampledArtists.size() >= limit)
            break;
    }
    if (rc != SQLITE_OK) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(db));
        result.clear();
    } else {
        std::shuffle(candidates.begin(), candidates.end(), *QRandomGenerator::global());
        result = diverseArtistIds(candidates, limit);
    }
    sqlite3_finalize(stmt);
    return result;
}

}

QVector<qint64> trackIds(sqlite3 *db, Shelf shelf, int limit, qint64 nowSeconds, QString *error, const QTimeZone &zone) {
    if (error)
        error->clear();
    QVector<qint64> result;
    limit = std::clamp(limit, 0, 100);
    if (!db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return result;
    }
    if (!limit)
        return result;
    if (shelf == Shelf::Underplayed)
        return underplayedIds(db, limit, error);
    if (shelf == Shelf::DailyMix)
        return dailyMixIds(db, limit, nowSeconds, error);
    if (shelf == Shelf::OnThisDay)
        return onThisDayIds(db, limit, nowSeconds, error, zone.isValid() ? zone : QTimeZone::systemTimeZone());

    const char *sql = nullptr;
    switch (shelf) {
    case Shelf::Favorites:
        sql = "SELECT t.id FROM favorites f JOIN tracks t ON t.id=f.track_id "
              "WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = t.path) "
              "ORDER BY f.added_at DESC, f.track_id DESC LIMIT ?1";
        break;
    case Shelf::ForgottenFavorites:
        sql = "SELECT t.id FROM tracks t JOIN favorites f ON f.track_id=t.id "
              "WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = t.path) "
              "AND t.last_played_at IS NOT NULL AND t.last_played_at < ?2 "
              "ORDER BY t.last_played_at ASC, t.id ASC LIMIT ?1";
        break;
    case Shelf::HeavyRotation:
        sql = "SELECT t.id FROM ("
              "  SELECT track_id, COUNT(*) AS cnt, MAX(played_at) AS latest "
              "  FROM play_history WHERE played_at >= ?2 AND played_at <= ?3 "
              "  GROUP BY track_id"
              ") h JOIN tracks t ON t.id = h.track_id "
              "WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = t.path) "
              "ORDER BY h.cnt DESC, h.latest DESC, t.id ASC LIMIT ?1";
        break;
    case Shelf::Underplayed:
    case Shelf::DailyMix:
    case Shelf::OnThisDay:
        break;
    }
    if (!sql) {
        if (error)
            *error = QStringLiteral("Unknown recommendation shelf");
        return result;
    }

    sqlite3_stmt *stmt = nullptr;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr);
    if (rc == SQLITE_OK)
        rc = sqlite3_bind_int(stmt, 1, limit);
    if (rc == SQLITE_OK && (shelf == Shelf::ForgottenFavorites || shelf == Shelf::HeavyRotation)) {
        constexpr qint64 window = 30 * 24 * 60 * 60;
        const qint64 cutoff = nowSeconds < std::numeric_limits<qint64>::min() + window
                                  ? std::numeric_limits<qint64>::min()
                                  : nowSeconds - window;
        rc = sqlite3_bind_int64(stmt, 2, cutoff);
    }
    if (rc == SQLITE_OK && shelf == Shelf::HeavyRotation)
        rc = sqlite3_bind_int64(stmt, 3, nowSeconds);
    if (rc == SQLITE_OK) {
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW)
            result.append(sqlite3_column_int64(stmt, 0));
    }
    if (rc != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(db));
        result.clear();
    }
    sqlite3_finalize(stmt);
    return result;
}

}
