#include "../src/mixengine.h"
#include "../src/database.h"

#include <sqlite3.h>

#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QTemporaryDir>
#include <QtDebug>

#include <algorithm>
#include <cassert>
#include <cstdio>

namespace {

constexpr qint64 kNow = 1760000000;
constexpr qint64 kDay = 86400;

sqlite3 *createMemoryMixDb() {
    sqlite3 *db = nullptr;
    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);
    const char *schema = R"SQL(
        CREATE TABLE tracks(
            id INTEGER PRIMARY KEY,
            path TEXT NOT NULL UNIQUE,
            title TEXT NOT NULL DEFAULT '',
            artist TEXT,
            album TEXT,
            genre TEXT,
            year INTEGER NOT NULL DEFAULT 0,
            play_count INTEGER NOT NULL DEFAULT 0,
            last_played_at INTEGER
        );
        CREATE TABLE library_exclusions(
            path TEXT PRIMARY KEY NOT NULL,
            excluded_at INTEGER NOT NULL DEFAULT (unixepoch())
        );
        CREATE TABLE favorites(
            track_id INTEGER PRIMARY KEY,
            added_at INTEGER NOT NULL DEFAULT (unixepoch())
        );
        CREATE TABLE play_history(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            track_id INTEGER NOT NULL,
            played_at INTEGER NOT NULL,
            listened_ms INTEGER,
            outcome TEXT CHECK(outcome IS NULL OR outcome IN ('completed', 'skipped'))
        );
        CREATE INDEX idx_play_history_played_at ON play_history(played_at DESC);
        CREATE INDEX idx_play_history_track ON play_history(track_id);
    )SQL";
    assert(sqlite3_exec(db, schema, nullptr, nullptr, nullptr) == SQLITE_OK);
    return db;
}

void execSql(sqlite3 *db, const char *sql) {
    char *err = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::fprintf(stderr, "SQL error: %s\n", err ? err : sqlite3_errmsg(db));
        sqlite3_free(err);
    }
    assert(rc == SQLITE_OK);
}

void insertTrack(sqlite3 *db, qint64 id, const QString &artist, const QString &genre,
                 int year, int playCount, qint64 lastPlayedAt = -1) {
    sqlite3_stmt *stmt = nullptr;
    assert(sqlite3_prepare_v2(
        db,
        "INSERT INTO tracks(id, path, title, artist, genre, year, play_count, last_played_at) "
        "VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8)",
        -1, &stmt, nullptr) == SQLITE_OK);
    const QByteArray path = QStringLiteral("/music/%1.flac").arg(id).toUtf8();
    const QByteArray title = QStringLiteral("Track %1").arg(id).toUtf8();
    const QByteArray artistUtf8 = artist.toUtf8();
    const QByteArray genreUtf8 = genre.toUtf8();
    sqlite3_bind_int64(stmt, 1, id);
    sqlite3_bind_text(stmt, 2, path.constData(), path.size(), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, title.constData(), title.size(), SQLITE_TRANSIENT);
    if (artist.isNull())
        sqlite3_bind_null(stmt, 4);
    else
        sqlite3_bind_text(stmt, 4, artistUtf8.constData(), artistUtf8.size(), SQLITE_TRANSIENT);
    if (genre.isNull())
        sqlite3_bind_null(stmt, 5);
    else
        sqlite3_bind_text(stmt, 5, genreUtf8.constData(), genreUtf8.size(), SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 6, year);
    sqlite3_bind_int(stmt, 7, playCount);
    if (lastPlayedAt < 0)
        sqlite3_bind_null(stmt, 8);
    else
        sqlite3_bind_int64(stmt, 8, lastPlayedAt);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
}

void insertFavorite(sqlite3 *db, qint64 trackId) {
    sqlite3_stmt *stmt = nullptr;
    assert(sqlite3_prepare_v2(db, "INSERT INTO favorites(track_id, added_at) VALUES(?1, ?2)", -1, &stmt, nullptr) == SQLITE_OK);
    sqlite3_bind_int64(stmt, 1, trackId);
    sqlite3_bind_int64(stmt, 2, kNow - kDay);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
}

void insertHistory(sqlite3 *db, qint64 trackId, qint64 playedAt, qint64 listenedMs = -1, const char *outcome = nullptr) {
    sqlite3_stmt *stmt = nullptr;
    assert(sqlite3_prepare_v2(
        db,
        "INSERT INTO play_history(track_id, played_at, listened_ms, outcome) VALUES(?1, ?2, ?3, ?4)",
        -1, &stmt, nullptr) == SQLITE_OK);
    sqlite3_bind_int64(stmt, 1, trackId);
    sqlite3_bind_int64(stmt, 2, playedAt);
    if (listenedMs < 0)
        sqlite3_bind_null(stmt, 3);
    else
        sqlite3_bind_int64(stmt, 3, listenedMs);
    if (!outcome)
        sqlite3_bind_null(stmt, 4);
    else
        sqlite3_bind_text(stmt, 4, outcome, -1, SQLITE_TRANSIENT);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
}

void excludeTrack(sqlite3 *db, qint64 id) {
    sqlite3_stmt *stmt = nullptr;
    assert(sqlite3_prepare_v2(db, "INSERT INTO library_exclusions(path) VALUES(?1)", -1, &stmt, nullptr) == SQLITE_OK);
    const QByteArray path = QStringLiteral("/music/%1.flac").arg(id).toUtf8();
    sqlite3_bind_text(stmt, 1, path.constData(), path.size(), SQLITE_TRANSIENT);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
}

void testEligibilityGatesAndLegacyFallback() {
    sqlite3 *db = createMemoryMixDb();
    QString err;

    // 1. Empty library: none eligible.
    auto elig = MixEngine::evaluateEligibility(db, kNow, &err);
    assert(err.isEmpty() && elig.size() == 3);
    for (const auto &e : elig)
        assert(!e.eligible);

    // 2. 14 tracks with plays -> still below Supermix 15-track minimum.
    for (int i = 1; i <= 14; ++i) {
        insertTrack(db, i, QStringLiteral("Artist %1").arg(i), QStringLiteral("Rock"), 2020, 1, kNow - kDay);
        insertHistory(db, i, kNow - kDay, 180000, "completed");
    }
    assert(!MixEngine::evaluateMixEligibility(db, MixEngine::MixKind::Supermix, kNow, &err).eligible);

    // 3. Add 15th track -> Supermix unlocks (>= 15 tracks and >= 5 distinct played).
    insertTrack(db, 15, QStringLiteral("Artist 15"), QStringLiteral("Rock"), 2020, 0);
    assert(MixEngine::evaluateMixEligibility(db, MixEngine::MixKind::Supermix, kNow, &err).eligible);

    // Replay: 14 distinct played tracks, 14 plays, 42 minutes listened -> eligible via listen time (>= 30m).
    assert(MixEngine::evaluateMixEligibility(db, MixEngine::MixKind::Replay, kNow, &err).eligible);
    // Discover: only 15 tracks (< 25 required) -> not yet eligible.
    assert(!MixEngine::evaluateMixEligibility(db, MixEngine::MixKind::Discover, kNow, &err).eligible);

    // 4. Legacy pre-duration history (listened_ms = NULL): Replay still unlocks via >= 15 recorded plays.
    execSql(db, "UPDATE play_history SET listened_ms = NULL;");
    assert(!MixEngine::evaluateMixEligibility(db, MixEngine::MixKind::Replay, kNow, &err).eligible); // 14 plays, 0 ms
    insertHistory(db, 1, kNow - 2 * kDay, -1, nullptr); // 15th legacy play, NULL duration & NULL outcome
    assert(MixEngine::evaluateMixEligibility(db, MixEngine::MixKind::Replay, kNow, &err).eligible);

    // 5. Add 10 more underplayed tracks -> 25 total tracks, >= 10 underplayed, >= 5 completed/favorited -> Discover unlocks.
    for (int i = 16; i <= 25; ++i)
        insertTrack(db, i, QStringLiteral("Artist %1").arg(i), QStringLiteral("Jazz"), 2018, 0);
    assert(MixEngine::evaluateMixEligibility(db, MixEngine::MixKind::Discover, kNow, &err).eligible);

    // 6. Exclusions reduce eligible track count below threshold.
    excludeTrack(db, 25);
    assert(!MixEngine::evaluateMixEligibility(db, MixEngine::MixKind::Discover, kNow, &err).eligible);

    sqlite3_close(db);
}

void testExclusionsAndNullOutcomes() {
    sqlite3 *db = createMemoryMixDb();
    QString err;

    // 30 tracks across 15 artists (2 per artist):
    // IDs 1..10: Jazz (played with NULL outcome - must NOT be treated as skips)
    // IDs 11..20: Country (played with 'skipped' outcome)
    // IDs 21..30: Rock (favorites + completed)
    for (int i = 1; i <= 30; ++i) {
        const QString genre = i <= 10 ? QStringLiteral("Jazz")
                            : (i <= 20 ? QStringLiteral("Country") : QStringLiteral("Rock"));
        const QString artist = QStringLiteral("Artist %1").arg((i - 1) % 15 + 1);
        insertTrack(db, i, artist, genre, 2021, i <= 25 ? 2 : 0, i <= 25 ? (kNow - 2 * kDay) : -1);
    }
    for (int i = 1; i <= 10; ++i) {
        insertHistory(db, i, kNow - 2 * kDay, 120000, nullptr); // NULL outcome
        insertHistory(db, i, kNow - 3 * kDay, 120000, nullptr);
    }
    for (int i = 11; i <= 20; ++i) {
        insertHistory(db, i, kNow - 2 * kDay, 5000, "skipped");
        insertHistory(db, i, kNow - 3 * kDay, 5000, "skipped");
    }
    for (int i = 21; i <= 25; ++i) {
        insertFavorite(db, i);
        insertHistory(db, i, kNow - kDay, 200000, "completed");
        insertHistory(db, i, kNow - 2 * kDay, 200000, "completed");
    }

    // Exclude top Rock favorite track 21.
    excludeTrack(db, 21);

    const auto mixes = MixEngine::generateAllMixes(db, kNow, 42, {}, 25, &err);
    assert(err.isEmpty() && mixes.size() == 3);
    for (const auto &mix : mixes) {
        assert(mix.eligible);
        assert(mix.trackIds.size() >= MixEngine::kMinPlayableMixSize);
        // Excluded track 21 must never appear.
        assert(!mix.trackIds.contains(21));
        // Unique IDs.
        assert(QSet<qint64>(mix.trackIds.cbegin(), mix.trackIds.cend()).size() == mix.trackIds.size());
    }

    // In Replay Mix, NULL-outcome Jazz tracks (score = 2 * 3.0 = 6.0) must outrank skipped Country tracks (2 * 3.0 - 2 * 1.25 = 3.5).
    const auto &replay = mixes[1];
    int firstJazzPos = -1, firstCountryPos = -1;
    for (int i = 0; i < replay.trackIds.size(); ++i) {
        const qint64 id = replay.trackIds[i];
        if (id >= 1 && id <= 10 && firstJazzPos == -1) firstJazzPos = i;
        if (id >= 11 && id <= 20 && firstCountryPos == -1) firstCountryPos = i;
    }
    assert(firstJazzPos != -1);
    assert(firstCountryPos == -1 || firstJazzPos < firstCountryPos);

    // Deterministic reproducibility: same seed produces identical order.
    const auto replay2 = MixEngine::generateMix(db, MixEngine::MixKind::Replay, kNow,
                                                42 ^ UINT64_C(0x9e3779b97f4a7c15), {}, 25, &err);
    assert(replay2.trackIds == replay.trackIds);

    sqlite3_close(db);
}

void testArtistDiversityAndNoConsecutiveSameArtist() {
    sqlite3 *db = createMemoryMixDb();
    QString err;

    // 12 artists, 4 tracks each = 48 tracks; heavily skew plays to Artist 1 and Artist 2.
    QHash<qint64, QString> artistById;
    qint64 id = 1;
    for (int a = 1; a <= 12; ++a) {
        for (int t = 0; t < 4; ++t) {
            const QString artist = QStringLiteral("Artist %1").arg(a);
            artistById.insert(id, MixEngine::normalizeArtistKey(artist));
            const int plays = (a <= 2) ? 10 : (t < 2 ? 2 : 0);
            insertTrack(db, id, artist, QStringLiteral("Indie"), 2022, plays, plays > 0 ? kNow - kDay : -1);
            if (plays > 0) {
                for (int p = 0; p < plays; ++p)
                    insertHistory(db, id, kNow - kDay - p * 60, 180000, "completed");
            }
            if (a <= 2)
                insertFavorite(db, id);
            ++id;
        }
    }

    const auto checkDiversity = [&](const MixEngine::MixResult &mix, int maxPerArtist) {
        assert(mix.eligible);
        assert(mix.trackIds.size() >= MixEngine::kMinPlayableMixSize);
        QHash<QString, int> counts;
        QString prev;
        for (qint64 tid : mix.trackIds) {
            const QString a = artistById.value(tid);
            assert(a != prev); // Never two consecutive tracks by the same artist.
            counts[a] = counts.value(a, 0) + 1;
            assert(counts[a] <= maxPerArtist);
            prev = a;
        }
    };

    checkDiversity(MixEngine::generateMix(db, MixEngine::MixKind::Supermix, kNow, 7, {}, 25, &err), 2);
    checkDiversity(MixEngine::generateMix(db, MixEngine::MixKind::Replay, kNow, 7, {}, 25, &err), 3);
    checkDiversity(MixEngine::generateMix(db, MixEngine::MixKind::Discover, kNow, 7, {}, 25, &err), 2);

    sqlite3_close(db);
}

void testSkipAwareGenreAndUntaggedArtistSteering() {
    // Part A: Genre-tagged library — skipping 2 Country tracks shifts unplayed tail toward preferred Rock genre.
    {
        sqlite3 *db = createMemoryMixDb();
        QString err;
        QHash<qint64, QString> genreById;
        QHash<qint64, QString> artistById;

        // 15 Country tracks (IDs 1..15) and 20 Rock tracks (IDs 16..35)
        for (int i = 1; i <= 15; ++i) {
            const QString a = QStringLiteral("Country Star %1").arg(i);
            insertTrack(db, i, a, QStringLiteral("Country"), 2020, 1, kNow - 5 * kDay);
            genreById.insert(i, QStringLiteral("Country"));
            artistById.insert(i, MixEngine::normalizeArtistKey(a));
        }
        for (int i = 16; i <= 35; ++i) {
            const QString a = QStringLiteral("Rock Band %1").arg(i);
            insertTrack(db, i, a, QStringLiteral("Rock"), 2020, 3, kNow - 2 * kDay);
            genreById.insert(i, QStringLiteral("Rock"));
            artistById.insert(i, MixEngine::normalizeArtistKey(a));
            if (i <= 25) {
                insertFavorite(db, i);
                insertHistory(db, i, kNow - kDay, 200000, "completed");
            }
        }

        const QVector<qint64> kept = {1, 2, 16}; // Played 1, 2 (skipped Country), currently on 16 (Rock)
        const QVector<qint64> tail = {3, 4, 5, 17, 6, 18, 7, 8};

        // Single skip should NOT trigger tail replacement.
        MixEngine::SessionFeedback oneSkip;
        oneSkip.genreSkips.insert(QStringLiteral("Country"), 1);
        oneSkip.skippedTrackIds.insert(1);
        const auto noAdapt = MixEngine::adaptQueueTail(db, MixEngine::MixKind::Supermix, kNow, 99,
                                                       kept, tail, oneSkip, &err);
        assert(err.isEmpty() && !noAdapt.adapted);
        assert(noAdapt.newTailTrackIds == tail);

        // Two Country skips MUST trigger tail replacement!
        MixEngine::SessionFeedback twoSkips = oneSkip;
        twoSkips.genreSkips[QStringLiteral("Country")] = 2;
        twoSkips.skippedTrackIds.insert(2);
        const auto adapted = MixEngine::adaptQueueTail(db, MixEngine::MixKind::Supermix, kNow, 99,
                                                       kept, tail, twoSkips, &err);
        assert(err.isEmpty() && adapted.adapted);
        assert(!adapted.steeredByArtist);
        assert(adapted.avoidedTopic == QStringLiteral("Country"));
        assert(adapted.preferredTopic == QStringLiteral("Rock"));
        assert(adapted.newTailTrackIds.size() == tail.size());

        // Surviving non-Country tracks (17, 18) should be kept, zero Country tracks remain,
        // no duplicates with kept, and replacements are Rock.
        assert(adapted.newTailTrackIds.contains(17));
        assert(adapted.newTailTrackIds.contains(18));
        QSet<qint64> seen(kept.cbegin(), kept.cend());
        QString prevArtist = artistById.value(kept.last());
        for (qint64 tid : adapted.newTailTrackIds) {
            assert(!seen.contains(tid));
            seen.insert(tid);
            assert(genreById.value(tid) != QStringLiteral("Country"));
            assert(genreById.value(tid) == QStringLiteral("Rock"));
            assert(artistById.value(tid) != prevArtist);
            prevArtist = artistById.value(tid);
        }

        sqlite3_close(db);
    }

    // Part B: Untagged library (empty genre) — fallback steers by artist without fabricating genres.
    {
        sqlite3 *db = createMemoryMixDb();
        QString err;
        QHash<qint64, QString> artistById;

        for (int i = 1; i <= 10; ++i) {
            insertTrack(db, i, QStringLiteral("Skipped Artist"), QString(), 1995, 2, kNow - 4 * kDay);
            artistById.insert(i, MixEngine::normalizeArtistKey(QStringLiteral("Skipped Artist")));
        }
        for (int i = 11; i <= 25; ++i) {
            const QString a = QStringLiteral("Loved Artist %1").arg(i - 10);
            insertTrack(db, i, a, QString(), 2015, 2, kNow - kDay);
            artistById.insert(i, MixEngine::normalizeArtistKey(a));
            insertFavorite(db, i);
            insertHistory(db, i, kNow - kDay, 190000, "completed");
        }

        const QVector<qint64> kept = {1, 2, 11};
        const QVector<qint64> tail = {3, 4, 12, 5, 13};
        MixEngine::SessionFeedback feedback;
        feedback.artistSkips.insert(MixEngine::normalizeArtistKey(QStringLiteral("Skipped Artist")), 2);
        feedback.skippedTrackIds.insert(1);
        feedback.skippedTrackIds.insert(2);

        const auto adapted = MixEngine::adaptQueueTail(db, MixEngine::MixKind::Supermix, kNow, 123,
                                                       kept, tail, feedback, &err);
        assert(err.isEmpty() && adapted.adapted);
        assert(adapted.steeredByArtist);
        assert(adapted.avoidedTopic == QStringLiteral("Skipped Artist"));
        assert(adapted.newTailTrackIds.size() == tail.size());
        for (qint64 tid : adapted.newTailTrackIds)
            assert(artistById.value(tid) != MixEngine::normalizeArtistKey(QStringLiteral("Skipped Artist")));

        sqlite3_close(db);
    }
}

void testErrorHandling() {
    QString err;
    assert(MixEngine::evaluateEligibility(nullptr, kNow, &err).isEmpty() && !err.isEmpty());
    assert(!MixEngine::generateMix(nullptr, MixEngine::MixKind::Supermix, kNow, 1, {}, 25, &err).eligible && !err.isEmpty());

    sqlite3 *db = nullptr;
    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);
    assert(MixEngine::generateAllMixes(db, kNow, 1, {}, 25, &err).isEmpty() && !err.isEmpty());
    sqlite3_close(db);
}

void benchmark10kTracks200kPlays() {
    QTemporaryDir dir;
    assert(dir.isValid());
    const QString dbPath = dir.filePath(QStringLiteral("bench_mix.db"));

    // Create schema via Database so we test against the real production schema + openReadOnly().
    {
        Database setup;
        QString err;
        assert(setup.open(dbPath, &err));
    }

    sqlite3 *wdb = nullptr;
    assert(sqlite3_open(dbPath.toUtf8().constData(), &wdb) == SQLITE_OK);
    execSql(wdb, "PRAGMA synchronous = OFF; PRAGMA journal_mode = WAL; BEGIN IMMEDIATE;");

    const char *genres[] = {"Rock", "Jazz", "Electronic", "Country", "Indie", "Classical", "Hip-Hop", ""};
    sqlite3_stmt *tStmt = nullptr;
    assert(sqlite3_prepare_v2(
        wdb,
        "INSERT INTO tracks(id, path, title, artist, album, genre, year, play_count, last_played_at) "
        "VALUES(?1, ?2, ?3, ?4, 'Album', ?5, ?6, ?7, ?8)",
        -1, &tStmt, nullptr) == SQLITE_OK);
    for (int i = 1; i <= 10000; ++i) {
        const QByteArray path = QStringLiteral("/bench/%1.flac").arg(i).toUtf8();
        const QByteArray title = QStringLiteral("Song %1").arg(i).toUtf8();
        const QByteArray artist = QStringLiteral("Artist %1").arg((i % 500) + 1).toUtf8();
        const char *genre = genres[i % 8];
        const int plays = (i % 5 == 0) ? 0 : (i % 40);
        sqlite3_bind_int64(tStmt, 1, i);
        sqlite3_bind_text(tStmt, 2, path.constData(), path.size(), SQLITE_TRANSIENT);
        sqlite3_bind_text(tStmt, 3, title.constData(), title.size(), SQLITE_TRANSIENT);
        sqlite3_bind_text(tStmt, 4, artist.constData(), artist.size(), SQLITE_TRANSIENT);
        sqlite3_bind_text(tStmt, 5, genre, -1, SQLITE_STATIC);
        sqlite3_bind_int(tStmt, 6, 1980 + (i % 45));
        sqlite3_bind_int(tStmt, 7, plays);
        if (plays > 0)
            sqlite3_bind_int64(tStmt, 8, kNow - (i % 120) * kDay);
        else
            sqlite3_bind_null(tStmt, 8);
        assert(sqlite3_step(tStmt) == SQLITE_DONE);
        sqlite3_reset(tStmt);
    }
    sqlite3_finalize(tStmt);

    sqlite3_stmt *fStmt = nullptr;
    assert(sqlite3_prepare_v2(wdb, "INSERT INTO favorites(track_id, added_at) VALUES(?1, ?2)", -1, &fStmt, nullptr) == SQLITE_OK);
    for (int i = 1; i <= 10000; i += 20) {
        sqlite3_bind_int64(fStmt, 1, i);
        sqlite3_bind_int64(fStmt, 2, kNow - kDay);
        assert(sqlite3_step(fStmt) == SQLITE_DONE);
        sqlite3_reset(fStmt);
    }
    sqlite3_finalize(fStmt);

    sqlite3_stmt *hStmt = nullptr;
    assert(sqlite3_prepare_v2(
        wdb,
        "INSERT INTO play_history(track_id, played_at, listened_ms, outcome) VALUES(?1, ?2, ?3, ?4)",
        -1, &hStmt, nullptr) == SQLITE_OK);
    for (int i = 0; i < 200000; ++i) {
        const qint64 trackId = (i % 8000) + 1;
        const qint64 playedAt = kNow - (i % 150) * kDay - (i % 3600);
        sqlite3_bind_int64(hStmt, 1, trackId);
        sqlite3_bind_int64(hStmt, 2, playedAt);
        if (i % 10 == 0)
            sqlite3_bind_null(hStmt, 3);
        else
            sqlite3_bind_int64(hStmt, 3, 180000);
        if (i % 5 == 0)
            sqlite3_bind_null(hStmt, 4);
        else if (i % 5 == 1)
            sqlite3_bind_text(hStmt, 4, "skipped", 7, SQLITE_STATIC);
        else
            sqlite3_bind_text(hStmt, 4, "completed", 9, SQLITE_STATIC);
        assert(sqlite3_step(hStmt) == SQLITE_DONE);
        sqlite3_reset(hStmt);
    }
    sqlite3_finalize(hStmt);
    execSql(wdb, "COMMIT;");
    sqlite3_close(wdb);

    // Benchmark on a read-only SQLite connection matching Database::openReadOnly().
    sqlite3 *rdb = nullptr;
    assert(sqlite3_open_v2(dbPath.toUtf8().constData(), &rdb, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK);
    execSql(rdb, "PRAGMA query_only = ON; PRAGMA temp_store = MEMORY; PRAGMA cache_size = -16000; PRAGMA mmap_size = 67108864;");

    QString err;
    // Warm up page cache once.
    const auto warm = MixEngine::generateAllMixes(rdb, kNow, 1, {}, 25, &err);
    assert(err.isEmpty() && warm.size() == 3);
    for (const auto &m : warm)
        assert(m.eligible && m.trackIds.size() == 25);

    constexpr int kRuns = 7;
    QVector<double> allThreeMs;
    QVector<double> singleMixMs;
    allThreeMs.reserve(kRuns);
    singleMixMs.reserve(kRuns);

    for (int r = 0; r < kRuns; ++r) {
        QElapsedTimer t;
        t.start();
        const auto res = MixEngine::generateAllMixes(rdb, kNow, 100 + r, {}, 25, &err);
        const double elapsed = t.nsecsElapsed() / 1e6;
        assert(err.isEmpty() && res.size() == 3);
        allThreeMs.append(elapsed);

        t.restart();
        const auto single = MixEngine::generateMix(rdb, MixEngine::MixKind::Supermix, kNow, 200 + r, {}, 25, &err);
        const double singleElapsed = t.nsecsElapsed() / 1e6;
        assert(err.isEmpty() && single.eligible && single.trackIds.size() == 25);
        singleMixMs.append(singleElapsed);
    }

    std::sort(allThreeMs.begin(), allThreeMs.end());
    std::sort(singleMixMs.begin(), singleMixMs.end());
    const double medianAllThree = allThreeMs[kRuns / 2];
    const double medianSingle = singleMixMs[kRuns / 2];
    const double perMixInBatch = medianAllThree / 3.0;
    std::printf("MixEngine 10k/200k benchmark: single=%.2f ms, all-3=%.2f ms (%.2f ms/mix)\n",
                medianSingle, medianAllThree, perMixInBatch);

    // Performance target from ALGORITHMIC_MIXES.md: < 30 ms median per mix (allow generous CI headroom on slow runners: < 150 ms).
    assert(perMixInBatch < 150.0);

    sqlite3_close(rdb);
}

void testFiniteTailPreservationTopicConsistencyAndDeduplication() {
    sqlite3 *db = createMemoryMixDb();
    // 28 tracks across 2 genres + 2 duplicate (title, artist) files.
    for (int i = 1; i <= 14; ++i) {
        insertTrack(db, i, QStringLiteral("SynthArtist %1").arg((i % 7) + 1), "Synthwave", 2020, 4, kNow - kDay);
        insertHistory(db, i, kNow - kDay, 180000, "completed");
    }
    for (int i = 15; i <= 28; ++i) {
        insertTrack(db, i, QStringLiteral("JazzArtist %1").arg(((i - 15) % 7) + 1), "Jazz", 2018, 4, kNow - kDay);
        insertHistory(db, i, kNow - kDay, 180000, "completed");
    }
    // Insert an unhidden duplicate copy of Track 1 (same title "Track 1" and artist "SynthArtist 2").
    execSql(db, "INSERT INTO tracks(id, path, title, artist, genre, year, play_count, last_played_at) "
                "VALUES(29, '/music/dup_1.flac', 'Track 1', 'SynthArtist 2', 'Synthwave', 2020, 10, 1759913600);");
    insertHistory(db, 29, kNow - kDay, 180000, "completed");
    insertFavorite(db, 1);
    insertFavorite(db, 29);

    QString err;
    // 1. Supermix must not include both duplicate copies (id 1 and id 29) in the same mix.
    const auto sm = MixEngine::generateMix(db, MixEngine::MixKind::Supermix, kNow, 42, {}, 25, &err);
    assert(err.isEmpty() && sm.eligible);
    assert(!(sm.trackIds.contains(1) && sm.trackIds.contains(29)));

    // 2. Finite Replay Mix tail adaptation must preserve queue length and never pair an avoided genre with an artist name.
    const auto replay = MixEngine::generateMix(db, MixEngine::MixKind::Replay, kNow, 77, {}, 20, &err);
    assert(err.isEmpty() && replay.eligible && replay.trackIds.size() == 20);
    QVector<qint64> kept = {replay.trackIds[0], replay.trackIds[1]};
    QVector<qint64> tail = replay.trackIds.mid(2);

    MixEngine::SessionFeedback heavySkips;
    heavySkips.skippedTrackIds.insert(replay.trackIds[0]);
    heavySkips.skippedTrackIds.insert(replay.trackIds[1]);
    heavySkips.genreSkips["Synthwave"] = 2; // avoided
    heavySkips.genreSkips["Jazz"] = 1;      // 1 skip -> no zero-skip genres left!

    const auto adapted = MixEngine::adaptQueueTail(db, MixEngine::MixKind::Replay, kNow, 77, kept, tail, heavySkips, &err);
    assert(err.isEmpty() && adapted.adapted);
    assert(adapted.newTailTrackIds.size() == tail.size());
    assert(adapted.avoidedTopic == "Synthwave");
    // Must not fall back to an artist name like "JazzArtist 1" when avoiding a genre.
    assert(adapted.preferredTopic.isEmpty());

    sqlite3_close(db);
}

} // namespace

int main() {
    testEligibilityGatesAndLegacyFallback();
    testExclusionsAndNullOutcomes();
    testArtistDiversityAndNoConsecutiveSameArtist();
    testSkipAwareGenreAndUntaggedArtistSteering();
    testFiniteTailPreservationTopicConsistencyAndDeduplication();
    testErrorHandling();
    benchmark10kTracks200kPlays();
    return 0;
}
