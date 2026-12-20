#include "database.h"
#include <QTimeZone>
#include "homerecommendations.h"

#include <QDateTime>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <sqlite3.h>

QVariantList normalizeHomeSections(const QVariantList &sections) {
    QVariantMap continueSection;
    bool hasContinue = false;
    QVariantList rest;
    rest.reserve(sections.size());
    for (const QVariant &entry : sections) {
        QVariantMap map = entry.toMap();
        if (map.value(QStringLiteral("id")).toString() == QStringLiteral("continue")) {
            map.insert(QStringLiteral("pinned"), true);
            continueSection = map;
            hasContinue = true;
        } else {
            rest.append(map);
        }
    }
    QVariantList normalized;
    normalized.reserve(sections.size());
    if (hasContinue)
        normalized.append(continueSection);
    for (const QVariant &entry : rest)
        normalized.append(entry);
    return normalized;
}

QVariantMap Database::defaultHomePreferences() {
    QVariantList sections;
    for (const QString &id : {QStringLiteral("continue"), QStringLiteral("mixes"), QStringLiteral("recent"),
                              QStringLiteral("added"), QStringLiteral("dailyMix"), QStringLiteral("discover"),
                              QStringLiteral("onThisDay"), QStringLiteral("favorites"),
                              QStringLiteral("forgotten"), QStringLiteral("rotation"),
                              QStringLiteral("unplayedAlbums"), QStringLiteral("favoriteAlbums"), QStringLiteral("suggestedAlbums"), QStringLiteral("milestones"), QStringLiteral("genres")})
        sections.append(QVariantMap{{"id", id}, {"visible", id == "continue" || id == "mixes" || id == "recent" || id == "added" || id == "dailyMix" || id == "discover"}, {"pinned", id == "continue"}});
    return {{"version", 3}, {"density", "comfortable"}, {"sections", sections}};
}

namespace {

bool validHomePreferences(const QJsonObject &object) {
    if ((object.value("version") != QJsonValue(1) && object.value("version") != QJsonValue(2) && object.value("version") != QJsonValue(3)) || !object.value("density").isString())
        return false;
    const QString density = object.value("density").toString();
    if (density != "comfortable" && density != "compact")
        return false;
    if (!object.value("sections").isArray())
        return false;
    const QJsonArray sections = object.value("sections").toArray();
    const QSet<QString> allowed = {"continue", "mixes", "recent", "added", "onThisDay", "dailyMix", "favorites", "forgotten", "rotation", "discover", "unplayedAlbums", "favoriteAlbums", "suggestedAlbums", "milestones", "genres"};
    QSet<QString> seen;
    for (const QJsonValue &value : sections) {
        if (!value.isObject())
            return false;
        const QJsonObject section = value.toObject();
        const QString id = section.value("id").toString();
        if (!allowed.contains(id) || seen.contains(id) || !section.value("visible").isBool()
            || !section.value("pinned").isBool())
            return false;
        seen.insert(id);
    }
    return seen.contains("continue") && seen.contains("recent") && seen.contains("added") && seen.contains("discover");
}

class Stmt {
public:
    Stmt(sqlite3 *db, const char *sql) {
        sqlite3_prepare_v2(db, sql, -1, &m_stmt, nullptr);
    }
    ~Stmt() {
        if (m_stmt)
            sqlite3_finalize(m_stmt);
    }
    Stmt(const Stmt &) = delete;
    Stmt &operator=(const Stmt &) = delete;

    bool valid() const { return m_stmt != nullptr; }
    sqlite3_stmt *get() const { return m_stmt; }

    void reset() {
        if (m_stmt) {
            sqlite3_reset(m_stmt);
            sqlite3_clear_bindings(m_stmt);
        }
    }

    void bindInt64(int col, qint64 v) { sqlite3_bind_int64(m_stmt, col, v); }
    void bindInt(int col, int v) { sqlite3_bind_int(m_stmt, col, v); }
    void bindDouble(int col, double v) { sqlite3_bind_double(m_stmt, col, v); }
    void bindNull(int col) { sqlite3_bind_null(m_stmt, col); }
    void bindText(int col, const QString &s) {
        const QByteArray utf8 = s.toUtf8();
        sqlite3_bind_text(m_stmt, col, utf8.constData(), static_cast<int>(utf8.size()), SQLITE_TRANSIENT);
    }
    void bindNullableText(int col, const QString &s) {
        if (s.isEmpty())
            sqlite3_bind_null(m_stmt, col);
        else
            bindText(col, s);
    }

    int step() { return sqlite3_step(m_stmt); }

    qint64 colInt64(int col) const { return sqlite3_column_int64(m_stmt, col); }
    int colInt(int col) const { return sqlite3_column_int(m_stmt, col); }
    double colDouble(int col) const { return sqlite3_column_double(m_stmt, col); }
    bool colIsNull(int col) const { return sqlite3_column_type(m_stmt, col) == SQLITE_NULL; }
    QString colText(int col) const {
        const auto *raw = reinterpret_cast<const char *>(sqlite3_column_text(m_stmt, col));
        return raw ? QString::fromUtf8(raw, sqlite3_column_bytes(m_stmt, col)) : QString();
    }

private:
    sqlite3_stmt *m_stmt = nullptr;
};

QString encodeEqBands(const QVector<double> &bands) {
    QStringList parts;
    parts.reserve(10);
    for (int i = 0; i < 10; ++i) {
        const double val = i < bands.size() ? qBound(-12.0, bands[i], 12.0) : 0.0;
        parts << QString::number(val, 'f', 1);
    }
    return parts.join(',');
}

QVector<double> decodeEqBands(const QString &encoded) {
    QVector<double> out(10, 0.0);
    const QStringList parts = encoded.split(',', Qt::SkipEmptyParts);
    for (int i = 0; i < 10 && i < parts.size(); ++i) {
        bool ok = false;
        const double val = parts[i].toDouble(&ok);
        if (ok)
            out[i] = qBound(-12.0, val, 12.0);
    }
    return out;
}

Track readTrack(const Stmt &stmt, int offset = 0) {
    Track t;
    t.id = stmt.colInt64(offset + 0);
    t.path = stmt.colText(offset + 1);
    t.title = stmt.colText(offset + 2);
    t.artist = stmt.colText(offset + 3);
    t.albumArtist = stmt.colText(offset + 4);
    t.album = stmt.colText(offset + 5);
    t.trackNumber = stmt.colInt(offset + 6);
    t.discNumber = stmt.colInt(offset + 7);
    t.durationSeconds = stmt.colIsNull(offset + 8) ? -1 : stmt.colInt(offset + 8);
    t.artworkPath = stmt.colText(offset + 9);
    t.artworkAccent = stmt.colText(offset + 10);
    t.playCount = stmt.colInt(offset + 11);
    t.lastPlayedAt = stmt.colIsNull(offset + 12) ? 0 : stmt.colInt64(offset + 12);
    t.year = stmt.colInt(offset + 13);
    t.genre = stmt.colText(offset + 14);
    t.bitrate = stmt.colInt(offset + 15);
    t.sampleRate = stmt.colInt(offset + 16);
    t.codec = stmt.colText(offset + 17);
    return t;
}

QByteArray trackOrderClause(const QString &sortBy, bool ascending, const char *prefix = "") {
    const QByteArray dir = ascending ? " ASC" : " DESC";
    const QByteArray p(prefix);
    if (sortBy == QStringLiteral("artist"))
        return "COALESCE(NULLIF(" + p + "artist, ''), 'zzz') COLLATE NOCASE" + dir + ", " + p + "title COLLATE NOCASE ASC, " + p + "id ASC";
    if (sortBy == QStringLiteral("album"))
        return "COALESCE(NULLIF(" + p + "album, ''), 'zzz') COLLATE NOCASE" + dir + ", " + p + "disc_number ASC, " + p + "track_number ASC, " + p + "title COLLATE NOCASE ASC";
    if (sortBy == QStringLiteral("year"))
        return p + "year" + dir + ", " + p + "title COLLATE NOCASE ASC";
    if (sortBy == QStringLiteral("duration"))
        return "COALESCE(" + p + "duration_seconds, 0)" + dir + ", " + p + "title COLLATE NOCASE ASC";
    if (sortBy == QStringLiteral("added"))
        return p + "added_at" + dir + " NULLS LAST, " + p + "id" + dir;
    if (sortBy == QStringLiteral("plays"))
        return p + "play_count" + dir + ", " + p + "title COLLATE NOCASE ASC";
    return p + "title COLLATE NOCASE" + dir + ", " + p + "id ASC";
}

Album readAlbum(const Stmt &stmt) {
    Album a;
    a.title = stmt.colText(0);
    a.artist = stmt.colText(1);
    a.trackCount = stmt.colInt(2);
    a.totalDurationSeconds = stmt.colInt(3);
    a.artworkPath = stmt.colText(4);
    a.artworkAccent = stmt.colText(5);
    return a;
}

Artist readArtist(const Stmt &stmt) {
    Artist a;
    a.name = stmt.colText(0);
    a.albumCount = stmt.colInt(1);
    a.trackCount = stmt.colInt(2);
    return a;
}

LibrarySource readSource(const Stmt &stmt) {
    LibrarySource s;
    s.id = stmt.colInt64(0);
    s.path = stmt.colText(1);
    s.trackCount = stmt.colInt(2);
    s.lastScanAt = stmt.colIsNull(3) ? 0 : stmt.colInt64(3);
    return s;
}

constexpr const char *kTrackColumns =
    "id, path, title, artist, album_artist, album, track_number, disc_number, "
    "duration_seconds, artwork_path, artwork_accent, play_count, last_played_at, "
    "year, genre, bitrate, sample_rate, codec";

constexpr const char *kJoinedTrackColumns =
    "t.id, t.path, t.title, t.artist, t.album_artist, t.album, t.track_number, t.disc_number, "
    "t.duration_seconds, t.artwork_path, t.artwork_accent, t.play_count, t.last_played_at, "
    "t.year, t.genre, t.bitrate, t.sample_rate, t.codec";

constexpr const char *kAlbumArtistExpr =
    "COALESCE(NULLIF(album_artist_override, ''), NULLIF(album_artist, ''), NULLIF(artist, ''), 'Unknown artist')";

constexpr const char *kKnownAlbumArtistExpr =
    "COALESCE(NULLIF(album_artist_override, ''), NULLIF(album_artist, ''), artist, '')";

constexpr const char *kAlbumTitleExpr = "COALESCE(NULLIF(album, ''), 'Unknown album')";

} // namespace

Database::~Database() {
    if (m_db) {
        sqlite3_close(m_db);
        m_db = nullptr;
    }
}

bool Database::open(const QString &path, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (m_db) {
        sqlite3_close(m_db);
        m_db = nullptr;
    }
    const QFileInfo info(path);
    QDir().mkpath(info.absolutePath());

    const QByteArray utf8 = path.toUtf8();
    if (sqlite3_open_v2(utf8.constData(), &m_db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        nullptr)
        != SQLITE_OK) {
        if (error)
            *error = m_db ? QString::fromUtf8(sqlite3_errmsg(m_db)) : QStringLiteral("Could not open database.");
        if (m_db) {
            sqlite3_close(m_db);
            m_db = nullptr;
        }
        return false;
    }
    m_path = path;
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    sqlite3_busy_timeout(m_db, 5000);

    if (!exec("PRAGMA journal_mode = WAL;"
              "PRAGMA synchronous = NORMAL;"
              "PRAGMA foreign_keys = ON;"
              "PRAGMA temp_store = MEMORY;"
              "PRAGMA cache_size = -16000;"
              "PRAGMA mmap_size = 67108864;",
              error)) {
        sqlite3_close(m_db);
        m_db = nullptr;
        m_path.clear();
        return false;
    }
    if (!migrate(error)) {
        sqlite3_close(m_db);
        m_db = nullptr;
        m_path.clear();
        return false;
    }
    return true;
}

bool Database::openReadOnly(const QString &path, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (m_db)
        return false;
    const QByteArray utf8 = path.toUtf8();
    if (sqlite3_open_v2(utf8.constData(), &m_db, SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        if (error)
            *error = m_db ? QString::fromUtf8(sqlite3_errmsg(m_db)) : QStringLiteral("Could not open database.");
        if (m_db)
            sqlite3_close(m_db);
        m_db = nullptr;
        return false;
    }
    m_path = path;
    sqlite3_busy_timeout(m_db, 250);
    // Match read-write connection performance pragmas so background Home,
    // duplicate-review, and album-grouping workers avoid spilling temp B-trees.
    exec("PRAGMA temp_store = MEMORY;"
         "PRAGMA cache_size = -16000;"
         "PRAGMA mmap_size = 67108864;");
    return true;
}

bool Database::openExistingWritable(const QString &path, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (error) error->clear();
    if (m_db) {
        if (error) *error = QStringLiteral("Database is already open");
        return false;
    }
    const QByteArray utf8 = path.toUtf8();
    if (sqlite3_open_v2(utf8.constData(), &m_db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        if (error)
            *error = m_db ? QString::fromUtf8(sqlite3_errmsg(m_db)) : QStringLiteral("Could not open database.");
        if (m_db) sqlite3_close(m_db);
        m_db = nullptr;
        return false;
    }
    sqlite3_busy_timeout(m_db, 5000);
    if (!exec("PRAGMA foreign_keys = ON;", error)) {
        sqlite3_close(m_db);
        m_db = nullptr;
        return false;
    }
    m_path = path;
    return true;
}

bool Database::beginReadSnapshot(QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return false;
    }
    return exec("BEGIN;", error);
}

bool Database::exec(const char *sql, QString *error) const {
    char *errmsg = nullptr;
    const int rc = sqlite3_exec(m_db, sql, nullptr, nullptr, &errmsg);
    if (rc != SQLITE_OK) {
        if (error)
            *error = errmsg ? QString::fromUtf8(errmsg) : QString::fromUtf8(sqlite3_errmsg(m_db));
        sqlite3_free(errmsg);
        return false;
    }
    return true;
}

bool Database::migrate(QString *error) {
    if (!exec("CREATE TABLE IF NOT EXISTS schema_migrations ("
              "  version INTEGER PRIMARY KEY,"
              "  applied_at INTEGER NOT NULL DEFAULT (unixepoch())"
              ");",
              error)) {
        return false;
    }

    int version = 0;
    {
        Stmt s(m_db, "SELECT COALESCE(MAX(version), 0) FROM schema_migrations");
        if (s.valid() && s.step() == SQLITE_ROW)
            version = s.colInt(0);
    }

    if (version < 1) {
        const char *ddl = R"SQL(
            BEGIN IMMEDIATE;
            CREATE TABLE IF NOT EXISTS library_sources (
                id INTEGER PRIMARY KEY,
                path TEXT NOT NULL UNIQUE,
                added_at INTEGER NOT NULL DEFAULT (unixepoch()),
                last_scan_at INTEGER
            );
            CREATE TABLE IF NOT EXISTS tracks (
                id INTEGER PRIMARY KEY,
                path TEXT NOT NULL UNIQUE,
                title TEXT NOT NULL,
                artist TEXT,
                album_artist TEXT,
                album TEXT,
                track_number INTEGER NOT NULL DEFAULT 0,
                disc_number INTEGER NOT NULL DEFAULT 0,
                duration_seconds INTEGER,
                file_size INTEGER NOT NULL DEFAULT 0,
                modified_at INTEGER NOT NULL DEFAULT 0,
                artwork_path TEXT,
                artwork_accent TEXT,
                indexed_at INTEGER NOT NULL DEFAULT (unixepoch())
            );
            CREATE INDEX IF NOT EXISTS idx_tracks_title ON tracks(title COLLATE NOCASE);
            CREATE INDEX IF NOT EXISTS idx_tracks_artist ON tracks(artist COLLATE NOCASE);
            CREATE INDEX IF NOT EXISTS idx_tracks_album_artist ON tracks(album_artist COLLATE NOCASE);
            CREATE INDEX IF NOT EXISTS idx_tracks_album ON tracks(album COLLATE NOCASE);

            CREATE TABLE IF NOT EXISTS source_tracks (
                source_id INTEGER NOT NULL REFERENCES library_sources(id) ON DELETE CASCADE,
                track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,
                PRIMARY KEY(source_id, track_id)
            );
            CREATE INDEX IF NOT EXISTS idx_source_tracks_track ON source_tracks(track_id);

            CREATE TABLE IF NOT EXISTS favorites (
                track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
                added_at INTEGER NOT NULL DEFAULT (unixepoch())
            );

            CREATE TABLE IF NOT EXISTS playlists (
                id INTEGER PRIMARY KEY,
                name TEXT NOT NULL COLLATE NOCASE UNIQUE,
                created_at INTEGER NOT NULL DEFAULT (unixepoch())
            );

            CREATE TABLE IF NOT EXISTS playlist_tracks (
                playlist_id INTEGER NOT NULL REFERENCES playlists(id) ON DELETE CASCADE,
                track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,
                position INTEGER NOT NULL,
                PRIMARY KEY(playlist_id, track_id)
            );

            CREATE TABLE IF NOT EXISTS queue_items (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,
                position INTEGER NOT NULL
            );
            CREATE INDEX IF NOT EXISTS idx_queue_items_position ON queue_items(position);

            CREATE TABLE IF NOT EXISTS playback_settings (
                id INTEGER PRIMARY KEY CHECK(id = 1),
                current_queue_item_id INTEGER,
                volume REAL NOT NULL DEFAULT 1.0,
                muted INTEGER NOT NULL DEFAULT 0,
                shuffle INTEGER NOT NULL DEFAULT 0,
                repeat_mode TEXT NOT NULL DEFAULT 'off'
            );
            INSERT OR IGNORE INTO playback_settings(id) VALUES (1);
            INSERT OR IGNORE INTO schema_migrations(version) VALUES (1);
            COMMIT;
        )SQL";
        if (!exec(ddl, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }

    if (version < 2) {
        const char *ddl2 = R"SQL(
            BEGIN IMMEDIATE;
            ALTER TABLE tracks ADD COLUMN play_count INTEGER NOT NULL DEFAULT 0;
            ALTER TABLE tracks ADD COLUMN last_played_at INTEGER;

            CREATE TABLE IF NOT EXISTS play_history (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,
                played_at INTEGER NOT NULL DEFAULT (unixepoch())
            );
            CREATE INDEX IF NOT EXISTS idx_play_history_played_at ON play_history(played_at DESC);
            CREATE INDEX IF NOT EXISTS idx_play_history_track ON play_history(track_id);

            ALTER TABLE playback_settings ADD COLUMN position_seconds REAL NOT NULL DEFAULT 0.0;
            ALTER TABLE playback_settings ADD COLUMN gapless INTEGER NOT NULL DEFAULT 1;
            ALTER TABLE playback_settings ADD COLUMN crossfade_seconds REAL NOT NULL DEFAULT 0.0;
            ALTER TABLE playback_settings ADD COLUMN replaygain_mode TEXT NOT NULL DEFAULT 'off';
            ALTER TABLE playback_settings ADD COLUMN replaygain_preamp REAL NOT NULL DEFAULT 0.0;
            ALTER TABLE playback_settings ADD COLUMN eq_enabled INTEGER NOT NULL DEFAULT 0;
            ALTER TABLE playback_settings ADD COLUMN eq_preset TEXT NOT NULL DEFAULT 'Flat';
            ALTER TABLE playback_settings ADD COLUMN eq_bands TEXT NOT NULL DEFAULT '0,0,0,0,0,0,0,0,0,0';
            ALTER TABLE playback_settings ADD COLUMN output_device TEXT NOT NULL DEFAULT '';

            INSERT OR IGNORE INTO schema_migrations(version) VALUES (2);
            COMMIT;
        )SQL";
        if (!exec(ddl2, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }

    if (version < 3) {
        const char *ddl3 = R"SQL(
            BEGIN IMMEDIATE;
            ALTER TABLE tracks ADD COLUMN year INTEGER NOT NULL DEFAULT 0;
            ALTER TABLE tracks ADD COLUMN genre TEXT;
            ALTER TABLE tracks ADD COLUMN bitrate INTEGER NOT NULL DEFAULT 0;
            ALTER TABLE tracks ADD COLUMN sample_rate INTEGER NOT NULL DEFAULT 0;
            ALTER TABLE tracks ADD COLUMN codec TEXT;
            UPDATE tracks SET modified_at = 0 WHERE codec IS NULL;
            INSERT OR IGNORE INTO schema_migrations(version) VALUES (3);
            COMMIT;
        )SQL";
        if (!exec(ddl3, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }

    if (version < 4) {
        const char *ddl4 = R"SQL(
            BEGIN IMMEDIATE;
            ALTER TABLE playback_settings ADD COLUMN notifications_enabled INTEGER NOT NULL DEFAULT 1;
            ALTER TABLE playback_settings ADD COLUMN reduced_motion INTEGER NOT NULL DEFAULT 0;
            ALTER TABLE playback_settings ADD COLUMN visualizer_mode INTEGER NOT NULL DEFAULT 0;
            INSERT OR IGNORE INTO schema_migrations(version) VALUES (4);
            COMMIT;
        )SQL";
        if (!exec(ddl4, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }

    if (version < 5) {
        const char *ddl5 = R"SQL(
            BEGIN IMMEDIATE;
            ALTER TABLE playback_settings ADD COLUMN theme_mode TEXT NOT NULL DEFAULT 'desktop';
            ALTER TABLE playback_settings ADD COLUMN custom_accent TEXT NOT NULL DEFAULT '';
            ALTER TABLE playback_settings ADD COLUMN ambient_glow INTEGER NOT NULL DEFAULT 1;
            INSERT OR IGNORE INTO schema_migrations(version) VALUES (5);
            COMMIT;
        )SQL";
        if (!exec(ddl5, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }

    if (version < 6) {
        const char *ddl6 = R"SQL(
            BEGIN IMMEDIATE;
            ALTER TABLE playback_settings ADD COLUMN auto_fetch_lyrics INTEGER NOT NULL DEFAULT 0;
            INSERT OR IGNORE INTO schema_migrations(version) VALUES (6);
            COMMIT;
        )SQL";
        if (!exec(ddl6, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }

    if (version < 7) {
        const char *ddl7 = R"SQL(
            BEGIN IMMEDIATE;
            ALTER TABLE playback_settings ADD COLUMN auto_fetch_missing_on_launch INTEGER NOT NULL DEFAULT 0;
            INSERT OR IGNORE INTO schema_migrations(version) VALUES (7);
            COMMIT;
        )SQL";
        if (!exec(ddl7, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }

    if (version < 8) {
        const char *ddl8 = R"SQL(
            BEGIN IMMEDIATE;
            ALTER TABLE playback_settings ADD COLUMN visualizer_palette TEXT NOT NULL DEFAULT 'auto';
            ALTER TABLE playback_settings ADD COLUMN visualizer_custom_color TEXT NOT NULL DEFAULT '#00f5d4';
            ALTER TABLE playback_settings ADD COLUMN visualizer_sensitivity REAL NOT NULL DEFAULT 1.0;
            ALTER TABLE playback_settings ADD COLUMN visualizer_bar_style TEXT NOT NULL DEFAULT 'bars';
            ALTER TABLE playback_settings ADD COLUMN visualizer_peak_caps INTEGER NOT NULL DEFAULT 1;
            ALTER TABLE playback_settings ADD COLUMN visualizer_show_grid INTEGER NOT NULL DEFAULT 1;
            ALTER TABLE playback_settings ADD COLUMN visualizer_bloom_spin INTEGER NOT NULL DEFAULT 1;
            INSERT OR IGNORE INTO schema_migrations(version) VALUES (8);
            COMMIT;
        )SQL";
        if (!exec(ddl8, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }

    if (version < 9) {
        const char *ddl9 = R"SQL(
            BEGIN IMMEDIATE;
            ALTER TABLE playback_settings ADD COLUMN visualizer_lyrics_overlay INTEGER NOT NULL DEFAULT 1;
            INSERT OR IGNORE INTO schema_migrations(version) VALUES (9);
            COMMIT;
        )SQL";
        if (!exec(ddl9, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }

    if (version < 10) {
        const char *ddl10 = R"SQL(
            BEGIN IMMEDIATE;
            ALTER TABLE playback_settings ADD COLUMN onboarding_completed INTEGER NOT NULL DEFAULT 0;
            UPDATE playback_settings SET onboarding_completed = 1
                WHERE id = 1 AND EXISTS(SELECT 1 FROM library_sources LIMIT 1);
            CREATE INDEX IF NOT EXISTS idx_tracks_last_played ON tracks(last_played_at DESC) WHERE last_played_at IS NOT NULL;
            CREATE INDEX IF NOT EXISTS idx_tracks_play_count ON tracks(play_count DESC, last_played_at DESC) WHERE play_count > 0;
            CREATE INDEX IF NOT EXISTS idx_tracks_indexed_at ON tracks(indexed_at DESC, id DESC);
            CREATE INDEX IF NOT EXISTS idx_playlist_tracks_pos ON playlist_tracks(playlist_id, position);
            INSERT OR IGNORE INTO schema_migrations(version) VALUES (10);
            COMMIT;
        )SQL";
        if (!exec(ddl10, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }
    if (version < 11) {
        // Old indexed_at values are scan times, not recoverable import dates.
        // Leave existing tracks unknown; only new imports receive added_at.
        const char *ddl11 = R"SQL(
            BEGIN IMMEDIATE;
            ALTER TABLE tracks ADD COLUMN added_at INTEGER;
            CREATE INDEX idx_tracks_added_at ON tracks(added_at DESC, id DESC);
            INSERT INTO schema_migrations(version) VALUES (11);
            COMMIT;
        )SQL";
        if (!exec(ddl11, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }
    if (version < 12) {
        // NULL means unmeasured legacy history, not zero listening.
        const char *ddl12 = R"SQL(
            BEGIN IMMEDIATE;
            ALTER TABLE play_history ADD COLUMN listened_ms INTEGER CHECK(listened_ms >= 0);
            INSERT INTO schema_migrations(version) VALUES (12);
            COMMIT;
        )SQL";
        if (!exec(ddl12, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }
    if (version < 13) {
        const char *ddl13 = R"SQL(
            BEGIN IMMEDIATE;
            ALTER TABLE play_history ADD COLUMN outcome TEXT
                CHECK(outcome IS NULL OR outcome IN ('completed', 'skipped'));
            INSERT INTO schema_migrations(version) VALUES (13);
            COMMIT;
        )SQL";
        if (!exec(ddl13, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }
    if (version < 14) {
        const char *ddl14 = R"SQL(
            BEGIN IMMEDIATE;
            CREATE TABLE home_preferences (id INTEGER PRIMARY KEY CHECK(id = 1), data TEXT NOT NULL);
            INSERT INTO schema_migrations(version) VALUES (14);
            COMMIT;
        )SQL";
        if (!exec(ddl14, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }
    if (version < 15) {
        const char *ddl15 = R"SQL(
            BEGIN IMMEDIATE;
            CREATE INDEX idx_favorites_added_at ON favorites(added_at DESC, track_id DESC);
            INSERT INTO schema_migrations(version) VALUES (15);
            COMMIT;
        )SQL";
        if (!exec(ddl15, error)) {
            exec("ROLLBACK;");
            return false;
        }
    }
    if (version < 16) {
        if (!exec("BEGIN IMMEDIATE;"
                  "ALTER TABLE tracks ADD COLUMN album_artist_override TEXT;"
                  "INSERT INTO schema_migrations(version) VALUES (16);"
                  "COMMIT;", error)) {
            exec("ROLLBACK;");
            return false;
        }
    }
    if (version < 17) {
        if (!exec("BEGIN IMMEDIATE;"
                  "CREATE TABLE IF NOT EXISTS library_exclusions ("
                  "path TEXT PRIMARY KEY NOT NULL, excluded_at INTEGER NOT NULL DEFAULT (unixepoch()));"
                  "INSERT INTO schema_migrations(version) VALUES (17);"
                  "COMMIT;", error)) {
            exec("ROLLBACK;");
            return false;
        }
    }
    return true;
}

QVariantMap Database::listeningMilestones(QString *error, qint64 checkpointId) const {
    QMutexLocker lock(&m_mutex);
    if (error) error->clear();
    if (!m_db) {
        if (error) *error = QStringLiteral("No database connection");
        return {};
    }
    Stmt query(m_db, "SELECT COUNT(*), COALESCE(SUM(listened_ms), 0), "
                     "COALESCE(MAX(CASE WHEN id = ?1 THEN listened_ms END), 0) FROM play_history");
    if (query.valid())
        query.bindInt64(1, checkpointId);
    if (!query.valid() || query.step() != SQLITE_ROW) {
        if (error) *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return {};
    }
    return {{"starts", query.colInt64(0)}, {"milliseconds", query.colInt64(1)},
            {"_checkpoint", query.colInt64(2)}};
}

QVariantMap Database::homePreferences() const {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return defaultHomePreferences();
    Stmt query(m_db, "SELECT data FROM home_preferences WHERE id = 1");
    if (!query.valid() || query.step() != SQLITE_ROW)
        return defaultHomePreferences();
    const QJsonDocument document = QJsonDocument::fromJson(query.colText(0).toUtf8());
    if (!document.isObject() || !validHomePreferences(document.object()))
        return defaultHomePreferences();
    QVariantMap result = document.object().toVariantMap();
    QVariantList sections = result.value("sections").toList();
    QSet<QString> existing;
    bool allHidden = true;
    for (const QVariant &item : sections) {
        existing.insert(item.toMap().value("id").toString());
        allHidden = allHidden && !item.toMap().value("visible").toBool();
    }
    for (const QVariant &item : defaultHomePreferences().value("sections").toList()) {
        QVariantMap section = item.toMap();
        if (!existing.contains(section.value("id").toString())) {
            const QString id = section.value("id").toString();
            section.insert("visible", !allHidden && id != "milestones" && id != "genres" && id != "suggestedAlbums");
            sections.append(section);
        }
    }
    result.insert("sections", normalizeHomeSections(sections));
    result.insert("version", 3);
    return result;
}

QVariantList Database::homeGenres(QString *error) const {
    QMutexLocker lock(&m_mutex);
    if (error) error->clear();
    if (!m_db) {
        if (error) *error = QStringLiteral("No database connection");
        return {};
    }
    Stmt query(m_db, "SELECT genre, COUNT(*) AS n FROM tracks "
                     "WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) "
                     "AND genre IS NOT NULL AND trim(genre) != '' "
                     "GROUP BY genre ORDER BY n DESC, genre COLLATE NOCASE, genre LIMIT 12");
    QVariantList result;
    int rc = query.valid() ? query.step() : SQLITE_ERROR;
    while (rc == SQLITE_ROW) {
        result.append(QVariantMap{{"tag", query.colText(0)}, {"count", query.colInt64(1)}});
        rc = query.step();
    }
    if (rc != SQLITE_DONE) {
        if (error) *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return {};
    }
    return result;
}

bool Database::saveHomePreferences(const QVariantMap &preferences, QString *error) {
    QVariantMap normalized = preferences;
    if (normalized.contains(QStringLiteral("sections")))
        normalized.insert(QStringLiteral("sections"), normalizeHomeSections(normalized.value(QStringLiteral("sections")).toList()));
    const QJsonObject object = QJsonObject::fromVariantMap(normalized);
    if (!validHomePreferences(object)) {
        if (error)
            *error = QStringLiteral("Invalid Home preferences");
        return false;
    }
    QMutexLocker lock(&m_mutex);
    if (!m_db) {
        if (error)
            *error = QStringLiteral("Database is not open");
        return false;
    }
    Stmt query(m_db, "INSERT INTO home_preferences(id, data) VALUES (1, ?1) "
                     "ON CONFLICT(id) DO UPDATE SET data = excluded.data");
    if (query.valid()) {
        query.bindText(1, QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)));
        if (query.step() == SQLITE_DONE)
            return true;
    }
    if (error)
        *error = QString::fromUtf8(sqlite3_errmsg(m_db));
    return false;
}

LibrarySource Database::reconcileSource(const QString &rootPath, const QVector<Track> &tracks, QString *error) {
    QMutexLocker lock(&m_mutex);
    LibrarySource result;
    if (!m_db)
        return result;

    const QString canonical = QFileInfo(rootPath).canonicalFilePath().isEmpty()
                                  ? QDir::cleanPath(rootPath)
                                  : QFileInfo(rootPath).canonicalFilePath();

    if (!exec("BEGIN IMMEDIATE;", error))
        return result;

    auto rollback = [&] {
        if (error && error->isEmpty())
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        exec("ROLLBACK;");
    };

    qint64 sourceId = 0;
    {
        Stmt upsertSource(m_db,
                          "INSERT INTO library_sources(path, last_scan_at) VALUES (?1, unixepoch()) "
                          "ON CONFLICT(path) DO UPDATE SET last_scan_at = unixepoch()");
        upsertSource.bindText(1, canonical);
        if (upsertSource.step() != SQLITE_DONE) {
            rollback();
            return result;
        }

        Stmt getId(m_db, "SELECT id FROM library_sources WHERE path = ?1");
        getId.bindText(1, canonical);
        if (getId.step() != SQLITE_ROW) {
            rollback();
            return result;
        }
        sourceId = getId.colInt64(0);
    }

    {
        Stmt clearMembership(m_db, "DELETE FROM source_tracks WHERE source_id = ?1");
        clearMembership.bindInt64(1, sourceId);
        if (clearMembership.step() != SQLITE_DONE) {
            rollback();
            return result;
        }
    }

    {
        Stmt upsertTrack(
            m_db,
            "INSERT INTO tracks(path, title, artist, album_artist, album, track_number, disc_number, "
            "duration_seconds, file_size, modified_at, artwork_path, artwork_accent, year, genre, "
            "bitrate, sample_rate, codec, added_at) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15, ?16, ?17, unixepoch()) "
            "ON CONFLICT(path) DO UPDATE SET "
            "title = excluded.title, artist = excluded.artist, album_artist = excluded.album_artist, "
            "album = excluded.album, track_number = excluded.track_number, disc_number = excluded.disc_number, "
            "duration_seconds = excluded.duration_seconds, file_size = excluded.file_size, "
            "modified_at = excluded.modified_at, "
            "artwork_path = COALESCE(excluded.artwork_path, tracks.artwork_path), "
            "artwork_accent = COALESCE(excluded.artwork_accent, tracks.artwork_accent), "
            "year = excluded.year, genre = excluded.genre, bitrate = excluded.bitrate, "
            "sample_rate = excluded.sample_rate, codec = excluded.codec, "
            "indexed_at = unixepoch() "
            "RETURNING id");

        Stmt addMembership(m_db, "INSERT OR IGNORE INTO source_tracks(source_id, track_id) VALUES (?1, ?2)");

        for (const Track &t : tracks) {
            upsertTrack.reset();
            upsertTrack.bindText(1, t.path);
            upsertTrack.bindText(2, t.title);
            upsertTrack.bindNullableText(3, t.artist);
            upsertTrack.bindNullableText(4, t.albumArtist);
            upsertTrack.bindNullableText(5, t.album);
            upsertTrack.bindInt(6, t.trackNumber);
            upsertTrack.bindInt(7, t.discNumber);
            if (t.durationSeconds >= 0)
                upsertTrack.bindInt(8, t.durationSeconds);
            else
                upsertTrack.bindNull(8);
            upsertTrack.bindInt64(9, t.fileSize);
            upsertTrack.bindInt64(10, t.modifiedAt);
            upsertTrack.bindNullableText(11, t.artworkPath);
            upsertTrack.bindNullableText(12, t.artworkAccent);
            upsertTrack.bindInt(13, t.year);
            upsertTrack.bindNullableText(14, t.genre);
            upsertTrack.bindInt(15, t.bitrate);
            upsertTrack.bindInt(16, t.sampleRate);
            upsertTrack.bindNullableText(17, t.codec);

            if (upsertTrack.step() != SQLITE_ROW) {
                rollback();
                return result;
            }
            const qint64 trackId = upsertTrack.colInt64(0);
            upsertTrack.reset();

            addMembership.reset();
            addMembership.bindInt64(1, sourceId);
            addMembership.bindInt64(2, trackId);
            if (addMembership.step() != SQLITE_DONE) {
                rollback();
                return result;
            }
        }
    }

    if (!exec("DELETE FROM tracks WHERE NOT EXISTS ("
              "  SELECT 1 FROM source_tracks WHERE source_tracks.track_id = tracks.id"
              ") AND NOT EXISTS (SELECT 1 FROM library_exclusions WHERE library_exclusions.path = tracks.path);",
              error)) {
        exec("ROLLBACK;");
        return result;
    }

    {
        Stmt querySource(
            m_db,
            "SELECT s.id, s.path, COUNT(t.id), s.last_scan_at "
            "FROM library_sources s LEFT JOIN source_tracks st ON st.source_id = s.id "
            "LEFT JOIN tracks t ON t.id = st.track_id "
            "  AND NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = t.path) "
            "WHERE s.id = ?1 GROUP BY s.id");
        querySource.bindInt64(1, sourceId);
        if (querySource.step() == SQLITE_ROW)
            result = readSource(querySource);
    }

    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return {};
    }
    return result;
}

QVector<LibrarySource> Database::sources() const {
    QMutexLocker lock(&m_mutex);
    QVector<LibrarySource> out;
    if (!m_db)
        return out;
    Stmt s(m_db,
           "SELECT s.id, s.path, COUNT(t.id), s.last_scan_at "
           "FROM library_sources s LEFT JOIN source_tracks st ON st.source_id = s.id "
           "LEFT JOIN tracks t ON t.id = st.track_id "
           "  AND NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = t.path) "
           "GROUP BY s.id ORDER BY s.added_at, s.id");
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readSource(s));
    return out;
}

LibrarySource Database::sourceById(qint64 id, bool *found) const {
    QMutexLocker lock(&m_mutex);
    if (found)
        *found = false;
    if (!m_db)
        return {};
    Stmt s(m_db,
           "SELECT s.id, s.path, COUNT(t.id), s.last_scan_at "
           "FROM library_sources s LEFT JOIN source_tracks st ON st.source_id = s.id "
           "LEFT JOIN tracks t ON t.id = st.track_id "
           "  AND NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = t.path) "
           "WHERE s.id = ?1 GROUP BY s.id");
    s.bindInt64(1, id);
    if (s.valid() && s.step() == SQLITE_ROW) {
        if (found)
            *found = true;
        return readSource(s);
    }
    return {};
}

QHash<QString, Track> Database::sourceScanCache(qint64 sourceId) const {
    QMutexLocker lock(&m_mutex);
    QHash<QString, Track> cache;
    if (!m_db)
        return cache;
    const QByteArray sql =
        QByteArray("SELECT ") + kJoinedTrackColumns
        + ", t.file_size, t.modified_at FROM source_tracks st JOIN tracks t ON t.id = st.track_id "
          "WHERE st.source_id = ?1";
    Stmt s(m_db, sql.constData());
    s.bindInt64(1, sourceId);
    while (s.valid() && s.step() == SQLITE_ROW) {
        Track t = readTrack(s, 0);
        t.fileSize = s.colInt64(18);
        t.modifiedAt = s.colInt64(19);
        cache.insert(t.path, t);
    }
    return cache;
}

bool Database::removeSource(qint64 sourceId, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    if (!exec("BEGIN IMMEDIATE;", error))
        return false;

    Stmt delSource(m_db, "DELETE FROM library_sources WHERE id = ?1");
    delSource.bindInt64(1, sourceId);
    if (delSource.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        exec("ROLLBACK;");
        return false;
    }

    if (!exec("DELETE FROM tracks WHERE NOT EXISTS ("
              "  SELECT 1 FROM source_tracks WHERE source_tracks.track_id = tracks.id"
              ") AND NOT EXISTS (SELECT 1 FROM library_exclusions WHERE library_exclusions.path = tracks.path); COMMIT;",
              error)) {
        exec("ROLLBACK;");
        return false;
    }
    return true;
}

namespace {

bool isCanonicalReadableFile(const QString &path) {
    if (path.isEmpty())
        return false;
    const QFileInfo file(path);
    return file.isFile() && file.isReadable() && file.canonicalFilePath() == path;
}

} // namespace

bool Database::excludeTrack(qint64 trackId, QString *error) {
    return excludeTracks({trackId}, error);
}

bool Database::excludeTracks(const QVector<qint64> &trackIds, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (error)
        error->clear();
    if (!m_db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return false;
    }
    if (trackIds.isEmpty()) {
        if (error)
            *error = QStringLiteral("No tracks selected");
        return false;
    }
    QSet<qint64> seen;
    for (qint64 trackId : trackIds) {
        if (trackId <= 0) {
            if (error)
                *error = QStringLiteral("Track not found");
            return false;
        }
        if (seen.contains(trackId)) {
            if (error)
                *error = QStringLiteral("Duplicate track in selection");
            return false;
        }
        seen.insert(trackId);
    }
    if (!exec("BEGIN IMMEDIATE;", error))
        return false;
    Stmt insert(m_db, "INSERT INTO library_exclusions(path) "
                      "SELECT path FROM tracks WHERE id = ?1 "
                      "ON CONFLICT(path) DO NOTHING");
    Stmt check(m_db, "SELECT 1 FROM tracks t JOIN library_exclusions e ON e.path = t.path WHERE t.id = ?1");
    if (!insert.valid() || !check.valid()) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        exec("ROLLBACK;");
        return false;
    }
    for (qint64 trackId : trackIds) {
        insert.reset();
        insert.bindInt64(1, trackId);
        if (insert.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return false;
        }
        // An already-excluded track is a successful no-op, but an unknown ID
        // must fail the entire transaction so no partial writes occur.
        check.reset();
        check.bindInt64(1, trackId);
        if (check.step() != SQLITE_ROW) {
            if (error)
                *error = QStringLiteral("Track not found");
            exec("ROLLBACK;");
            return false;
        }
    }
    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return false;
    }
    return true;
}

bool Database::restoreExcludedTrack(qint64 trackId, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (error)
        error->clear();
    if (!m_db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return false;
    }
    if (!exec("BEGIN IMMEDIATE;", error))
        return false;
    Stmt query(m_db, "SELECT t.path, EXISTS(SELECT 1 FROM source_tracks s WHERE s.track_id = t.id) "
                     "FROM tracks t JOIN library_exclusions e ON e.path = t.path WHERE t.id = ?1");
    if (!query.valid()) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        exec("ROLLBACK;");
        return false;
    }
    query.bindInt64(1, trackId);
    if (query.step() != SQLITE_ROW) {
        if (error)
            *error = QStringLiteral("Excluded track not found");
        exec("ROLLBACK;");
        return false;
    }
    const QString path = query.colText(0);
    const bool hasSource = query.colInt(1) != 0;
    const bool fileAvailable = isCanonicalReadableFile(path);
    if (!fileAvailable) {
        if (error)
            *error = QStringLiteral("Audio file is missing or unreadable; the track remains hidden");
        exec("ROLLBACK;");
        return false;
    }
    if (!hasSource) {
        if (error)
            *error = QStringLiteral("No library folder currently contains this track; the track remains hidden");
        exec("ROLLBACK;");
        return false;
    }
    Stmt remove(m_db, "DELETE FROM library_exclusions WHERE path = ?1");
    if (!remove.valid()) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        exec("ROLLBACK;");
        return false;
    }
    remove.bindText(1, path);
    if (remove.step() != SQLITE_DONE || !exec("COMMIT;", error)) {
        if (error && error->isEmpty())
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        exec("ROLLBACK;");
        return false;
    }
    return true;
}

QSet<qint64> Database::excludedTrackIds() const {
    QMutexLocker lock(&m_mutex);
    QSet<qint64> ids;
    if (!m_db)
        return ids;
    Stmt s(m_db, "SELECT t.id FROM tracks t JOIN library_exclusions e ON e.path = t.path");
    while (s.valid() && s.step() == SQLITE_ROW)
        ids.insert(s.colInt64(0));
    return ids;
}

QVector<ExcludedTrack> Database::excludedTracks() const {
    QMutexLocker lock(&m_mutex);
    QVector<ExcludedTrack> out;
    if (!m_db)
        return out;
    const QByteArray sql =
        QByteArray("SELECT ") + kJoinedTrackColumns
        + ", e.excluded_at, EXISTS(SELECT 1 FROM source_tracks s WHERE s.track_id = t.id) "
          "FROM library_exclusions e JOIN tracks t ON t.path = e.path "
          "ORDER BY e.excluded_at DESC, lower(t.title), t.id";
    Stmt s(m_db, sql.constData());
    while (s.valid() && s.step() == SQLITE_ROW) {
        ExcludedTrack entry;
        entry.track = readTrack(s, 0);
        entry.excludedAt = s.colInt64(18);
        entry.hasSource = s.colInt(19) != 0;
        entry.fileAvailable = isCanonicalReadableFile(entry.track.path);
        out.append(std::move(entry));
    }
    return out;
}

bool Database::isTrackExcluded(qint64 trackId) const {
    QMutexLocker lock(&m_mutex);
    if (!m_db || trackId <= 0)
        return false;
    Stmt s(m_db, "SELECT 1 FROM tracks t JOIN library_exclusions e ON e.path = t.path WHERE t.id = ?1");
    s.bindInt64(1, trackId);
    return s.valid() && s.step() == SQLITE_ROW;
}

QStringList Database::readLegacySourcePaths(const QString &legacyDbPath) const {
    QStringList paths;
    if (!QFileInfo::exists(legacyDbPath))
        return paths;
    sqlite3 *legacy = nullptr;
    const QByteArray utf8 = legacyDbPath.toUtf8();
    if (sqlite3_open_v2(utf8.constData(), &legacy, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        if (legacy)
            sqlite3_close(legacy);
        return paths;
    }
    {
        Stmt s(legacy, "SELECT path FROM library_sources ORDER BY id");
        while (s.valid() && s.step() == SQLITE_ROW) {
            const QString p = s.colText(0);
            if (!p.isEmpty() && QFileInfo(p).isDir())
                paths << p;
        }
    }
    sqlite3_close(legacy);
    return paths;
}

int Database::trackCount() const {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return 0;
    Stmt s(m_db, "SELECT COUNT(*) FROM tracks WHERE NOT EXISTS "
                 "(SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path)");
    return (s.valid() && s.step() == SQLITE_ROW) ? s.colInt(0) : 0;
}

QVector<Track> Database::allTracks(const QString &sortBy, bool ascending) const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (!m_db)
        return out;
    {
        Stmt c(m_db, "SELECT COUNT(*) FROM tracks");
        if (c.valid() && c.step() == SQLITE_ROW)
            out.reserve(c.colInt(0));
    }
    const QByteArray sql =
        QByteArray("SELECT ") + kTrackColumns
        + " FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) ORDER BY "
        + trackOrderClause(sortBy, ascending);
    Stmt s(m_db, sql.constData());
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readTrack(s));
    return out;
}

QVector<Track> Database::filteredTracks(const QString &genre, const QString &sourcePath, const QString &filter,
                                        const QString &sortBy, bool ascending) const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (!m_db)
        return out;
    QByteArray sql = QByteArray("SELECT ") + kTrackColumns
                     + " FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path)";
    if (!genre.isEmpty())
        sql += " AND genre = ?1";
    if (!sourcePath.isEmpty())
        // Preserve the folder view's case-sensitive path-prefix semantics, even
        // for overlapping sources with independently reconciled memberships.
        sql += " AND substr(path, 1, length(?2)) = ?2 COLLATE BINARY";
    if (filter == QStringLiteral("recent"))
        sql += " AND last_played_at IS NOT NULL ORDER BY last_played_at DESC, id LIMIT 100";
    else if (filter == QStringLiteral("most_played"))
        sql += " AND play_count > 0 ORDER BY play_count DESC, last_played_at DESC, lower(title) LIMIT 100";
    else if (filter == QStringLiteral("added"))
        sql += " AND added_at IS NOT NULL ORDER BY added_at DESC, id DESC LIMIT 100";
    else if (filter == QStringLiteral("duplicates"))
        sql += " AND (lower(title), lower(COALESCE(artist, ''))) IN ("
               "SELECT lower(title), lower(COALESCE(artist, '')) FROM tracks "
               "WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) "
               "GROUP BY lower(title), lower(COALESCE(artist, '')) HAVING COUNT(*) > 1)"
               " ORDER BY lower(title), lower(COALESCE(artist, '')), bitrate DESC, id";
    else
        sql += " ORDER BY " + trackOrderClause(sortBy, ascending);
    Stmt s(m_db, sql.constData());
    if (!genre.isEmpty())
        s.bindText(1, genre);
    if (!sourcePath.isEmpty()) {
        const QString prefix = sourcePath.endsWith(QLatin1Char('/')) ? sourcePath : sourcePath + QLatin1Char('/');
        s.bindText(2, prefix);
    }
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readTrack(s));
    return out;
}

Track Database::trackById(qint64 id, bool *found) const {
    QMutexLocker lock(&m_mutex);
    if (found)
        *found = false;
    if (!m_db)
        return {};
    const QByteArray sql = QByteArray("SELECT ") + kTrackColumns + " FROM tracks WHERE id = ?1";
    Stmt s(m_db, sql.constData());
    s.bindInt64(1, id);
    if (s.valid() && s.step() == SQLITE_ROW) {
        if (found)
            *found = true;
        return readTrack(s);
    }
    return {};
}

Track Database::trackByPath(const QString &canonicalPath, bool *found) const {
    QMutexLocker lock(&m_mutex);
    if (found)
        *found = false;
    if (!m_db)
        return {};
    const QByteArray sql = QByteArray("SELECT ") + kTrackColumns + " FROM tracks WHERE path = ?1";
    Stmt s(m_db, sql.constData());
    s.bindText(1, canonicalPath);
    if (s.valid() && s.step() == SQLITE_ROW) {
        if (found)
            *found = true;
        return readTrack(s);
    }
    return {};
}

QVector<Album> Database::albums() const {
    QMutexLocker lock(&m_mutex);
    QVector<Album> out;
    if (!m_db)
        return out;
    const QByteArray sql =
        QByteArray("SELECT ") + kAlbumTitleExpr + ", " + kAlbumArtistExpr
        + ", COUNT(*), COALESCE(SUM(duration_seconds), 0), MIN(artwork_path), MIN(artwork_accent) "
          "FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) GROUP BY "
        + kAlbumTitleExpr + ", " + kAlbumArtistExpr + " ORDER BY lower(" + kAlbumTitleExpr + "), lower("
        + kAlbumArtistExpr + ")";
    Stmt s(m_db, sql.constData());
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readAlbum(s));
    return out;
}

QVector<Album> Database::homeRecommendationAlbums(bool favorites, int limit, QString *error, bool suggestions) const {
    QMutexLocker lock(&m_mutex);
    QVector<Album> out;
    if (error)
        error->clear();
    if (!m_db) {
        if (error) *error = QStringLiteral("Database is not open");
        return out;
    }
    const QByteArray seeds = QByteArray("SELECT ") + kAlbumArtistExpr
        + " FROM tracks JOIN favorites ON favorites.track_id = tracks.id WHERE NOT EXISTS "
          "(SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) AND trim(" + kAlbumTitleExpr
        + ") <> '' AND trim(" + kAlbumTitleExpr + ") <> 'Unknown album' COLLATE NOCASE AND trim("
        + kAlbumArtistExpr + ") <> '' AND trim(" + kAlbumArtistExpr
        + ") <> 'Unknown artist' COLLATE NOCASE";
    const QByteArray sql = QByteArray("SELECT ") + kAlbumTitleExpr + ", " + kAlbumArtistExpr
        + ", COUNT(*), COALESCE(SUM(duration_seconds), 0), MIN(artwork_path), MIN(artwork_accent) "
          "FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) AND trim(" + kAlbumTitleExpr + ") <> '' AND trim(" + kAlbumArtistExpr
        + ") <> '' AND trim(" + kAlbumTitleExpr + ") <> 'Unknown album' COLLATE NOCASE AND trim("
        + kAlbumArtistExpr + ") <> 'Unknown artist' COLLATE NOCASE "
        + (suggestions ? QByteArray("AND ") + kAlbumArtistExpr + " IN (" + seeds + ") " : QByteArray())
        + "GROUP BY "
        + kAlbumTitleExpr + ", " + kAlbumArtistExpr
        + (suggestions ? " HAVING MAX(EXISTS(SELECT 1 FROM favorites WHERE track_id = tracks.id)) = 0 AND MAX(play_count) > 0 "
           : favorites ? " HAVING MAX(EXISTS(SELECT 1 FROM favorites WHERE track_id = tracks.id)) = 1 "
                     : " HAVING MIN(play_count) = 0 AND MAX(play_count) = 0 ")
        + "ORDER BY lower(" + kAlbumTitleExpr + "), lower(" + kAlbumArtistExpr + "), "
        + kAlbumTitleExpr + ", " + kAlbumArtistExpr + " LIMIT ?1";
    sqlite3_stmt *stmt = nullptr;
    int rc = sqlite3_prepare_v2(m_db, sql.constData(), -1, &stmt, nullptr);
    if (rc == SQLITE_OK)
        rc = sqlite3_bind_int(stmt, 1, qBound(0, limit, 100));
    if (rc == SQLITE_OK) {
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            Album album;
            album.title = QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0)));
            album.artist = QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1)));
            album.trackCount = sqlite3_column_int(stmt, 2);
            album.totalDurationSeconds = sqlite3_column_int(stmt, 3);
            const auto text = [stmt](int column) {
                const auto *value = sqlite3_column_text(stmt, column);
                return value ? QString::fromUtf8(reinterpret_cast<const char *>(value)) : QString();
            };
            album.artworkPath = text(4);
            album.artworkAccent = text(5);
            out.append(album);
        }
    }
    if (rc != SQLITE_DONE) {
        if (error) *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        out.clear();
    }
    sqlite3_finalize(stmt);
    return out;
}

QVector<Album> Database::albumsMissingArtwork() const {
    QMutexLocker lock(&m_mutex);
    QVector<Album> out;
    if (!m_db)
        return out;
    const QByteArray sql =
        QByteArray("SELECT ") + kAlbumTitleExpr + ", " + kAlbumArtistExpr
        + ", COUNT(*), COALESCE(SUM(duration_seconds), 0), MIN(artwork_path), MIN(artwork_accent) "
          "FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) GROUP BY "
        + kAlbumTitleExpr + ", " + kAlbumArtistExpr + " HAVING MIN(artwork_path) IS NULL ORDER BY lower("
        + kAlbumTitleExpr + ")";
    Stmt s(m_db, sql.constData());
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readAlbum(s));
    return out;
}

QVector<Track> Database::tracksNeedingAlbumMetadata() const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (!m_db)
        return out;
    const QByteArray sql =
        QByteArray("SELECT ") + kTrackColumns
        + " FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) AND "
          "(album IS NULL OR trim(album) = '' OR album = 'Unknown album' "
          "OR artist IS NULL OR trim(artist) = '' OR artist = 'Unknown artist') "
          "ORDER BY lower(title), id";
    Stmt s(m_db, sql.constData());
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readTrack(s));
    return out;
}

QVector<Album> Database::artistAlbums(const QString &artist) const {
    QMutexLocker lock(&m_mutex);
    QVector<Album> out;
    if (!m_db)
        return out;
    const QByteArray sql =
        QByteArray("SELECT ") + kAlbumTitleExpr + ", " + kAlbumArtistExpr
        + ", COUNT(*), COALESCE(SUM(duration_seconds), 0), MIN(artwork_path), MIN(artwork_accent) "
          "FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) AND ("
        + kAlbumArtistExpr + " = ?1 OR COALESCE(NULLIF(artist, ''), 'Unknown artist') = ?1) GROUP BY "
        + kAlbumTitleExpr + ", " + kAlbumArtistExpr + " ORDER BY lower(" + kAlbumTitleExpr + ")";
    Stmt s(m_db, sql.constData());
    s.bindText(1, artist);
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readAlbum(s));
    return out;
}

QVector<Artist> Database::artists() const {
    QMutexLocker lock(&m_mutex);
    QVector<Artist> out;
    if (!m_db)
        return out;
    const QByteArray sql =
        QByteArray("SELECT ") + kAlbumArtistExpr + ", COUNT(DISTINCT " + kAlbumTitleExpr
        + "), COUNT(*) FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) GROUP BY "
        + kAlbumArtistExpr + " ORDER BY lower(" + kAlbumArtistExpr + ")";
    Stmt s(m_db, sql.constData());
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readArtist(s));
    return out;
}

QVector<Track> Database::albumTracks(const QString &title, const QString &artist) const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (!m_db)
        return out;
    const QByteArray sql =
        QByteArray("SELECT ") + kTrackColumns + " FROM tracks WHERE NOT EXISTS "
        "(SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) AND " + kAlbumTitleExpr + " = ?1 AND "
        + kAlbumArtistExpr
        + " = ?2 ORDER BY CASE WHEN disc_number > 0 THEN disc_number ELSE 9999 END, "
          "CASE WHEN track_number > 0 THEN track_number ELSE 9999 END, lower(title), id";
    Stmt s(m_db, sql.constData());
    s.bindText(1, title);
    s.bindText(2, artist);
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readTrack(s));
    return out;
}

QVector<Track> Database::artistTracks(const QString &artist) const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (!m_db)
        return out;
    const QByteArray sql =
        QByteArray("SELECT ") + kTrackColumns + " FROM tracks WHERE NOT EXISTS "
        "(SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) AND (" + kAlbumArtistExpr
        + " = ?1 OR COALESCE(NULLIF(artist, ''), 'Unknown artist') = ?1) "
          "ORDER BY lower(COALESCE(album, '')), "
          "CASE WHEN disc_number > 0 THEN disc_number ELSE 9999 END, "
          "CASE WHEN track_number > 0 THEN track_number ELSE 9999 END, lower(title), id";
    Stmt s(m_db, sql.constData());
    s.bindText(1, artist);
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readTrack(s));
    return out;
}

SearchResults Database::search(const QString &query) const {
    QMutexLocker lock(&m_mutex);
    SearchResults out;
    const QString trimmed = query.trimmed();
    if (!m_db || trimmed.isEmpty())
        return out;

    QString escaped = trimmed;
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    escaped.replace(QLatin1Char('%'), QStringLiteral("\\%"));
    escaped.replace(QLatin1Char('_'), QStringLiteral("\\_"));
    const QString needle = QStringLiteral("%") + escaped + QStringLiteral("%");

    {
        const QByteArray sql =
            QByteArray("SELECT ") + kTrackColumns
            + " FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) AND "
              "(title LIKE ?1 ESCAPE '\\' COLLATE NOCASE OR artist LIKE ?1 ESCAPE '\\' COLLATE NOCASE "
              "OR album_artist LIKE ?1 ESCAPE '\\' COLLATE NOCASE OR album_artist_override LIKE ?1 ESCAPE '\\' COLLATE NOCASE "
              "OR album LIKE ?1 ESCAPE '\\' COLLATE NOCASE OR genre LIKE ?1 ESCAPE '\\' COLLATE NOCASE) "
              "ORDER BY title COLLATE NOCASE LIMIT 80";
        Stmt s(m_db, sql.constData());
        s.bindText(1, needle);
        while (s.valid() && s.step() == SQLITE_ROW)
            out.tracks.append(readTrack(s));
    }
    {
        const QByteArray sql =
            QByteArray("SELECT ") + kAlbumTitleExpr + ", " + kAlbumArtistExpr
            + ", COUNT(*), COALESCE(SUM(duration_seconds), 0), MIN(artwork_path), MIN(artwork_accent) "
              "FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) GROUP BY "
            + kAlbumTitleExpr + ", " + kAlbumArtistExpr
            + " HAVING MAX(CASE WHEN album LIKE ?1 ESCAPE '\\' COLLATE NOCASE OR artist LIKE ?1 ESCAPE '\\' COLLATE NOCASE "
              "OR album_artist LIKE ?1 ESCAPE '\\' COLLATE NOCASE OR album_artist_override LIKE ?1 ESCAPE '\\' COLLATE NOCASE "
              "OR genre LIKE ?1 ESCAPE '\\' COLLATE NOCASE "
              "THEN 1 ELSE 0 END) = 1 ORDER BY " + kAlbumTitleExpr + " COLLATE NOCASE LIMIT 24";
        Stmt s(m_db, sql.constData());
        s.bindText(1, needle);
        while (s.valid() && s.step() == SQLITE_ROW)
            out.albums.append(readAlbum(s));
    }
    {
        const QByteArray sql =
            QByteArray("SELECT ") + kAlbumArtistExpr + ", COUNT(DISTINCT " + kAlbumTitleExpr
            + "), COUNT(*) FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) GROUP BY "
            + kAlbumArtistExpr
            + " HAVING MAX(CASE WHEN artist LIKE ?1 ESCAPE '\\' COLLATE NOCASE OR album_artist LIKE ?1 ESCAPE '\\' COLLATE NOCASE "
              "OR album_artist_override LIKE ?1 ESCAPE '\\' COLLATE NOCASE THEN 1 ELSE 0 END) = 1 ORDER BY "
            + kAlbumArtistExpr + " COLLATE NOCASE LIMIT 24";
        Stmt s(m_db, sql.constData());
        s.bindText(1, needle);
        while (s.valid() && s.step() == SQLITE_ROW)
            out.artists.append(readArtist(s));
    }
    return out;
}

static QVector<AlbumGroupingSuggestion> groupingSuggestions(sqlite3 *db, int limit, QString *error,
                                                             const QString *targetAlbum = nullptr,
                                                             const QString *targetArtist = nullptr) {
    if (error) error->clear();
    if (!db) {
        if (error) *error = QStringLiteral("No database connection");
        return {};
    }
    if (limit <= 0) return {};
    limit = qMin(limit, 100);
    Stmt query(db, targetAlbum
        ? "SELECT id, album, artist, album_artist, album_artist_override, title, path, year, disc_number, track_number FROM tracks "
          "WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) "
          "AND album = ?1 COLLATE NOCASE AND album = ?1 COLLATE BINARY ORDER BY album COLLATE BINARY, id"
        : "SELECT id, album, artist, album_artist, album_artist_override, title, path, year, disc_number, track_number FROM tracks "
          "WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path) "
          "AND album IS NOT NULL AND album <> '' ORDER BY album COLLATE BINARY, id");
    if (!query.valid()) {
        if (error) *error = QString::fromUtf8(sqlite3_errmsg(db));
        return {};
    }
    if (targetAlbum) query.bindText(1, *targetAlbum);
    struct Baseline { int count = 0; bool conflict = false; };
    struct Guest { qint64 id; QString main; QString raw; };
    QHash<QString, Baseline> baselines;
    QHash<QString, QVector<qint64>> destination;
    QSet<QString> blockedCredits;
    QVector<Guest> guests;
    QVector<AlbumGroupingSuggestion> result;
    QCryptographicHash fingerprint(QCryptographicHash::Sha256);
    QString album;
    bool haveAlbum = false;
    constexpr int maxAlbumRows = 5000;
    int albumRows = 0;
    bool oversized = false;
    // Restrict plain names rather than attempting to parse artist credits.
    static const QRegularExpression credit(QStringLiteral(
        R"((?:\b(?:feat|featuring|ft|with|vs|versus|and|x)\b|[,;&/(){}\[\]]))"),
        QRegularExpression::CaseInsensitiveOption);
    const auto plain = [&](const QString &name) {
        const QString lower = name.toCaseFolded();
        return !name.isEmpty() && name == name.trimmed() && !credit.match(name).hasMatch()
            && lower != "unknown" && lower != "unknown artist" && lower != "various"
            && lower != "various artists" && lower != "v.a." && lower != "va";
    };
    const auto flush = [&]() {
        const QString albumName = album.trimmed().toCaseFolded();
        if (!haveAlbum || oversized || albumName.isEmpty() || albumName == "unknown"
            || albumName == "unknown album") return;
        QHash<QString, QVector<qint64>> matches;
        for (const Guest &guest : guests) {
            const auto it = baselines.constFind(guest.main);
            if (it != baselines.cend() && it->count && !it->conflict
                && !blockedCredits.contains(guest.raw))
                matches[guest.main].append(guest.id);
        }
        QStringList names = matches.keys();
        std::sort(names.begin(), names.end());
        for (const QString &name : names) {
            if (targetArtist && name != *targetArtist) continue;
            const auto &ids = matches[name];
            // Do not offer a partial selection when an album exceeds the safe cap.
            const auto &existing = destination[name];
            if (ids.size() > 500 || existing.size() > 500 || result.size() >= limit) continue;
            result.append({album, name, ids, existing, int(existing.size()), int(ids.size()), fingerprint.result()});
        }
    };
    int status;
    while ((status = query.step()) == SQLITE_ROW) {
        const QString title = query.colText(1);
        if (!haveAlbum || title != album) {
            flush();
            album = title;
            haveAlbum = true;
            baselines.clear();
            destination.clear();
            blockedCredits.clear();
            guests.clear();
            fingerprint.reset();
            albumRows = 0;
            oversized = false;
        }
        if (oversized) continue;
        if (++albumRows > maxAlbumRows) {
            if (targetAlbum) {
                if (error) *error = QStringLiteral("Suggestion is stale: album exceeds the row limit");
                return {};
            }
            if (!oversized) {
                oversized = true;
                baselines.clear();
                destination.clear();
                blockedCredits.clear();
                guests.clear();
            }
            continue;
        }
        const qint64 id = query.colInt64(0);
        const QString artist = query.colText(2);
        const QString tagged = query.colText(3);
        const QString override = query.colText(4);
        QByteArray row;
        QDataStream stream(&row, QIODevice::WriteOnly);
        stream << id << title << artist << tagged << override
               << query.colText(5) << query.colText(6)
               << query.colInt(7) << query.colInt(8) << query.colInt(9);
        fingerprint.addData(row);
        const QString effective = !override.isEmpty() ? override : (!tagged.isEmpty() ? tagged : artist);
        destination[effective].append(id);
        if (artist != artist.trimmed() && plain(artist.trimmed()))
            baselines[artist.trimmed()].conflict = true;
        if (plain(artist)) {
            auto &base = baselines[artist];
            if ((!tagged.isEmpty() && tagged != artist) || (!override.isEmpty() && override != artist))
                base.conflict = true;
            else
                ++base.count;
            continue;
        }
        if (!tagged.isEmpty() || !override.isEmpty()) blockedCredits.insert(artist);
        if (id <= 0 || !tagged.isEmpty() || !override.isEmpty()) continue;
        const QString raw = artist.trimmed();
        const qsizetype comma = raw.indexOf(QStringLiteral(", "));
        if (comma <= 0) continue;
        const QString main = raw.left(comma);
        if (!plain(main)) continue;
        const QStringList parts = raw.mid(comma + 2).split(QStringLiteral(", "));
        bool valid = !parts.isEmpty();
        for (const QString &part : parts)
            valid = valid && plain(part);
        if (valid) guests.append({id, main, artist});
    }
    if (status != SQLITE_DONE) {
        if (error) *error = QString::fromUtf8(sqlite3_errmsg(db));
        return {};
    }
    flush();
    return result;
}

QVector<AlbumGroupingSuggestion> Database::albumGroupingSuggestions(int limit, QString *error) const {
    QMutexLocker lock(&m_mutex);
    return groupingSuggestions(m_db, limit, error);
}

bool Database::applyAlbumGroupingSuggestion(const AlbumGroupingSuggestion &reviewed, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (error) error->clear();
    if (!m_db) {
        if (error) *error = QStringLiteral("No database connection");
        return false;
    }
    if (reviewed.trackIds.isEmpty() || reviewed.trackIds.size() > 500
        || reviewed.baselineTrackIds.isEmpty() || reviewed.baselineTrackIds.size() > 500) {
        if (error) *error = QStringLiteral("Invalid suggestion");
        return false;
    }
    if (!exec("BEGIN IMMEDIATE", error)) return false;
    QString queryError;
    const auto current = groupingSuggestions(m_db, 1, &queryError, &reviewed.album, &reviewed.artist);
    if (!queryError.isEmpty() || current.size() != 1
        || current[0].trackIds != reviewed.trackIds
        || current[0].baselineTrackIds != reviewed.baselineTrackIds
        || current[0].baselineCount != reviewed.baselineCount
        || current[0].collaborationCount != reviewed.collaborationCount
        || current[0].snapshotFingerprint != reviewed.snapshotFingerprint) {
        if (error) *error = queryError.isEmpty() ? QStringLiteral("Suggestion is stale") : queryError;
        exec("ROLLBACK");
        return false;
    }
    Stmt update(m_db, "UPDATE tracks SET album_artist_override = ?1 WHERE id = ?2");
    if (!update.valid()) {
        if (error) *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        exec("ROLLBACK");
        return false;
    }
    for (qint64 id : reviewed.trackIds) {
        update.bindText(1, reviewed.artist);
        update.bindInt64(2, id);
        if (update.step() != SQLITE_DONE || sqlite3_changes(m_db) != 1) {
            if (error) *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK");
            return false;
        }
        update.reset();
    }
    if (!exec("COMMIT", error)) {
        exec("ROLLBACK");
        return false;
    }
    return true;
}

QString Database::albumArtistOverride(qint64 trackId) const {
    QMutexLocker lock(&m_mutex);
    if (!m_db || trackId <= 0)
        return {};
    Stmt query(m_db, "SELECT album_artist_override FROM tracks WHERE id = ?1");
    if (!query.valid())
        return {};
    query.bindInt64(1, trackId);
    return query.step() == SQLITE_ROW ? query.colText(0) : QString();
}

bool Database::setAlbumArtistOverride(const QVector<qint64> &trackIds, const QString &value, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (error) error->clear();
    if (!m_db) {
        if (error) *error = QStringLiteral("No database connection");
        return false;
    }
    if (trackIds.isEmpty() || trackIds.size() > 10000 || value.size() > 512
        || (!value.isEmpty() && (value.trimmed().isEmpty() || value.contains(QChar::Null)))) {
        if (error) *error = QStringLiteral("Invalid track selection or album artist override");
        return false;
    }
    for (qint64 id : trackIds) {
        if (id <= 0) {
            if (error) *error = QStringLiteral("Invalid track ID");
            return false;
        }
    }
    if (!exec("BEGIN IMMEDIATE", error))
        return false;
    Stmt update(m_db, "UPDATE tracks SET album_artist_override = ?1 WHERE id = ?2");
    if (!update.valid()) {
        if (error) *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        exec("ROLLBACK");
        return false;
    }
    for (qint64 id : trackIds) {
        const QByteArray utf8 = value.toUtf8();
        const int bound = value.isEmpty()
            ? sqlite3_bind_null(update.get(), 1)
            : sqlite3_bind_text(update.get(), 1, utf8.constData(), int(utf8.size()), SQLITE_TRANSIENT);
        if (bound != SQLITE_OK || sqlite3_bind_int64(update.get(), 2, id) != SQLITE_OK
            || update.step() != SQLITE_DONE) {
            if (error) *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK");
            return false;
        }
        if (sqlite3_changes(m_db) != 1) {
            if (error) *error = QStringLiteral("Track ID %1 does not exist").arg(id);
            exec("ROLLBACK");
            return false;
        }
        update.reset();
    }
    if (!exec("COMMIT", error)) {
        exec("ROLLBACK");
        return false;
    }
    return true;
}

bool Database::setAlbumArtwork(const QString &title, const QString &artist, const QString &artworkPath,
                               const QString &artworkAccent, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    const QByteArray sql =
        QByteArray("UPDATE tracks SET artwork_path = ?1, artwork_accent = ?2 WHERE ") + kAlbumTitleExpr
        + " = ?3 AND " + kAlbumArtistExpr + " = ?4";
    Stmt s(m_db, sql.constData());
    s.bindText(1, artworkPath);
    s.bindNullableText(2, artworkAccent);
    s.bindText(3, title);
    s.bindText(4, artist);
    if (s.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return false;
    }
    return true;
}

bool Database::updateTrackMetadata(qint64 trackId, const Track &updated, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db || trackId <= 0)
        return false;
    Stmt s(m_db,
           "UPDATE tracks SET title = ?1, artist = ?2, album_artist = ?3, album = ?4, genre = ?5, "
           "year = ?6, track_number = ?7, disc_number = ?8, file_size = ?9, modified_at = ?10 "
           "WHERE id = ?11");
    s.bindText(1, updated.title);
    s.bindNullableText(2, updated.artist);
    s.bindNullableText(3, updated.albumArtist);
    s.bindNullableText(4, updated.album);
    s.bindNullableText(5, updated.genre);
    s.bindInt(6, updated.year);
    s.bindInt(7, updated.trackNumber);
    s.bindInt(8, updated.discNumber);
    s.bindInt64(9, updated.fileSize);
    s.bindInt64(10, updated.modifiedAt);
    s.bindInt64(11, trackId);
    if (s.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return false;
    }
    return true;
}

bool Database::applyMatchedTrackMetadata(qint64 trackId, const Track &matched, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db || trackId <= 0)
        return false;
    Stmt s(m_db,
           "UPDATE tracks SET artist = COALESCE(NULLIF(?1, ''), artist), "
           "album_artist = COALESCE(NULLIF(?2, ''), album_artist), "
           "album = COALESCE(NULLIF(?3, ''), album), "
           "year = CASE WHEN ?4 > 0 THEN ?4 ELSE year END, "
           "track_number = CASE WHEN ?5 > 0 THEN ?5 ELSE track_number END, "
           "artwork_path = COALESCE(NULLIF(?6, ''), artwork_path), "
           "artwork_accent = COALESCE(NULLIF(?7, ''), artwork_accent) "
           "WHERE id = ?8");
    s.bindNullableText(1, matched.artist);
    s.bindNullableText(2, matched.albumArtist);
    s.bindNullableText(3, matched.album);
    s.bindInt(4, matched.year);
    s.bindInt(5, matched.trackNumber);
    s.bindNullableText(6, matched.artworkPath);
    s.bindNullableText(7, matched.artworkAccent);
    s.bindInt64(8, trackId);
    if (s.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return false;
    }
    return true;
}

QSet<QString> Database::referencedArtworkPaths() const {
    QMutexLocker lock(&m_mutex);
    QSet<QString> out;
    if (!m_db)
        return out;
    Stmt s(m_db, "SELECT DISTINCT artwork_path FROM tracks WHERE artwork_path IS NOT NULL AND artwork_path != ''");
    while (s.valid() && s.step() == SQLITE_ROW)
        out.insert(s.colText(0));
    return out;
}

bool Database::updateArtworkAccents(const QHash<QString, QString> &accentByPath, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db || accentByPath.isEmpty())
        return true;
    if (!exec("BEGIN IMMEDIATE;", error))
        return false;

    Stmt upd(m_db, "UPDATE tracks SET artwork_accent = ?1 WHERE artwork_path = ?2");
    for (auto it = accentByPath.constBegin(); it != accentByPath.constEnd(); ++it) {
        if (it.key().isEmpty() || it.value().isEmpty())
            continue;
        upd.reset();
        upd.bindText(1, it.value());
        upd.bindText(2, it.key());
        if (upd.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return false;
        }
    }
    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return false;
    }
    return true;
}

QSet<qint64> Database::favoriteTrackIds() const {
    QMutexLocker lock(&m_mutex);
    QSet<qint64> ids;
    if (!m_db)
        return ids;
    Stmt s(m_db, "SELECT track_id FROM favorites");
    while (s.valid() && s.step() == SQLITE_ROW)
        ids.insert(s.colInt64(0));
    return ids;
}

QVector<Track> Database::favoriteTracks(const QString &sortBy, bool ascending) const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (!m_db)
        return out;
    const QByteArray order =
        sortBy == QStringLiteral("added")
            ? (ascending ? QByteArray("f.added_at ASC, t.id ASC") : QByteArray("f.added_at DESC, t.id ASC"))
            : trackOrderClause(sortBy, ascending, "t.");
    const QByteArray sql =
        QByteArray("SELECT ") + kJoinedTrackColumns + " FROM favorites f JOIN tracks t ON t.id = f.track_id ORDER BY "
        + order;
    Stmt s(m_db, sql.constData());
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readTrack(s));
    return out;
}

bool Database::toggleFavorite(qint64 trackId, bool *isNowFavorite, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    bool exists = false;
    {
        Stmt check(m_db, "SELECT EXISTS(SELECT 1 FROM favorites WHERE track_id = ?1)");
        check.bindInt64(1, trackId);
        if (check.step() == SQLITE_ROW)
            exists = check.colInt(0) != 0;
    }
    Stmt mutate(m_db, exists ? "DELETE FROM favorites WHERE track_id = ?1"
                             : "INSERT OR IGNORE INTO favorites(track_id) VALUES (?1)");
    mutate.bindInt64(1, trackId);
    if (mutate.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return false;
    }
    if (isNowFavorite)
        *isNowFavorite = !exists;
    return true;
}

int Database::setTracksFavorite(const QVector<qint64> &trackIds, bool favorite, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db || trackIds.isEmpty())
        return 0;
    if (!exec("BEGIN IMMEDIATE;", error))
        return 0;

    int changed = 0;
    Stmt mutate(m_db, favorite ? "INSERT OR IGNORE INTO favorites(track_id) VALUES (?1)"
                               : "DELETE FROM favorites WHERE track_id = ?1");
    for (qint64 id : trackIds) {
        if (id <= 0)
            continue;
        mutate.reset();
        mutate.bindInt64(1, id);
        if (mutate.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return 0;
        }
        if (sqlite3_changes(m_db) > 0)
            ++changed;
    }
    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return 0;
    }
    return changed;
}

QVector<Playlist> Database::playlists() const {
    QMutexLocker lock(&m_mutex);
    QVector<Playlist> out;
    if (!m_db)
        return out;
    QHash<qint64, int> indexById;
    {
        Stmt s(m_db,
               "SELECT p.id, p.name, COUNT(pt.track_id) "
               "FROM playlists p LEFT JOIN playlist_tracks pt ON pt.playlist_id = p.id "
               "GROUP BY p.id ORDER BY p.name COLLATE NOCASE, p.id");
        while (s.valid() && s.step() == SQLITE_ROW) {
            Playlist p;
            p.id = s.colInt64(0);
            p.name = s.colText(1);
            p.trackCount = s.colInt(2);
            indexById.insert(p.id, static_cast<int>(out.size()));
            out.append(std::move(p));
        }
    }
    if (!out.isEmpty()) {
        // Fetch up to 4 distinct cover paths per playlist in a single query (eliminates N+1).
        Stmt covers(
            m_db,
            "WITH unique_covers AS ("
            "  SELECT pt.playlist_id, t.artwork_path, MIN(pt.position) AS first_pos "
            "  FROM playlist_tracks pt JOIN tracks t ON t.id = pt.track_id "
            "  WHERE t.artwork_path IS NOT NULL AND t.artwork_path != '' "
            "  GROUP BY pt.playlist_id, t.artwork_path"
            "), ranked AS ("
            "  SELECT playlist_id, artwork_path, "
            "         ROW_NUMBER() OVER (PARTITION BY playlist_id ORDER BY first_pos) AS rn "
            "  FROM unique_covers"
            ") "
            "SELECT playlist_id, artwork_path FROM ranked WHERE rn <= 4 ORDER BY playlist_id, rn");
        while (covers.valid() && covers.step() == SQLITE_ROW) {
            const auto it = indexById.constFind(covers.colInt64(0));
            if (it != indexById.constEnd())
                out[it.value()].coverPaths << covers.colText(1);
        }
    }
    return out;
}

QStringList Database::playlistCoverPaths(qint64 playlistId) const {
    QMutexLocker lock(&m_mutex);
    QStringList out;
    if (!m_db || playlistId <= 0)
        return out;
    Stmt s(m_db,
           "SELECT DISTINCT t.artwork_path FROM playlist_tracks pt JOIN tracks t ON t.id = pt.track_id "
           "WHERE pt.playlist_id = ?1 AND t.artwork_path IS NOT NULL AND t.artwork_path != '' "
           "ORDER BY pt.position LIMIT 4");
    s.bindInt64(1, playlistId);
    while (s.valid() && s.step() == SQLITE_ROW)
        out << s.colText(0);
    return out;
}

Playlist Database::createPlaylist(const QString &name, QString *error) {
    QMutexLocker lock(&m_mutex);
    Playlist out;
    const QString trimmed = name.trimmed();
    if (!m_db || trimmed.isEmpty()) {
        if (error)
            *error = QStringLiteral("A playlist needs a name.");
        return out;
    }
    Stmt s(m_db, "INSERT INTO playlists(name) VALUES (?1)");
    s.bindText(1, trimmed);
    if (s.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return out;
    }
    out.id = sqlite3_last_insert_rowid(m_db);
    out.name = trimmed;
    out.trackCount = 0;
    return out;
}

bool Database::renamePlaylist(qint64 playlistId, const QString &name, QString *error) {
    QMutexLocker lock(&m_mutex);
    const QString trimmed = name.trimmed();
    if (!m_db || trimmed.isEmpty()) {
        if (error)
            *error = QStringLiteral("A playlist needs a name.");
        return false;
    }
    Stmt s(m_db, "UPDATE playlists SET name = ?1 WHERE id = ?2");
    s.bindText(1, trimmed);
    s.bindInt64(2, playlistId);
    if (s.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return false;
    }
    return true;
}

bool Database::deletePlaylist(qint64 playlistId, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    Stmt s(m_db, "DELETE FROM playlists WHERE id = ?1");
    s.bindInt64(1, playlistId);
    if (s.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return false;
    }
    return true;
}

QVector<Track> Database::playlistTracks(qint64 playlistId) const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (!m_db)
        return out;
    const QByteArray sql =
        QByteArray("SELECT ") + kJoinedTrackColumns
        + " FROM playlist_tracks pt JOIN tracks t ON t.id = pt.track_id "
          "WHERE pt.playlist_id = ?1 ORDER BY pt.position, t.id";
    Stmt s(m_db, sql.constData());
    s.bindInt64(1, playlistId);
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readTrack(s));
    return out;
}

bool Database::addToPlaylist(qint64 playlistId, qint64 trackId, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    int pos = 0;
    {
        Stmt maxPos(m_db, "SELECT COALESCE(MAX(position) + 1, 0) FROM playlist_tracks WHERE playlist_id = ?1");
        maxPos.bindInt64(1, playlistId);
        if (maxPos.step() == SQLITE_ROW)
            pos = maxPos.colInt(0);
    }
    Stmt ins(m_db, "INSERT OR IGNORE INTO playlist_tracks(playlist_id, track_id, position) VALUES (?1, ?2, ?3)");
    ins.bindInt64(1, playlistId);
    ins.bindInt64(2, trackId);
    ins.bindInt(3, pos);
    if (ins.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return false;
    }
    return true;
}

int Database::addTracksToPlaylist(qint64 playlistId, const QVector<qint64> &trackIds, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db || playlistId <= 0 || trackIds.isEmpty())
        return 0;
    if (!exec("BEGIN IMMEDIATE;", error))
        return 0;

    int pos = 0;
    {
        Stmt maxPos(m_db, "SELECT COALESCE(MAX(position) + 1, 0) FROM playlist_tracks WHERE playlist_id = ?1");
        maxPos.bindInt64(1, playlistId);
        if (maxPos.step() == SQLITE_ROW)
            pos = maxPos.colInt(0);
    }

    int added = 0;
    Stmt ins(m_db, "INSERT OR IGNORE INTO playlist_tracks(playlist_id, track_id, position) VALUES (?1, ?2, ?3)");
    for (qint64 trackId : trackIds) {
        if (trackId <= 0)
            continue;
        ins.reset();
        ins.bindInt64(1, playlistId);
        ins.bindInt64(2, trackId);
        ins.bindInt(3, pos);
        if (ins.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return 0;
        }
        if (sqlite3_changes(m_db) > 0) {
            ++pos;
            ++added;
        }
    }
    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return 0;
    }
    return added;
}

bool Database::removeFromPlaylist(qint64 playlistId, qint64 trackId, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    Stmt del(m_db, "DELETE FROM playlist_tracks WHERE playlist_id = ?1 AND track_id = ?2");
    del.bindInt64(1, playlistId);
    del.bindInt64(2, trackId);
    if (del.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return false;
    }
    return true;
}

bool Database::movePlaylistTrack(qint64 playlistId, qint64 trackId, int toIndex, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    if (!exec("BEGIN IMMEDIATE;", error))
        return false;

    QVector<qint64> ids;
    {
        Stmt sel(m_db, "SELECT track_id FROM playlist_tracks WHERE playlist_id = ?1 ORDER BY position");
        sel.bindInt64(1, playlistId);
        while (sel.valid() && sel.step() == SQLITE_ROW)
            ids.append(sel.colInt64(0));
    }
    const int from = ids.indexOf(trackId);
    if (from < 0) {
        exec("ROLLBACK;");
        return false;
    }
    const int clamped = qBound(0, toIndex, static_cast<int>(ids.size()) - 1);
    ids.move(from, clamped);

    Stmt upd(m_db, "UPDATE playlist_tracks SET position = ?1 WHERE playlist_id = ?2 AND track_id = ?3");
    for (int i = 0; i < ids.size(); ++i) {
        upd.reset();
        upd.bindInt(1, i);
        upd.bindInt64(2, playlistId);
        upd.bindInt64(3, ids[i]);
        if (upd.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return false;
        }
    }
    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return false;
    }
    return true;
}

ListeningStats Database::listeningStats(int days) const {
    QMutexLocker lock(&m_mutex);
    ListeningStats stats;
    if (!m_db)
        return stats;

    const QDateTime nowDt = QDateTime::currentDateTime();
    const qint64 nowEpoch = nowDt.toSecsSinceEpoch();
    const qint64 cutoff = days > 0 ? (nowEpoch - static_cast<qint64>(days) * 86400) : 0;

    // 1. Summary totals
    {
        const QByteArray sql = QByteArray("SELECT COUNT(*), "
               "COALESCE(SUM(h.listened_ms), 0) / 1000, "
               "COUNT(DISTINCT h.track_id), COUNT(DISTINCT CASE WHEN trim(") + kKnownAlbumArtistExpr
               + ") <> '' THEN " + kAlbumArtistExpr + " END), "
               "SUM(h.listened_ms IS NULL) "
               "FROM play_history h "
               "JOIN tracks t ON t.id = h.track_id "
               "WHERE h.played_at >= ?1";
        Stmt s(m_db, sql.constData());
        s.bindInt64(1, cutoff);
        if (s.valid() && s.step() == SQLITE_ROW) {
            stats.totalPlays = s.colInt(0);
            stats.totalSeconds = s.colInt64(1);
            stats.uniqueTracks = s.colInt(2);
            stats.uniqueArtists = s.colInt(3);
            stats.unmeasuredPlays = s.colInt(4);
        }
    }

    // 2. Top tracks
    {
        Stmt s(m_db,
               "SELECT t.id, t.title, COALESCE(t.artist, ''), COALESCE(t.album, ''), "
               "COALESCE(t.artwork_path, ''), COALESCE(t.artwork_accent, ''), "
               "COUNT(*) AS plays, "
               "COALESCE(SUM(h.listened_ms), 0) / 1000 AS secs "
               "FROM play_history h "
               "JOIN tracks t ON t.id = h.track_id "
               "WHERE h.played_at >= ?1 "
               "GROUP BY t.id "
               "ORDER BY plays DESC, MAX(h.played_at) DESC "
               "LIMIT 8");
        s.bindInt64(1, cutoff);
        while (s.valid() && s.step() == SQLITE_ROW) {
            TopTrackStat row;
            row.trackId = s.colInt64(0);
            row.title = s.colText(1);
            row.artist = s.colText(2);
            row.album = s.colText(3);
            row.artworkPath = s.colText(4);
            row.artworkAccent = s.colText(5);
            row.plays = s.colInt(6);
            row.seconds = s.colInt64(7);
            stats.topTracks.append(std::move(row));
        }
    }

    // 3. Top artists
    {
        const QByteArray sql = QByteArray("SELECT ") + kAlbumArtistExpr + " AS artist_name, "
               "COUNT(*) AS plays, "
               "COALESCE(SUM(h.listened_ms), 0) / 1000 AS secs, "
               "MAX(COALESCE(t.artwork_path, '')), MAX(COALESCE(t.artwork_accent, '')) "
               "FROM play_history h "
               "JOIN tracks t ON t.id = h.track_id "
               "WHERE h.played_at >= ?1 AND trim(" + kKnownAlbumArtistExpr + ") <> '' "
               "GROUP BY artist_name COLLATE BINARY "
               "ORDER BY plays DESC, secs DESC "
               "LIMIT 6";
        Stmt s(m_db, sql.constData());
        s.bindInt64(1, cutoff);
        while (s.valid() && s.step() == SQLITE_ROW) {
            TopArtistStat row;
            row.name = s.colText(0);
            row.plays = s.colInt(1);
            row.seconds = s.colInt64(2);
            row.artworkPath = s.colText(3);
            row.artworkAccent = s.colText(4);
            stats.topArtists.append(std::move(row));
        }
    }

    // 4. Top albums
    {
        const QByteArray sql = QByteArray("SELECT ") + kAlbumTitleExpr + " AS album_name, "
               + kAlbumArtistExpr + " AS artist_name, "
               "COUNT(*) AS plays, "
               "COALESCE(SUM(h.listened_ms), 0) / 1000 AS secs, "
               "MAX(COALESCE(t.artwork_path, '')), MAX(COALESCE(t.artwork_accent, '')) "
               "FROM play_history h "
               "JOIN tracks t ON t.id = h.track_id "
               "WHERE h.played_at >= ?1 "
               "AND TRIM(COALESCE(t.album, '')) <> '' "
               "GROUP BY album_name COLLATE BINARY, artist_name COLLATE BINARY "
               "ORDER BY plays DESC, secs DESC "
               "LIMIT 6";
        Stmt s(m_db, sql.constData());
        s.bindInt64(1, cutoff);
        while (s.valid() && s.step() == SQLITE_ROW) {
            TopAlbumStat row;
            row.title = s.colText(0);
            row.artist = s.colText(1);
            row.plays = s.colInt(2);
            row.seconds = s.colInt64(3);
            row.artworkPath = s.colText(4);
            row.artworkAccent = s.colText(5);
            stats.topAlbums.append(std::move(row));
        }
    }

    // 5. Daily activity bars (7 days for week, 14 days for month/all) + listening streak
    const int barDays = (days == 7) ? 7 : 14;
    const QDate today = nowDt.date();
    const QDate firstBarDate = today.addDays(-(barDays - 1));
    QHash<QDate, QPair<int, qint64>> byDay;
    QSet<QDate> allActiveDays;
    {
        const qint64 barCutoff = QDateTime(firstBarDate, QTime(0, 0)).toSecsSinceEpoch();
        Stmt s(m_db,
               "SELECT h.played_at, COALESCE(h.listened_ms, 0) "
               "FROM play_history h "
               "JOIN tracks t ON t.id = h.track_id "
               "ORDER BY h.played_at DESC "
               "LIMIT 2000");
        while (s.valid() && s.step() == SQLITE_ROW) {
            const qint64 ts = s.colInt64(0);
            const qint64 dur = s.colInt64(1);
            const QDate d = QDateTime::fromSecsSinceEpoch(ts).date();
            allActiveDays.insert(d);
            if (ts >= barCutoff) {
                auto &entry = byDay[d];
                entry.first += 1;
                entry.second += dur;
            }
        }
    }

    stats.dailyActivity.reserve(barDays);
    for (int i = 0; i < barDays; ++i) {
        const QDate d = firstBarDate.addDays(i);
        DailyActivityStat bar;
        bar.label = (barDays == 7) ? d.toString(QStringLiteral("ddd")) : d.toString(QStringLiteral("M/d"));
        const auto entry = byDay.value(d);
        bar.plays = entry.first;
        bar.seconds = entry.second / 1000;
        stats.dailyActivity.append(std::move(bar));
    }

    QDate cursor = allActiveDays.contains(today) ? today : today.addDays(-1);
    while (allActiveDays.contains(cursor)) {
        ++stats.streakDays;
        cursor = cursor.addDays(-1);
    }

    return stats;
}

bool Database::recordPlay(qint64 trackId, QString *error, qint64 *measuredHistoryId) {
    QMutexLocker lock(&m_mutex);
    if (measuredHistoryId)
        *measuredHistoryId = 0;
    if (!m_db || trackId <= 0)
        return false;
    if (!exec("BEGIN IMMEDIATE;", error))
        return false;
    {
        Stmt ins(m_db, measuredHistoryId
            ? "INSERT INTO play_history(track_id, played_at, listened_ms) VALUES (?1, unixepoch(), 0)"
            : "INSERT INTO play_history(track_id, played_at) VALUES (?1, unixepoch())");
        ins.bindInt64(1, trackId);
        if (ins.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return false;
        }
    }
    const qint64 historyId = sqlite3_last_insert_rowid(m_db);
    {
        Stmt upd(m_db,
                 "UPDATE tracks SET play_count = play_count + 1, last_played_at = unixepoch() WHERE id = ?1");
        upd.bindInt64(1, trackId);
        if (upd.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return false;
        }
    }
    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return false;
    }
    if (measuredHistoryId)
        *measuredHistoryId = historyId;
    return true;
}

bool Database::saveListeningTime(qint64 historyId, qint64 milliseconds, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db || historyId <= 0 || milliseconds < 0)
        return false;
    // Absolute, monotonic checkpoints make retries idempotent. Never convert
    // an unmeasured historical record into a measured one.
    Stmt update(m_db, "UPDATE play_history SET listened_ms = MAX(listened_ms, ?2) "
                     "WHERE id = ?1 AND listened_ms IS NOT NULL");
    update.bindInt64(1, historyId);
    update.bindInt64(2, milliseconds);
    if (update.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return false;
    }
    return sqlite3_changes(m_db) == 1;
}

bool Database::finishListening(qint64 historyId, qint64 milliseconds, const QString &outcome, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db || historyId <= 0 || milliseconds < 0
        || (outcome != QStringLiteral("completed") && outcome != QStringLiteral("skipped")))
        return false;
    Stmt update(m_db, "UPDATE play_history SET listened_ms = MAX(listened_ms, ?2), outcome = ?3 "
                     "WHERE id = ?1 AND listened_ms IS NOT NULL AND outcome IS NULL");
    update.bindInt64(1, historyId);
    update.bindInt64(2, milliseconds);
    update.bindText(3, outcome);
    if (update.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return false;
    }
    return sqlite3_changes(m_db) == 1;
}

QVector<Track> Database::recentlyPlayedTracks(int limit, QString *error) const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (error)
        error->clear();
    if (!m_db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return out;
    }
    const QByteArray sql =
        QByteArray("SELECT ") + kTrackColumns
        + " FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path)"
          " AND last_played_at IS NOT NULL ORDER BY last_played_at DESC, id LIMIT ?1";
    Stmt s(m_db, sql.constData());
    int rc = s.valid() ? sqlite3_bind_int(s.get(), 1, qMax(1, limit)) : sqlite3_errcode(m_db);
    while (rc == SQLITE_OK && (rc = s.step()) == SQLITE_ROW) {
        out.append(readTrack(s));
        rc = SQLITE_OK;
    }
    if (rc != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        out.clear();
    }
    return out;
}

QVector<Track> Database::discoveryTracks(int limit) const {
    return homeRecommendationTracks(QStringLiteral("discover"), limit);
}

QVector<Track> Database::homeRecommendationTracks(const QString &section, int limit, QString *error, qint64 nowSeconds, const QTimeZone &zone) const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (error)
        error->clear();
    if (!m_db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return out;
    }
    using HomeRecommendations::Shelf;
    Shelf shelf;
    if (section == QStringLiteral("favorites"))
        shelf = Shelf::Favorites;
    else if (section == QStringLiteral("forgotten"))
        shelf = Shelf::ForgottenFavorites;
    else if (section == QStringLiteral("rotation"))
        shelf = Shelf::HeavyRotation;
    else if (section == QStringLiteral("discover"))
        shelf = Shelf::Underplayed;
    else if (section == QStringLiteral("dailyMix"))
        shelf = Shelf::DailyMix;
    else if (section == QStringLiteral("onThisDay"))
        shelf = Shelf::OnThisDay;
    else {
        if (error)
            *error = QStringLiteral("Unknown recommendation shelf");
        return out;
    }
    QString queryError;
    const auto ids = HomeRecommendations::trackIds(m_db, shelf, qBound(1, limit, 53),
                                                    nowSeconds == -1 ? QDateTime::currentSecsSinceEpoch() : nowSeconds, &queryError, zone);
    if (!queryError.isEmpty()) {
        if (error)
            *error = queryError;
        return out;
    }
    if (ids.isEmpty())
        return out;
    const QByteArray sql = QByteArray("SELECT ") + kTrackColumns + " FROM tracks WHERE id = ?1";
    Stmt s(m_db, sql.constData());
    if (!s.valid()) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return out;
    }
    for (qint64 id : ids) {
        int rc = sqlite3_reset(s.get());
        if (rc == SQLITE_OK)
            rc = sqlite3_clear_bindings(s.get());
        if (rc == SQLITE_OK)
            rc = sqlite3_bind_int64(s.get(), 1, id);
        if (rc == SQLITE_OK)
            rc = s.step();
        if (rc == SQLITE_ROW) {
            out.append(readTrack(s));
        } else {
            if (error)
                *error = rc == SQLITE_DONE ? QStringLiteral("Recommended track not found")
                                           : QString::fromUtf8(sqlite3_errmsg(m_db));
            out.clear();
            return out;
        }
    }
    return out;
}

QVector<MixEngine::MixResult> Database::homeMixes(qint64 nowSeconds, quint64 supermixSeed, quint64 replaySeed,
                                                  quint64 discoverSeed, int targetSize, QString *error) const {
    QMutexLocker lock(&m_mutex);
    if (error)
        error->clear();
    if (!m_db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return {};
    }
    const qint64 now = nowSeconds < 0 ? QDateTime::currentSecsSinceEpoch() : nowSeconds;
    if (replaySeed == (supermixSeed ^ UINT64_C(0x9e3779b97f4a7c15))
        && discoverSeed == (supermixSeed ^ UINT64_C(0xbf58476d1ce4e5b9))) {
        return MixEngine::generateAllMixes(m_db, now, supermixSeed, {}, targetSize, error);
    }
    QVector<MixEngine::MixResult> results;
    results.reserve(3);
    QString err;
    results.append(MixEngine::generateMix(m_db, MixEngine::MixKind::Supermix, now, supermixSeed, {}, targetSize, &err));
    if (!err.isEmpty()) {
        if (error) *error = err;
        return {};
    }
    results.append(MixEngine::generateMix(m_db, MixEngine::MixKind::Replay, now, replaySeed, {}, targetSize, &err));
    if (!err.isEmpty()) {
        if (error) *error = err;
        return {};
    }
    results.append(MixEngine::generateMix(m_db, MixEngine::MixKind::Discover, now, discoverSeed, {}, targetSize, &err));
    if (!err.isEmpty()) {
        if (error) *error = err;
        return {};
    }
    return results;
}

MixEngine::MixResult Database::homeMix(MixEngine::MixKind kind, qint64 nowSeconds, quint64 seed,
                                       const MixEngine::SessionFeedback &feedback,
                                       int targetSize, QString *error) const {
    QMutexLocker lock(&m_mutex);
    if (error)
        error->clear();
    if (!m_db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return {};
    }
    const qint64 now = nowSeconds < 0 ? QDateTime::currentSecsSinceEpoch() : nowSeconds;
    return MixEngine::generateMix(m_db, kind, now, seed, feedback, targetSize, error);
}

MixEngine::TailAdaptationResult Database::adaptMixQueueTail(MixEngine::MixKind kind, qint64 nowSeconds, quint64 seed,
                                                            const QVector<qint64> &keptTrackIds,
                                                            const QVector<qint64> &currentTailTrackIds,
                                                            const MixEngine::SessionFeedback &feedback,
                                                            QString *error) const {
    QMutexLocker lock(&m_mutex);
    if (error)
        error->clear();
    if (!m_db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return {};
    }
    const qint64 now = nowSeconds < 0 ? QDateTime::currentSecsSinceEpoch() : nowSeconds;
    return MixEngine::adaptQueueTail(m_db, kind, now, seed, keptTrackIds, currentTailTrackIds, feedback, error);
}

MixEngine::ContinuationResult Database::generateMixContinuationBatch(MixEngine::MixKind kind, qint64 nowSeconds,
                                                                     quint64 seed,
                                                                     const QVector<qint64> &recentQueueTrackIds,
                                                                     const MixEngine::SessionFeedback &feedback,
                                                                     int batchSize, QString *error) const {
    QMutexLocker lock(&m_mutex);
    if (!m_db) {
        if (error)
            *error = QStringLiteral("Database is not open");
        return {};
    }
    const qint64 now = nowSeconds < 0 ? QDateTime::currentSecsSinceEpoch() : nowSeconds;
    return MixEngine::generateContinuationBatch(m_db, kind, now, seed, recentQueueTrackIds, feedback, batchSize, error);
}

QVector<Track> Database::tracksByIds(const QVector<qint64> &ids, QString *error) const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (error)
        error->clear();
    if (!m_db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return out;
    }
    if (ids.isEmpty())
        return out;
    const QByteArray sql = QByteArray("SELECT ") + kTrackColumns
                           + " FROM tracks WHERE id = ?1 "
                             "AND NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path)";
    Stmt s(m_db, sql.constData());
    if (!s.valid()) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return out;
    }
    out.reserve(ids.size());
    for (qint64 id : ids) {
        s.reset();
        s.bindInt64(1, id);
        const int rc = s.step();
        if (rc == SQLITE_ROW) {
            out.append(readTrack(s));
        } else if (rc != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            out.clear();
            return out;
        }
    }
    return out;
}

QVector<Track> Database::mostPlayedTracks(int limit) const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (!m_db)
        return out;
    const QByteArray sql =
        QByteArray("SELECT ") + kTrackColumns
        + " FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path)"
          " AND play_count > 0 ORDER BY play_count DESC, last_played_at DESC, lower(title) LIMIT ?1";
    Stmt s(m_db, sql.constData());
    s.bindInt(1, qMax(1, limit));
    while (s.valid() && s.step() == SQLITE_ROW)
        out.append(readTrack(s));
    return out;
}

QVector<Track> Database::recentlyAddedTracks(int limit, QString *error) const {
    return recentlyAddedTracksForPeriod(QStringLiteral("all"), QDateTime(), limit, error);
}

QVector<Track> Database::recentlyAddedTracksForPeriod(const QString &period, const QDateTime &now,
                                                      int limit, QString *error) const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (error)
        error->clear();
    if (!m_db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return out;
    }
    const bool all = period == QStringLiteral("all");
    if (!all && (!now.isValid() || (period != QStringLiteral("today")
        && period != QStringLiteral("week") && period != QStringLiteral("month")))) {
        if (error)
            *error = QStringLiteral("Invalid recent additions period");
        return out;
    }
    QDate start = now.date();
    if (period == QStringLiteral("week"))
        start = start.addDays(1 - start.dayOfWeek());
    else if (period == QStringLiteral("month"))
        start = QDate(start.year(), start.month(), 1);
    const QByteArray sql = QByteArray("SELECT ") + kTrackColumns
        + " FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path)"
          " AND added_at IS NOT NULL"
        + (all ? "" : " AND added_at >= ?2 AND added_at <= ?3")
        + " ORDER BY added_at DESC, id DESC LIMIT ?1";
    Stmt s(m_db, sql.constData());
    int rc = s.valid() ? sqlite3_bind_int(s.get(), 1, qMax(1, limit)) : sqlite3_errcode(m_db);
    if (rc == SQLITE_OK && !all)
        rc = sqlite3_bind_int64(s.get(), 2, start.startOfDay(now.timeZone()).toSecsSinceEpoch());
    if (rc == SQLITE_OK && !all)
        rc = sqlite3_bind_int64(s.get(), 3, now.toSecsSinceEpoch());
    while (rc == SQLITE_OK && (rc = s.step()) == SQLITE_ROW) {
        out.append(readTrack(s));
        rc = SQLITE_OK;
    }
    if (rc != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        out.clear();
    }
    return out;
}

QVector<Track> Database::duplicateTracks() const {
    QMutexLocker lock(&m_mutex);
    QVector<Track> out;
    if (!m_db)
        return out;
    const QByteArray sql =
        QByteArray("SELECT ") + kTrackColumns + ", file_size"
        + " FROM tracks WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path)"
          " AND (lower(title), lower(COALESCE(artist, ''))) IN ("
          "  SELECT lower(title), lower(COALESCE(artist, '')) FROM tracks "
          "  WHERE NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path)"
          "  GROUP BY lower(title), lower(COALESCE(artist, '')) HAVING COUNT(*) > 1"
          ") ORDER BY lower(title), lower(COALESCE(artist, '')), bitrate DESC, id";
    Stmt s(m_db, sql.constData());
    while (s.valid() && s.step() == SQLITE_ROW) {
        Track t = readTrack(s);
        t.fileSize = s.colInt64(18);
        out.append(std::move(t));
    }
    return out;
}

QHash<qint64, int> Database::playlistCountsByTrack() const {
    QMutexLocker lock(&m_mutex);
    QHash<qint64, int> counts;
    if (!m_db)
        return counts;
    Stmt s(m_db, "SELECT track_id, COUNT(DISTINCT playlist_id) FROM playlist_tracks GROUP BY track_id");
    while (s.valid() && s.step() == SQLITE_ROW)
        counts.insert(s.colInt64(0), s.colInt(1));
    return counts;
}

StoredQueue Database::loadQueue() const {
    QMutexLocker lock(&m_mutex);
    StoredQueue out;
    if (!m_db)
        return out;
    {
        Stmt s(m_db,
               "SELECT current_queue_item_id, position_seconds, volume, muted, shuffle, repeat_mode, "
               "gapless, crossfade_seconds, replaygain_mode, replaygain_preamp, eq_enabled, eq_preset, "
               "eq_bands, output_device, notifications_enabled, reduced_motion, visualizer_mode, "
               "theme_mode, custom_accent, ambient_glow, auto_fetch_lyrics, auto_fetch_missing_on_launch, "
               "visualizer_palette, visualizer_custom_color, visualizer_sensitivity, visualizer_bar_style, "
               "visualizer_peak_caps, visualizer_show_grid, visualizer_bloom_spin, visualizer_lyrics_overlay, "
               "onboarding_completed "
               "FROM playback_settings WHERE id = 1");
        if (s.valid() && s.step() == SQLITE_ROW) {
            out.settings.currentQueueItemId = s.colIsNull(0) ? 0 : s.colInt64(0);
            out.settings.positionSeconds = qMax(0.0, s.colDouble(1));
            out.settings.volume = qBound(0.0, s.colDouble(2), 1.0);
            out.settings.muted = s.colInt(3) != 0;
            out.settings.shuffle = s.colInt(4) != 0;
            out.settings.repeatMode = s.colText(5);
            out.settings.gapless = s.colInt(6) != 0;
            out.settings.crossfadeSeconds = qBound(0.0, s.colDouble(7), 12.0);
            out.settings.replayGainMode = s.colText(8);
            out.settings.replayGainPreamp = qBound(-12.0, s.colDouble(9), 12.0);
            out.settings.eqEnabled = s.colInt(10) != 0;
            out.settings.eqPreset = s.colText(11);
            out.settings.eqBands = decodeEqBands(s.colText(12));
            out.settings.outputDevice = s.colText(13);
            out.settings.notificationsEnabled = s.colInt(14) != 0;
            out.settings.reducedMotion = s.colInt(15) != 0;
            out.settings.visualizerMode = qBound(0, s.colInt(16), 10);
            out.settings.themeMode = s.colText(17);
            if (out.settings.themeMode.isEmpty())
                out.settings.themeMode = QStringLiteral("desktop");
            out.settings.customAccent = s.colText(18);
            out.settings.ambientGlow = s.colInt(19) != 0;
            out.settings.autoFetchLyrics = s.colInt(20) != 0;
            out.settings.autoFetchMissingOnLaunch = s.colInt(21) != 0;
            out.settings.visualizerPalette = s.colText(22);
            if (out.settings.visualizerPalette.isEmpty())
                out.settings.visualizerPalette = QStringLiteral("auto");
            out.settings.visualizerCustomColor = s.colText(23);
            if (out.settings.visualizerCustomColor.isEmpty())
                out.settings.visualizerCustomColor = QStringLiteral("#00f5d4");
            out.settings.visualizerSensitivity = qBound(0.4, s.colDouble(24), 2.2);
            out.settings.visualizerBarStyle = s.colText(25);
            if (out.settings.visualizerBarStyle.isEmpty())
                out.settings.visualizerBarStyle = QStringLiteral("bars");
            out.settings.visualizerPeakCaps = s.colInt(26) != 0;
            out.settings.visualizerShowGrid = s.colInt(27) != 0;
            out.settings.visualizerBloomSpin = s.colInt(28) != 0;
            out.settings.visualizerLyricsOverlay = s.colInt(29) != 0;
            out.settings.onboardingCompleted = s.colInt(30) != 0;
        }
    }
    {
        const QByteArray sql =
            QByteArray("SELECT q.id, ") + kJoinedTrackColumns
            + " FROM queue_items q JOIN tracks t ON t.id = q.track_id ORDER BY q.position, q.id";
        Stmt s(m_db, sql.constData());
        while (s.valid() && s.step() == SQLITE_ROW) {
            QueueItem item;
            item.id = s.colInt64(0);
            item.track = readTrack(s, 1);
            out.items.append(item);
        }
    }
    return out;
}

bool Database::saveSettings(const PlaybackSettings &settings, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    Stmt s(m_db,
           "UPDATE playback_settings SET current_queue_item_id = ?1, position_seconds = ?2, volume = ?3, "
           "muted = ?4, shuffle = ?5, repeat_mode = ?6, gapless = ?7, crossfade_seconds = ?8, "
           "replaygain_mode = ?9, replaygain_preamp = ?10, eq_enabled = ?11, eq_preset = ?12, "
           "eq_bands = ?13, output_device = ?14, notifications_enabled = ?15, reduced_motion = ?16, "
           "visualizer_mode = ?17, theme_mode = ?18, custom_accent = ?19, ambient_glow = ?20, "
           "auto_fetch_lyrics = ?21, auto_fetch_missing_on_launch = ?22, "
           "visualizer_palette = ?23, visualizer_custom_color = ?24, visualizer_sensitivity = ?25, "
           "visualizer_bar_style = ?26, visualizer_peak_caps = ?27, visualizer_show_grid = ?28, "
           "visualizer_bloom_spin = ?29, visualizer_lyrics_overlay = ?30, onboarding_completed = ?31 WHERE id = 1");
    if (settings.currentQueueItemId > 0)
        s.bindInt64(1, settings.currentQueueItemId);
    else
        s.bindNull(1);
    s.bindDouble(2, qMax(0.0, settings.positionSeconds));
    s.bindDouble(3, qBound(0.0, settings.volume, 1.0));
    s.bindInt(4, settings.muted ? 1 : 0);
    s.bindInt(5, settings.shuffle ? 1 : 0);
    s.bindText(6, settings.repeatMode);
    s.bindInt(7, settings.gapless ? 1 : 0);
    s.bindDouble(8, qBound(0.0, settings.crossfadeSeconds, 12.0));
    s.bindText(9, settings.replayGainMode);
    s.bindDouble(10, qBound(-12.0, settings.replayGainPreamp, 12.0));
    s.bindInt(11, settings.eqEnabled ? 1 : 0);
    s.bindText(12, settings.eqPreset);
    s.bindText(13, encodeEqBands(settings.eqBands));
    s.bindText(14, settings.outputDevice);
    s.bindInt(15, settings.notificationsEnabled ? 1 : 0);
    s.bindInt(16, settings.reducedMotion ? 1 : 0);
    s.bindInt(17, qBound(0, settings.visualizerMode, 10));
    s.bindText(18, settings.themeMode);
    s.bindText(19, settings.customAccent);
    s.bindInt(20, settings.ambientGlow ? 1 : 0);
    s.bindInt(21, settings.autoFetchLyrics ? 1 : 0);
    s.bindInt(22, settings.autoFetchMissingOnLaunch ? 1 : 0);
    s.bindText(23, settings.visualizerPalette);
    s.bindText(24, settings.visualizerCustomColor);
    s.bindDouble(25, qBound(0.4, settings.visualizerSensitivity, 2.2));
    s.bindText(26, settings.visualizerBarStyle);
    s.bindInt(27, settings.visualizerPeakCaps ? 1 : 0);
    s.bindInt(28, settings.visualizerShowGrid ? 1 : 0);
    s.bindInt(29, settings.visualizerBloomSpin ? 1 : 0);
    s.bindInt(30, settings.visualizerLyricsOverlay ? 1 : 0);
    s.bindInt(31, settings.onboardingCompleted ? 1 : 0);
    if (s.step() != SQLITE_DONE) {
        if (error)
            *error = QString::fromUtf8(sqlite3_errmsg(m_db));
        return false;
    }
    return true;
}

bool Database::replaceQueue(QVector<QueueItem> &items, const PlaybackSettings &settings, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    if (!exec("BEGIN IMMEDIATE;", error))
        return false;

    if (!exec("DELETE FROM queue_items;", error)) {
        exec("ROLLBACK;");
        return false;
    }

    {
        Stmt ins(m_db, "INSERT INTO queue_items(track_id, position) VALUES (?1, ?2)");
        for (int i = 0; i < items.size(); ++i) {
            ins.reset();
            ins.bindInt64(1, items[i].track.id);
            ins.bindInt(2, i);
            if (ins.step() != SQLITE_DONE) {
                if (error)
                    *error = QString::fromUtf8(sqlite3_errmsg(m_db));
                exec("ROLLBACK;");
                return false;
            }
            items[i].id = sqlite3_last_insert_rowid(m_db);
        }
    }

    const qint64 currentId = settings.currentQueueItemId > 0
                                 ? settings.currentQueueItemId
                                 : (items.isEmpty() ? 0 : items.first().id);
    {
        Stmt upd(m_db,
                 "UPDATE playback_settings SET current_queue_item_id = ?1, position_seconds = 0.0, "
                 "volume = ?2, muted = ?3, shuffle = ?4, repeat_mode = ?5 WHERE id = 1");
        if (currentId > 0)
            upd.bindInt64(1, currentId);
        else
            upd.bindNull(1);
        upd.bindDouble(2, settings.volume);
        upd.bindInt(3, settings.muted ? 1 : 0);
        upd.bindInt(4, settings.shuffle ? 1 : 0);
        upd.bindText(5, settings.repeatMode);
        if (upd.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return false;
        }
    }
    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return false;
    }
    return true;
}

qint64 Database::insertQueueItem(qint64 trackId, int position, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return 0;
    if (!exec("BEGIN IMMEDIATE;", error))
        return 0;

    {
        Stmt shift(m_db, "UPDATE queue_items SET position = position + 1 WHERE position >= ?1");
        shift.bindInt(1, position);
        if (shift.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return 0;
        }
    }
    qint64 id = 0;
    {
        Stmt ins(m_db, "INSERT INTO queue_items(track_id, position) VALUES (?1, ?2)");
        ins.bindInt64(1, trackId);
        ins.bindInt(2, position);
        if (ins.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return 0;
        }
        id = sqlite3_last_insert_rowid(m_db);
    }
    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return 0;
    }
    return id;
}

QVector<QueueItem> Database::insertQueueItems(const QVector<qint64> &trackIds, int position, QString *error) {
    QMutexLocker lock(&m_mutex);
    QVector<QueueItem> inserted;
    if (!m_db || trackIds.isEmpty())
        return inserted;
    if (!exec("BEGIN IMMEDIATE;", error))
        return inserted;

    QHash<qint64, Track> tracksById;
    {
        const QByteArray sql = QByteArray("SELECT ") + kTrackColumns + " FROM tracks WHERE id = ?1";
        Stmt sel(m_db, sql.constData());
        for (qint64 tid : trackIds) {
            if (tid <= 0 || tracksById.contains(tid))
                continue;
            sel.reset();
            sel.bindInt64(1, tid);
            if (sel.step() == SQLITE_ROW)
                tracksById.insert(tid, readTrack(sel));
        }
    }

    QVector<Track> validTracks;
    validTracks.reserve(trackIds.size());
    for (qint64 tid : trackIds) {
        const auto it = tracksById.constFind(tid);
        if (it != tracksById.constEnd())
            validTracks.append(it.value());
    }
    if (validTracks.isEmpty()) {
        exec("ROLLBACK;");
        return inserted;
    }

    {
        Stmt shift(m_db, "UPDATE queue_items SET position = position + ?1 WHERE position >= ?2");
        shift.bindInt(1, static_cast<int>(validTracks.size()));
        shift.bindInt(2, position);
        if (shift.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return {};
        }
    }

    inserted.reserve(validTracks.size());
    {
        Stmt ins(m_db, "INSERT INTO queue_items(track_id, position) VALUES (?1, ?2)");
        for (int i = 0; i < validTracks.size(); ++i) {
            ins.reset();
            ins.bindInt64(1, validTracks[i].id);
            ins.bindInt(2, position + i);
            if (ins.step() != SQLITE_DONE) {
                if (error)
                    *error = QString::fromUtf8(sqlite3_errmsg(m_db));
                exec("ROLLBACK;");
                return {};
            }
            inserted.append({sqlite3_last_insert_rowid(m_db), validTracks[i]});
        }
    }

    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return {};
    }
    return inserted;
}

bool Database::removeQueueItem(qint64 queueItemId, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    if (!exec("BEGIN IMMEDIATE;", error))
        return false;

    int removedPos = -1;
    {
        Stmt getPos(m_db, "SELECT position FROM queue_items WHERE id = ?1");
        getPos.bindInt64(1, queueItemId);
        if (getPos.step() == SQLITE_ROW)
            removedPos = getPos.colInt(0);
    }
    if (removedPos < 0) {
        exec("ROLLBACK;");
        return false;
    }

    {
        Stmt del(m_db, "DELETE FROM queue_items WHERE id = ?1");
        del.bindInt64(1, queueItemId);
        if (del.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return false;
        }
    }
    {
        Stmt shift(m_db, "UPDATE queue_items SET position = position - 1 WHERE position > ?1");
        shift.bindInt(1, removedPos);
        if (shift.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return false;
        }
    }
    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return false;
    }
    return true;
}

bool Database::moveQueueItem(qint64 queueItemId, int toIndex, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    if (!exec("BEGIN IMMEDIATE;", error))
        return false;

    QVector<qint64> ids;
    {
        Stmt sel(m_db, "SELECT id FROM queue_items ORDER BY position, id");
        while (sel.valid() && sel.step() == SQLITE_ROW)
            ids.append(sel.colInt64(0));
    }
    const int from = ids.indexOf(queueItemId);
    if (from < 0) {
        exec("ROLLBACK;");
        return false;
    }
    const int clamped = qBound(0, toIndex, static_cast<int>(ids.size()) - 1);
    ids.move(from, clamped);

    Stmt upd(m_db, "UPDATE queue_items SET position = ?1 WHERE id = ?2");
    for (int i = 0; i < ids.size(); ++i) {
        upd.reset();
        upd.bindInt(1, i);
        upd.bindInt64(2, ids[i]);
        if (upd.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return false;
        }
    }
    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return false;
    }
    return true;
}

bool Database::reorderQueue(const QVector<qint64> &orderedIds, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    if (!exec("BEGIN IMMEDIATE;", error))
        return false;

    Stmt upd(m_db, "UPDATE queue_items SET position = ?1 WHERE id = ?2");
    for (int i = 0; i < orderedIds.size(); ++i) {
        upd.reset();
        upd.bindInt(1, i);
        upd.bindInt64(2, orderedIds[i]);
        if (upd.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return false;
        }
    }
    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return false;
    }
    return true;
}

QVector<QueueItem> Database::replaceQueueTail(int afterPosition, const QVector<qint64> &newTailTrackIds,
                                              QString *error) {
    QMutexLocker lock(&m_mutex);
    QVector<QueueItem> inserted;
    if (error)
        error->clear();
    if (!m_db) {
        if (error)
            *error = QStringLiteral("No database connection");
        return inserted;
    }
    if (!exec("BEGIN IMMEDIATE;", error))
        return inserted;

    // Resolve tracks first so we never insert invalid or excluded track IDs.
    QHash<qint64, Track> tracksById;
    {
        const QByteArray sql = QByteArray("SELECT ") + kTrackColumns
                               + " FROM tracks WHERE id = ?1 "
                                 "AND NOT EXISTS (SELECT 1 FROM library_exclusions e WHERE e.path = tracks.path)";
        Stmt sel(m_db, sql.constData());
        for (qint64 tid : newTailTrackIds) {
            if (tid <= 0 || tracksById.contains(tid))
                continue;
            sel.reset();
            sel.bindInt64(1, tid);
            if (sel.step() == SQLITE_ROW)
                tracksById.insert(tid, readTrack(sel));
        }
    }

    QVector<Track> validTracks;
    validTracks.reserve(newTailTrackIds.size());
    for (qint64 tid : newTailTrackIds) {
        const auto it = tracksById.constFind(tid);
        if (it != tracksById.constEnd())
            validTracks.append(it.value());
    }

    {
        Stmt del(m_db, "DELETE FROM queue_items WHERE position > ?1");
        del.bindInt(1, afterPosition);
        if (del.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return {};
        }
    }

    inserted.reserve(validTracks.size());
    {
        Stmt ins(m_db, "INSERT INTO queue_items(track_id, position) VALUES (?1, ?2)");
        for (int i = 0; i < validTracks.size(); ++i) {
            ins.reset();
            ins.bindInt64(1, validTracks[i].id);
            ins.bindInt(2, afterPosition + 1 + i);
            if (ins.step() != SQLITE_DONE) {
                if (error)
                    *error = QString::fromUtf8(sqlite3_errmsg(m_db));
                exec("ROLLBACK;");
                return {};
            }
            inserted.append(QueueItem{sqlite3_last_insert_rowid(m_db), validTracks[i]});
        }
    }

    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return {};
    }
    return inserted;
}

bool Database::clearQueue(const PlaybackSettings &settings, QString *error) {
    QMutexLocker lock(&m_mutex);
    if (!m_db)
        return false;
    if (!exec("BEGIN IMMEDIATE; DELETE FROM queue_items;", error)) {
        exec("ROLLBACK;");
        return false;
    }
    {
        Stmt upd(m_db,
                 "UPDATE playback_settings SET current_queue_item_id = NULL, position_seconds = 0.0, "
                 "volume = ?1, muted = ?2, shuffle = ?3, repeat_mode = ?4 WHERE id = 1");
        upd.bindDouble(1, settings.volume);
        upd.bindInt(2, settings.muted ? 1 : 0);
        upd.bindInt(3, settings.shuffle ? 1 : 0);
        upd.bindText(4, settings.repeatMode);
        if (upd.step() != SQLITE_DONE) {
            if (error)
                *error = QString::fromUtf8(sqlite3_errmsg(m_db));
            exec("ROLLBACK;");
            return false;
        }
    }
    if (!exec("COMMIT;", error)) {
        exec("ROLLBACK;");
        return false;
    }
    return true;
}
