#include "../src/homerecommendations.h"
#include "../src/database.h"

#include <sqlite3.h>

#include <QSet>
#include <QDateTime>
#include <QTimeZone>
#include <QTemporaryDir>
#include <QFileInfo>

#include <cassert>

int main() {
    sqlite3 *db = nullptr;
    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);
    const char *schema =
        "CREATE TABLE tracks(id INTEGER PRIMARY KEY, play_count INTEGER NOT NULL, last_played_at INTEGER, artist TEXT, path TEXT GENERATED ALWAYS AS ('/t/' || id) VIRTUAL);"
        "CREATE TABLE library_exclusions(path TEXT PRIMARY KEY NOT NULL, excluded_at INTEGER NOT NULL DEFAULT (unixepoch()));"
        "CREATE TABLE favorites(track_id INTEGER PRIMARY KEY, added_at INTEGER NOT NULL);"
        "CREATE INDEX idx_favorites_added_at ON favorites(added_at DESC, track_id DESC);"
        "CREATE TABLE play_history(track_id INTEGER, played_at INTEGER);"
        "INSERT INTO tracks VALUES(1,0,NULL,'A'),(2,1,7407999,'A'),(3,3,7408000,'B'),(4,2,9000000,'C');"
        "INSERT INTO favorites VALUES(1,1),(2,3),(3,3),(99,4);"
        "INSERT INTO play_history VALUES(2,7408000),(2,9999999),(3,10000000),"
        "(3,7407999),(4,10000001);";
    assert(sqlite3_exec(db, schema, nullptr, nullptr, nullptr) == SQLITE_OK);
    using namespace HomeRecommendations;
    const QVector<ArtistCandidate> candidates{{1, " A "}, {2, "a"}, {3, ""},
                                               {4, "B"}, {5, QString()}, {4, "C"}};
    assert((diverseArtistIds(candidates, 5) == QVector<qint64>{1, 4, 2, 3, 5}));
    assert((diverseArtistIds(candidates, 2) == QVector<qint64>{1, 4}));
    assert(diverseArtistIds(candidates, 0).isEmpty());
    assert((diverseArtistIds({{1, "A"}, {2, "a"}, {3, " A "}}, 3)
            == QVector<qint64>{1, 2, 3}));
    assert((diverseArtistIds({{1, ""}, {2, QString()}}, 2) == QVector<qint64>{1, 2}));
    QString error;
    constexpr qint64 now = 10000000;
    assert((trackIds(db, Shelf::Favorites, 10, now, &error) == QVector<qint64>{3, 2, 1}));
    assert(error.isEmpty());
    assert((trackIds(db, Shelf::ForgottenFavorites, 10, now, &error) == QVector<qint64>{2}));
    assert((trackIds(db, Shelf::HeavyRotation, 10, now, &error) == QVector<qint64>{2, 3}));
    const auto underplayed = trackIds(db, Shelf::Underplayed, 1000, now, &error);
    assert(error.isEmpty() && underplayed.size() <= 3);
    for (qint64 id : underplayed)
        assert(id == 1 || id == 2 || id == 4);
    assert(QSet<qint64>(underplayed.cbegin(), underplayed.cend()).size() == underplayed.size());
    // Exercise the actual SQL path, including NULL, not just the pure selector.
    assert(sqlite3_exec(db, "DELETE FROM tracks; INSERT INTO tracks VALUES"
                            "(1,0,NULL,' A '),(2,0,NULL,'a'),(3,0,NULL,'B'),"
                            "(4,0,NULL,NULL)", nullptr, nullptr, nullptr) == SQLITE_OK);
    bool sawAll = false;
    QSet<qint64> firstIds;
    for (int i = 0; i < 40; ++i) {
        const auto ids = trackIds(db, Shelf::Underplayed, 4, now, &error);
        assert(error.isEmpty() && !ids.isEmpty());
        assert(QSet<qint64>(ids.cbegin(), ids.cend()).size() == ids.size());
        firstIds.insert(ids.first());
        if (ids.size() == 4) {
            sawAll = true;
            assert(ids.indexOf(3) < 2);
            assert(ids.indexOf(4) >= 2);
            assert(ids.indexOf(1) < 2 || ids.indexOf(2) < 2);
        }
    }
    assert(sawAll && firstIds.size() > 1);
    assert(sqlite3_exec(db, "DELETE FROM tracks; INSERT INTO tracks VALUES"
                            "(1,0,NULL,'A'),(2,1,7407999,'A'),"
                            "(3,3,7408000,'B'),(4,2,9000000,'C')",
                        nullptr, nullptr, nullptr) == SQLITE_OK);
    const qint64 dayStart = now / 86400 * 86400;
    const auto mix = trackIds(db, Shelf::DailyMix, 4, dayStart, &error);
    assert(error.isEmpty() && mix.size() == 4);
    assert(mix == trackIds(db, Shelf::DailyMix, 4, dayStart + 86399, &error));
    assert(QSet<qint64>(mix.cbegin(), mix.cend()).size() == mix.size());
    assert(mix[0] == 1 && mix[3] == 2); // distinct known artists first
    assert(trackIds(db, Shelf::DailyMix, 4, dayStart + 86400, &error)
           == trackIds(db, Shelf::DailyMix, 4, dayStart + 86401, &error));
    assert(trackIds(db, Shelf::Favorites, 0, now, &error).isEmpty() && error.isEmpty());
    assert((trackIds(db, Shelf::Favorites, 1, now, &error) == QVector<qint64>{3}));

    // Exclusions must filter candidates before limits on every Home shelf.
    assert(sqlite3_exec(db, "INSERT INTO library_exclusions(path) VALUES('/t/3');",
                        nullptr, nullptr, nullptr) == SQLITE_OK);
    assert((trackIds(db, Shelf::Favorites, 1, now, &error) == QVector<qint64>{2}));
    assert((trackIds(db, Shelf::Favorites, 10, now, &error) == QVector<qint64>{2, 1}));
    assert((trackIds(db, Shelf::HeavyRotation, 10, now, &error) == QVector<qint64>{2}));
    assert(sqlite3_exec(db, "INSERT INTO library_exclusions(path) VALUES('/t/2');",
                        nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(trackIds(db, Shelf::ForgottenFavorites, 10, now, &error).isEmpty() && error.isEmpty());
    for (qint64 id : trackIds(db, Shelf::DailyMix, 4, dayStart, &error))
        assert(id != 2 && id != 3);
    for (qint64 id : trackIds(db, Shelf::Underplayed, 10, now, &error))
        assert(id != 2 && id != 3);
    assert(sqlite3_exec(db, "DELETE FROM library_exclusions;", nullptr, nullptr, nullptr) == SQLITE_OK);

    // Copenhagen's spring DST day is 23 hours. Test both exclusive
    // boundaries, duplicate plays, missing tracks, current year and leap day.
    const QTimeZone zone("Europe/Copenhagen");
    if (zone.isValid()
        && zone.offsetFromUtc(QDateTime(QDate(2024, 3, 31), QTime(0, 0), zone))
               != zone.offsetFromUtc(QDateTime(QDate(2024, 3, 31), QTime(23, 0), zone))) {
    const auto stamp = [&](int y, int m, int d, int h, int min = 0) {
        return QDateTime(QDate(y, m, d), QTime(h, min), zone).toSecsSinceEpoch();
    };
    assert(sqlite3_exec(db, "DELETE FROM play_history; CREATE INDEX idx_history_time ON play_history(played_at);",
                        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_stmt *insert = nullptr;
    assert(sqlite3_prepare_v2(db, "INSERT INTO play_history VALUES(?1,?2)", -1, &insert, nullptr) == SQLITE_OK);
    const auto add = [&](qint64 id, qint64 time) {
        assert(sqlite3_bind_int64(insert, 1, id) == SQLITE_OK);
        assert(sqlite3_bind_int64(insert, 2, time) == SQLITE_OK);
        assert(sqlite3_step(insert) == SQLITE_DONE);
        assert(sqlite3_reset(insert) == SQLITE_OK);
    };
    add(1, stamp(2024, 3, 30, 23, 59));
    add(2, stamp(2024, 3, 31, 0));
    add(3, stamp(2024, 3, 31, 23, 59));
    add(3, stamp(2024, 3, 31, 12));
    add(4, stamp(2024, 4, 1, 0));
    add(99, stamp(2024, 3, 31, 20));
    add(1, stamp(2025, 3, 31, 12));
    assert((trackIds(db, Shelf::OnThisDay, 10, stamp(2025, 3, 31, 13), &error, zone) == QVector<qint64>{3, 2}));
    assert(error.isEmpty());
    assert(sqlite3_exec(db, "INSERT INTO library_exclusions(path) VALUES('/t/3');", nullptr, nullptr, nullptr) == SQLITE_OK);
    assert((trackIds(db, Shelf::OnThisDay, 1, stamp(2025, 3, 31, 13), &error, zone) == QVector<qint64>{2}));
    assert(error.isEmpty());
    assert(sqlite3_exec(db, "DELETE FROM library_exclusions;", nullptr, nullptr, nullptr) == SQLITE_OK);
    add(4, stamp(2020, 2, 29, 12));
    add(2, stamp(2021, 2, 28, 12));
    assert((trackIds(db, Shelf::OnThisDay, 10, stamp(2024, 2, 29, 12), &error, zone) == QVector<qint64>{4}));
    // The autumn transition day is 25 hours. The first event is still
    // October 26 in UTC, but October 27 locally.
    add(1, stamp(2024, 10, 27, 0, 0));
    add(2, stamp(2024, 10, 27, 23, 59));
    add(3, stamp(2024, 10, 28, 0, 0));
    add(4, stamp(1924, 10, 27, 12));
    assert((trackIds(db, Shelf::OnThisDay, 10, stamp(2025, 10, 27, 12), &error, zone) == QVector<qint64>{2, 1}));
    assert(error.isEmpty());
    sqlite3_finalize(insert);
    }
    const QTimeZone apia("Pacific/Apia");
    if (apia.isValid() && !QDate(2011, 12, 30).startOfDay(apia).isValid()
        && QDate(2011, 12, 29).startOfDay(apia).isValid()) {
        const auto day = [&](int y, int d, int h) {
            return QDateTime(QDate(y, 12, d), QTime(h, 0), apia).toSecsSinceEpoch();
        };
        assert(sqlite3_exec(db, "DELETE FROM play_history", nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_stmt *insertApia = nullptr;
        assert(sqlite3_prepare_v2(db, "INSERT INTO play_history VALUES(?1,?2)", -1, &insertApia, nullptr) == SQLITE_OK);
        for (const auto &entry : {std::pair<qint64, qint64>{1, day(2011, 29, 0)},
                                  {2, day(2011, 29, 23)}, {3, day(2011, 31, 0)}}) {
            assert(sqlite3_bind_int64(insertApia, 1, entry.first) == SQLITE_OK);
            assert(sqlite3_bind_int64(insertApia, 2, entry.second) == SQLITE_OK);
            assert(sqlite3_step(insertApia) == SQLITE_DONE);
            assert(sqlite3_reset(insertApia) == SQLITE_OK);
        }
        sqlite3_finalize(insertApia);
        assert((trackIds(db, Shelf::OnThisDay, 10, day(2012, 29, 12), &error, apia) == QVector<qint64>{2, 1}));
        assert(error.isEmpty());
    }
    assert(sqlite3_exec(db, "DROP TABLE play_history", nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(trackIds(db, Shelf::OnThisDay, 10, now, &error).isEmpty() && !error.isEmpty());

    // Golden vectors independently computed with unsigned 64-bit SplitMix64,
    // successor lookups, and distinct-artist prioritization.
    assert(sqlite3_exec(db, "DELETE FROM tracks; INSERT INTO tracks VALUES"
                            "(1,0,NULL,'A'),(2,0,NULL,' a '),(3,0,NULL,'B'),"
                            "(4,0,NULL,'C'),(5,0,NULL,'D'),(6,0,NULL,'E'),"
                            "(7,0,NULL,'F'),(8,0,NULL,'G'),(9,0,NULL,'H'),"
                            "(10,0,NULL,'I'),(11,0,NULL,'J'),(12,0,NULL,'')",
                        nullptr, nullptr, nullptr) == SQLITE_OK);
    const QVector<qint64> beforePreviousMidnight{1, 9, 4, 11, 8, 7, 5, 3};
    const QVector<qint64> beforeEpoch{1, 8, 7, 3, 9, 5, 6, 11};
    const QVector<qint64> epochDay{1, 9, 3, 8, 4, 10, 7, 11};
    const QVector<qint64> nextDay{1, 9, 6, 11, 4, 8, 7, 3};
    assert(trackIds(db, Shelf::DailyMix, 8, -86401, &error) == beforePreviousMidnight && error.isEmpty());
    assert(trackIds(db, Shelf::DailyMix, 8, -86400, &error) == beforeEpoch && error.isEmpty());
    assert(trackIds(db, Shelf::DailyMix, 8, -1, &error) == beforeEpoch && error.isEmpty());
    assert(trackIds(db, Shelf::DailyMix, 8, 0, &error) == epochDay && error.isEmpty());
    assert(trackIds(db, Shelf::DailyMix, 8, 86399, &error) == epochDay && error.isEmpty());
    assert(trackIds(db, Shelf::DailyMix, 8, 86400, &error) == nextDay && error.isEmpty());

    assert(sqlite3_exec(db, "DELETE FROM tracks; INSERT INTO tracks VALUES"
                            "(-9000000000000000000,0,NULL,'A'),(1,20,NULL,'B'),"
                            "(9000000000000000000,1,NULL,'C')", nullptr, nullptr, nullptr) == SQLITE_OK);
    const auto sparse = trackIds(db, Shelf::Underplayed, 100, now, &error);
    assert(error.isEmpty() && sparse.size() <= 2);
    for (qint64 id : sparse)
        assert(id == -9000000000000000000LL || id == 9000000000000000000LL);
    assert(QSet<qint64>(sparse.cbegin(), sparse.cend()).size() == sparse.size());
    assert((trackIds(db, Shelf::DailyMix, 8, 0, &error)
            == QVector<qint64>{-9000000000000000000LL, 9000000000000000000LL, 1}));
    assert(error.isEmpty());
    // Exercise the full signed ID range, whose unsigned span wraps to zero.
    assert(sqlite3_exec(db, "DELETE FROM tracks; INSERT INTO tracks VALUES"
                            "(-9223372036854775807-1,0,NULL,'A'),(0,0,NULL,'A'),"
                            "(9223372036854775807,0,NULL,'A')",
                        nullptr, nullptr, nullptr) == SQLITE_OK);
    assert((trackIds(db, Shelf::DailyMix, 8, 0, &error)
            == QVector<qint64>{(-9223372036854775807LL - 1), 9223372036854775807LL, 0}));
    assert(error.isEmpty());
    assert(sqlite3_exec(db, "DELETE FROM tracks; INSERT INTO tracks VALUES(42,0,NULL,'')",
                        nullptr, nullptr, nullptr) == SQLITE_OK);
    assert((trackIds(db, Shelf::DailyMix, 8, 0, &error) == QVector<qint64>{42}));
    assert(error.isEmpty());
    assert((trackIds(db, Shelf::Underplayed, 8, now, &error) == QVector<qint64>{42}));
    assert(error.isEmpty());
    assert(sqlite3_exec(db, "DELETE FROM tracks", nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(trackIds(db, Shelf::Underplayed, 10, now, &error).isEmpty() && error.isEmpty());
    assert(trackIds(db, Shelf::DailyMix, 10, now, &error).isEmpty() && error.isEmpty());
    assert(sqlite3_exec(db, "DROP TABLE tracks", nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(trackIds(db, Shelf::Underplayed, 10, now, &error).isEmpty() && !error.isEmpty());
    assert(trackIds(db, Shelf::DailyMix, 10, now, &error).isEmpty() && !error.isEmpty());
    assert(sqlite3_exec(db, "DROP TABLE favorites", nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(trackIds(db, Shelf::Favorites, 1, now, &error).isEmpty() && !error.isEmpty());
    sqlite3_close(db);

    QTemporaryDir dir;
    assert(dir.isValid());
    const QString path = dir.filePath("library.db");
    {
        const QString missingPath = dir.filePath("does-not-exist.db");
        Database missingWriter;
        assert(!missingWriter.openExistingWritable(missingPath, &error) && !error.isEmpty());
        assert(!QFileInfo::exists(missingPath));
    }
    {
        Database library;
        assert(library.open(path, &error));
    }
    // Recreate the previous schema version and exercise the upgrade.
    sqlite3 *disk = nullptr;
    assert(sqlite3_open(path.toUtf8().constData(), &disk) == SQLITE_OK);
    assert(sqlite3_exec(disk, "ALTER TABLE tracks DROP COLUMN album_artist_override;"
                              "DROP TABLE library_exclusions;"
                              "DELETE FROM schema_migrations WHERE version>=16;",
                        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(disk);
    Database library;
    assert(library.open(path, &error));
    Track a, b, c;
    a.path = dir.filePath("a"); a.title = "One"; a.artist = "Singer A"; a.album = "Shared";
    b.path = dir.filePath("b"); b.title = "Two"; b.artist = "Singer B"; b.album = "Shared"; b.artworkPath = "cover-b";
    c.path = dir.filePath("c"); c.title = "Three"; c.artist = "Singer C"; c.album = "Shared";
    const auto source = library.reconcileSource(dir.path(), {a, b, c}, &error);
    assert(source.id > 0);
    a = library.trackByPath(a.path); b = library.trackByPath(b.path); c = library.trackByPath(c.path);
    assert(library.albums().size() == 3);
    assert(library.setAlbumArtistOverride({a.id, b.id}, "Ensemble", &error));
    assert(library.albumArtistOverride(a.id) == "Ensemble");
    assert(library.albumArtistOverride(c.id).isEmpty());
    assert(library.albums().size() == 2);
    assert(library.albumTracks("Shared", "Ensemble").size() == 2);
    assert(library.artistTracks("Ensemble").size() == 2);
    assert(library.artistAlbums("Ensemble").first().trackCount == 2);
    assert(library.search("Ensemble").tracks.size() == 2);
    assert(library.search("Ensemble").albums.first().trackCount == 2);
    assert(library.search("Ensemble").artists.first().trackCount == 2);
    const auto featuredSearch = library.search("Singer A");
    assert(featuredSearch.tracks.size() == 1);
    assert(featuredSearch.albums.size() == 1 && featuredSearch.albums.first().trackCount == 2);
    assert(featuredSearch.albums.first().artworkPath == "cover-b");
    assert(featuredSearch.artists.size() == 1 && featuredSearch.artists.first().trackCount == 2);
    assert(library.setAlbumArtwork("Shared", "Ensemble", "cover", "accent", &error));
    assert(library.trackById(a.id).artworkPath == "cover");
    assert(library.trackById(c.id).artworkPath.isEmpty());
    assert(library.setTracksFavorite({a.id, b.id}, true, &error) == 2);
    assert(library.homeRecommendationAlbums(true).first().trackCount == 2);
    assert(library.recordPlay(a.id, &error));
    assert(library.recordPlay(b.id, &error));
    const auto stats = library.listeningStats();
    assert(stats.totalPlays == 2 && stats.uniqueArtists == 1);
    assert(stats.topArtists.size() == 1 && stats.topArtists.first().name == "Ensemble");
    assert(stats.topAlbums.size() == 1 && stats.topAlbums.first().artist == "Ensemble");
    {
        Database reader;
        assert(reader.openReadOnly(path, &error));
        assert(reader.albumArtistOverride(a.id) == "Ensemble");
        assert(reader.albumTracks("Shared", "Ensemble").size() == 2);
        assert(!reader.setAlbumArtistOverride({a.id}, "Wrong", &error) && !error.isEmpty());
        assert(library.albumArtistOverride(a.id) == "Ensemble");
    }
    assert(!library.setAlbumArtistOverride({a.id, 999999}, "Wrong", &error) && !error.isEmpty());
    assert(library.albumTracks("Shared", "Ensemble").size() == 2);
    assert(!library.setAlbumArtistOverride({0}, "Wrong", &error));
    assert(!library.setAlbumArtistOverride({a.id}, "   ", &error));
    assert(!library.setAlbumArtistOverride({a.id}, QString(513, 'x'), &error));
    assert(!library.setAlbumArtistOverride({}, "x", &error));
    assert(library.reconcileSource(dir.path(), {a, b, c}, &error).id == source.id);
    assert(library.albumTracks("Shared", "Ensemble").size() == 2);
    assert(library.trackById(a.id).albumArtist.isEmpty());
    assert(library.setAlbumArtistOverride({a.id, b.id}, "", &error));
    assert(library.albumArtistOverride(a.id).isEmpty());
    assert(library.albums().size() == 3);
    assert(library.setAlbumArtistOverride({a.id}, "Ensemble", &error));
    assert(library.reconcileSource(dir.path(), {b, c}, &error).id == source.id);
    bool found = true;
    library.trackById(a.id, &found);
    assert(!found);
    assert(!library.setAlbumArtistOverride({a.id}, "", &error));

    Database identity;
    assert(identity.open(dir.filePath("identity.db"), &error));
    Track x, y, z;
    x.path = dir.filePath("x"); x.title = "X"; x.artist = "Raw X"; x.album = "Album";
    y.path = dir.filePath("y"); y.title = "Y"; y.artist = "Raw Y"; y.album = "album";
    z.path = dir.filePath("z"); z.title = "Z"; z.artist = "Raw Z"; z.album = " Album ";
    assert(identity.reconcileSource(dir.path(), {x, y, z}, &error).id > 0);
    x = identity.trackByPath(x.path); y = identity.trackByPath(y.path); z = identity.trackByPath(z.path);
    assert(identity.setAlbumArtistOverride({x.id}, "Band", &error));
    assert(identity.setAlbumArtistOverride({y.id}, "band", &error));
    assert(identity.setAlbumArtistOverride({z.id}, " Band ", &error));
    qint64 historyId = 0;
    assert(identity.recordPlay(x.id, &error, &historyId));
    assert(identity.saveListeningTime(historyId, 12345, &error));
    assert(identity.recordPlay(y.id, &error));
    assert(identity.recordPlay(z.id, &error));
    const auto exactStats = identity.listeningStats();
    assert(exactStats.totalPlays == 3 && exactStats.totalSeconds == 12);
    assert(exactStats.uniqueArtists == 3 && exactStats.topArtists.size() == 3);
    assert(exactStats.topAlbums.size() == 3);
    for (const auto &artist : exactStats.topArtists) {
        const auto tracks = identity.artistTracks(artist.name);
        assert(tracks.size() == 1 && artist.plays == 1);
    }
    for (const auto &album : exactStats.topAlbums) {
        const auto tracks = identity.albumTracks(album.title, album.artist);
        assert(tracks.size() == 1 && album.plays == 1);
        assert((album.title == "Album" && album.artist == "Band" && tracks.first().id == x.id)
            || (album.title == "album" && album.artist == "band" && tracks.first().id == y.id)
            || (album.title == " Album " && album.artist == " Band " && tracks.first().id == z.id));
    }
    Database unknown;
    assert(unknown.open(dir.filePath("unknown.db"), &error));
    Track tagged, missing;
    tagged.path = dir.filePath("tagged"); tagged.title = "Tagged";
    tagged.artist = "Unknown artist"; tagged.album = "Tagged album";
    missing.path = dir.filePath("missing"); missing.title = "Missing"; missing.album = "Missing album";
    assert(unknown.reconcileSource(dir.path(), {tagged, missing}, &error).id > 0);
    tagged = unknown.trackByPath(tagged.path);
    missing = unknown.trackByPath(missing.path);
    assert(unknown.recordPlay(tagged.id, &error));
    assert(unknown.recordPlay(missing.id, &error));
    const auto unknownStats = unknown.listeningStats();
    assert(unknownStats.totalPlays == 2 && unknownStats.uniqueArtists == 1);
    assert(unknownStats.topArtists.size() == 1);
    assert(unknownStats.topArtists.first().name == "Unknown artist");
    assert(unknownStats.topArtists.first().plays == 1);

    Database grouping;
    assert(grouping.open(dir.filePath("grouping.db"), &error));
    QVector<Track> groupingTracks;
    const auto addGrouping = [&](const QString &album, const QString &artist, const QString &tag = QString()) {
        Track t;
        t.path = dir.filePath(QString("group-%1").arg(groupingTracks.size()));
        t.title = t.path;
        t.album = album;
        t.artist = artist;
        t.albumArtist = tag;
        groupingTracks.append(t);
    };
    addGrouping("Record", "Main");
    addGrouping("Record", "Main, Guest");
    addGrouping("Record", "Main, Guest Two");
    addGrouping("Record", "Other", "Main"); // already in the destination group
    addGrouping("Elsewhere", "Main, Guest");
    addGrouping("Blocked", "Main");
    addGrouping("Blocked", "Main, Guest");
    addGrouping("Blocked", "Main, Guest", "Different");
    addGrouping("Ambiguous", "Main");
    addGrouping("Ambiguous", " Main ");
    addGrouping("Ambiguous", "Main, Guest");
    addGrouping("Comma", "Main, Band");
    addGrouping("Comma", "Main, Band, Guest");
    addGrouping("Unknown album", "Main");
    addGrouping("Unknown album", "Main, Guest");
    assert(grouping.reconcileSource(dir.path(), groupingTracks, &error).id > 0);
    const auto id = [&](int n) { return grouping.trackByPath(groupingTracks[n].path).id; };
    const auto suggestions = grouping.albumGroupingSuggestions(100, &error);
    assert(error.isEmpty() && suggestions.size() == 1);
    assert(suggestions[0].album == "Record" && suggestions[0].artist == "Main");
    assert((suggestions[0].trackIds == QVector<qint64>{id(1), id(2)}));
    assert((suggestions[0].baselineTrackIds == QVector<qint64>{id(0), id(3)}));
    assert(suggestions[0].baselineCount == 2 && suggestions[0].collaborationCount == 2);
    assert(grouping.albumArtistOverride(id(1)).isEmpty());
    assert(grouping.albumGroupingSuggestions(0, &error).isEmpty() && error.isEmpty());
    assert(grouping.reconcileSource(dir.path(), groupingTracks, &error).id > 0);
    const auto rescanned = grouping.albumGroupingSuggestions(1, &error);
    assert(rescanned.size() == 1 && rescanned[0].trackIds == suggestions[0].trackIds);
    assert(grouping.setAlbumArtistOverride({id(2)}, "Main", &error));
    const auto afterOverride = grouping.albumGroupingSuggestions(100, &error);
    assert(afterOverride.size() == 1 && afterOverride[0].trackIds == QVector<qint64>{id(1)});
    assert(afterOverride[0].baselineTrackIds.size() == 3);
    assert(!grouping.applyAlbumGroupingSuggestion(suggestions[0], &error) && !error.isEmpty());
    assert(grouping.albumArtistOverride(id(1)).isEmpty());
    sqlite3 *other = nullptr;
    assert(sqlite3_open(dir.filePath("grouping.db").toUtf8().constData(), &other) == SQLITE_OK);
    // The target query must use the NOCASE index while retaining exact binary identity.
    sqlite3_stmt *plan = nullptr;
    assert(sqlite3_prepare_v2(other,
        "EXPLAIN QUERY PLAN SELECT id, album, artist, album_artist, album_artist_override, title, path, year, disc_number, track_number "
        "FROM tracks WHERE album = ?1 COLLATE NOCASE AND album = ?1 COLLATE BINARY "
        "ORDER BY album COLLATE BINARY, id", -1, &plan, nullptr) == SQLITE_OK);
    bool usesAlbumIndex = false;
    while (sqlite3_step(plan) == SQLITE_ROW) {
        const char *detail = reinterpret_cast<const char *>(sqlite3_column_text(plan, 3));
        if (detail && QByteArray(detail).contains("SEARCH tracks USING INDEX idx_tracks_album"))
            usesAlbumIndex = true;
    }
    sqlite3_finalize(plan);
    assert(usesAlbumIndex);
    // Independently change every previewed identifying field on both a baseline
    // and a collaboration row, then restore it for the next case.
    assert(sqlite3_exec(other, "CREATE TEMP TABLE original_tracks AS SELECT * FROM tracks",
                        nullptr, nullptr, nullptr) == SQLITE_OK);
    const char *changes[] = {
        "title='Changed title'", "path='changed-path'", "year=2099",
        "disc_number=99", "track_number=99", "album='Changed album'",
        "artist='Changed artist'", "album_artist='Changed tag'",
        "album_artist_override='Changed override'"
    };
    for (int n : {0, 1}) {
        const qint64 trackId = id(n);
        for (const char *change : changes) {
            const auto before = grouping.albumGroupingSuggestions(100, &error);
            assert(before.size() == 1 && error.isEmpty());
            const QByteArray update = QString("UPDATE tracks SET %1 WHERE id=%2")
                                          .arg(QString::fromLatin1(change)).arg(trackId).toUtf8();
            assert(sqlite3_exec(other, update.constData(), nullptr, nullptr, nullptr) == SQLITE_OK);
            assert(!grouping.applyAlbumGroupingSuggestion(before[0], &error) && !error.isEmpty());
            const QByteArray restore = QString(
                "UPDATE tracks SET (title,path,year,disc_number,track_number,album,artist,album_artist,album_artist_override)="
                "(SELECT title,path,year,disc_number,track_number,album,artist,album_artist,album_artist_override "
                "FROM original_tracks WHERE id=%1) WHERE id=%1").arg(trackId).toUtf8();
            assert(sqlite3_exec(other, restore.constData(), nullptr, nullptr, nullptr) == SQLITE_OK);
        }
    }
    const QByteArray changeCredit = QString("UPDATE tracks SET artist='Main, Someone Else' WHERE id=%1")
                                        .arg(id(1)).toUtf8();
    assert(sqlite3_exec(other, changeCredit.constData(), nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(!grouping.applyAlbumGroupingSuggestion(afterOverride[0], &error) && !error.isEmpty());
    assert(grouping.albumArtistOverride(id(1)).isEmpty());
    const auto updated = grouping.albumGroupingSuggestions(100, &error);
    assert(updated.size() == 1);
    assert(sqlite3_exec(other, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(!grouping.applyAlbumGroupingSuggestion(updated[0], &error) && !error.isEmpty());
    assert(sqlite3_exec(other, "ROLLBACK", nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(sqlite3_exec(other,
        "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<4997) "
        "INSERT INTO tracks(path,title,album,artist) "
        "SELECT 'growth-'||i,'growth','Record','Unrelated' FROM n",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(!grouping.applyAlbumGroupingSuggestion(updated[0], &error));
    assert(error.contains("row limit"));
    assert(grouping.albumArtistOverride(id(1)).isEmpty());
    assert(sqlite3_exec(other, "DELETE FROM tracks WHERE path GLOB 'growth-*'",
                        nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(grouping.applyAlbumGroupingSuggestion(updated[0], &error));
    assert(grouping.albumArtistOverride(id(1)) == "Main");
    assert(!grouping.applyAlbumGroupingSuggestion(updated[0], &error) && !error.isEmpty());
    // A valid-looking pair in an oversized title must not leak out as a
    // partial suggestion, even when the destination itself is small.
    assert(sqlite3_exec(other,
        "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<10000) "
        "INSERT INTO tracks(path,title,album,artist) "
        "SELECT 'bulk-'||i,'bulk','Large',CASE WHEN i=1 THEN 'Bulk' "
        "WHEN i=2 THEN 'Bulk, Guest' ELSE 'Unrelated' END FROM n",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    const auto large = grouping.albumGroupingSuggestions(100, &error);
    assert(error.isEmpty() && large.isEmpty());
    assert(sqlite3_exec(other,
        "INSERT INTO tracks(path,title,album,artist) VALUES "
        "('neighbor-base','base','Larger','Neighbor'),"
        "('neighbor-guest','guest','Larger','Neighbor, Guest')",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    const auto neighboring = grouping.albumGroupingSuggestions(100, &error);
    assert(error.isEmpty() && neighboring.size() == 1 && neighboring[0].album == "Larger");
    assert(sqlite3_exec(other,
        "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<105) "
        "INSERT INTO tracks(path,title,album,artist) "
        "SELECT 'limit-base-'||i,'base','Limit-'||i,'Artist' FROM n",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(sqlite3_exec(other,
        "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<105) "
        "INSERT INTO tracks(path,title,album,artist) "
        "SELECT 'limit-guest-'||i,'guest','Limit-'||i,'Artist, Guest' FROM n",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(grouping.albumGroupingSuggestions(1000, &error).size() == 100 && error.isEmpty());
    assert(grouping.albumGroupingSuggestions(3, &error).size() == 3 && error.isEmpty());
    Database groupingReader;
    assert(groupingReader.openReadOnly(dir.filePath("grouping.db"), &error));
    assert(groupingReader.albumGroupingSuggestions(2, &error).size() == 2 && error.isEmpty());
    sqlite3_close(other);
    {
        const QString unicodePath = dir.filePath("unicode.db");
        Database unicode;
        assert(unicode.open(unicodePath, &error));
        Track base, guest, differentCase, differentUnicode;
        base.path = dir.filePath("unicode-base"); base.title = "Base"; base.album = QString::fromUtf8("Été");
        base.artist = "Artist";
        guest = base; guest.path = dir.filePath("unicode-guest"); guest.artist = "Artist, Guest";
        differentCase = base; differentCase.path = dir.filePath("unicode-case"); differentCase.album = QString::fromUtf8("été");
        differentUnicode = base; differentUnicode.path = dir.filePath("unicode-ascii"); differentUnicode.album = QString::fromUtf8("ÉTÉ");
        assert(unicode.reconcileSource(dir.path(), {base, guest, differentCase, differentUnicode}, &error).id > 0);
        const auto proposed = unicode.albumGroupingSuggestions(10, &error);
        assert(proposed.size() == 1 && proposed[0].album == base.album);
        Database writer;
        const auto permissions = QFileInfo(unicodePath).permissions();
        assert(writer.openExistingWritable(unicodePath, &error));
        assert(QFileInfo(unicodePath).permissions() == permissions);
        assert(writer.applyAlbumGroupingSuggestion(proposed[0], &error));
        assert(unicode.albumArtistOverride(unicode.trackByPath(guest.path).id) == "Artist");
        assert(unicode.albumArtistOverride(unicode.trackByPath(differentCase.path).id).isEmpty());
        assert(unicode.albumArtistOverride(unicode.trackByPath(differentUnicode.path).id).isEmpty());
    }
    Database closed;
    assert(closed.albumGroupingSuggestions(10, &error).isEmpty() && !error.isEmpty());
}
