#pragma once

#include <QHash>
#include <QDateTime>
#include <QTimeZone>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QVector>
#include <QVariantMap>

#include "mixengine.h"
#include "models.h"

struct sqlite3;

struct AlbumGroupingSuggestion {
    QString album;
    QString artist;
    QVector<qint64> trackIds;
    QVector<qint64> baselineTrackIds;
    int baselineCount = 0;
    int collaborationCount = 0;
    QByteArray snapshotFingerprint;
};

class Database {
public:
    Database() = default;
    ~Database();

    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    bool open(const QString &path, QString *error = nullptr);
    bool openReadOnly(const QString &path, QString *error = nullptr);
    bool openExistingWritable(const QString &path, QString *error = nullptr);
    bool beginReadSnapshot(QString *error = nullptr);
    bool isOpen() const { return m_db != nullptr; }
    QString path() const { return m_path; }

    // Library sources & reconciliation
    LibrarySource reconcileSource(const QString &rootPath, const QVector<Track> &tracks, QString *error = nullptr);
    QVector<LibrarySource> sources() const;
    LibrarySource sourceById(qint64 id, bool *found = nullptr) const;
    QHash<QString, Track> sourceScanCache(qint64 sourceId) const;
    bool removeSource(qint64 sourceId, QString *error = nullptr);
    QStringList readLegacySourcePaths(const QString &legacyDbPath) const;

    // Reversible library exclusions (path-based, never modifies audio files)
    bool excludeTrack(qint64 trackId, QString *error = nullptr);
    bool excludeTracks(const QVector<qint64> &trackIds, QString *error = nullptr);
    bool restoreExcludedTrack(qint64 trackId, QString *error = nullptr);
    QSet<qint64> excludedTrackIds() const;
    QVector<ExcludedTrack> excludedTracks() const;
    bool isTrackExcluded(qint64 trackId) const;

    // Library reads & smart views
    int trackCount() const;
    QVector<Track> allTracks(const QString &sortBy = QStringLiteral("title"), bool ascending = true) const;
    QVector<Track> filteredTracks(const QString &genre, const QString &sourcePath, const QString &filter,
                                  const QString &sortBy, bool ascending) const;
    Track trackById(qint64 id, bool *found = nullptr) const;
    Track trackByPath(const QString &canonicalPath, bool *found = nullptr) const;
    QVector<Album> albums() const;
    QVector<AlbumGroupingSuggestion> albumGroupingSuggestions(int limit, QString *error = nullptr) const;
    bool applyAlbumGroupingSuggestion(const AlbumGroupingSuggestion &reviewed, QString *error = nullptr);
    QVector<Album> albumsMissingArtwork() const;
    QVector<Track> tracksNeedingAlbumMetadata() const;
    QVector<Album> artistAlbums(const QString &artist) const;
    QVector<Artist> artists() const;
    QVector<Track> albumTracks(const QString &title, const QString &artist) const;
    QVector<Track> artistTracks(const QString &artist) const;
    SearchResults search(const QString &query) const;
    bool setAlbumArtwork(const QString &title, const QString &artist, const QString &artworkPath,
                         const QString &artworkAccent, QString *error = nullptr);
    bool updateTrackMetadata(qint64 trackId, const Track &updated, QString *error = nullptr);
    bool applyMatchedTrackMetadata(qint64 trackId, const Track &matched, QString *error = nullptr);
    // Empty value clears the library-only override. All IDs must exist.
    bool setAlbumArtistOverride(const QVector<qint64> &trackIds, const QString &value, QString *error = nullptr);
    QString albumArtistOverride(qint64 trackId) const;
    QSet<QString> referencedArtworkPaths() const;
    bool updateArtworkAccents(const QHash<QString, QString> &accentByPath, QString *error = nullptr);

    // Favorites
    QSet<qint64> favoriteTrackIds() const;
    QVector<Track> favoriteTracks(const QString &sortBy = QStringLiteral("added"), bool ascending = false) const;
    bool toggleFavorite(qint64 trackId, bool *isNowFavorite = nullptr, QString *error = nullptr);
    int setTracksFavorite(const QVector<qint64> &trackIds, bool favorite, QString *error = nullptr);

    // Playlists
    QVector<Playlist> playlists() const;
    Playlist createPlaylist(const QString &name, QString *error = nullptr);
    bool renamePlaylist(qint64 playlistId, const QString &name, QString *error = nullptr);
    bool deletePlaylist(qint64 playlistId, QString *error = nullptr);
    QVector<Track> playlistTracks(qint64 playlistId) const;
    QStringList playlistCoverPaths(qint64 playlistId) const;
    bool addToPlaylist(qint64 playlistId, qint64 trackId, QString *error = nullptr);
    int addTracksToPlaylist(qint64 playlistId, const QVector<qint64> &trackIds, QString *error = nullptr);
    bool removeFromPlaylist(qint64 playlistId, qint64 trackId, QString *error = nullptr);
    bool movePlaylistTrack(qint64 playlistId, qint64 trackId, int toIndex, QString *error = nullptr);

    // Play history & smart collections
    bool recordPlay(qint64 trackId, QString *error = nullptr, qint64 *measuredHistoryId = nullptr);
    bool saveListeningTime(qint64 historyId, qint64 milliseconds, QString *error = nullptr);
    bool finishListening(qint64 historyId, qint64 milliseconds, const QString &outcome, QString *error = nullptr);
    QVector<Track> recentlyPlayedTracks(int limit = 100, QString *error = nullptr) const;
    QVector<Track> mostPlayedTracks(int limit = 100) const;
    QVector<Track> recentlyAddedTracks(int limit = 100, QString *error = nullptr) const;
    QVector<Track> recentlyAddedTracksForPeriod(const QString &period, const QDateTime &now,
                                                int limit = 100, QString *error = nullptr) const;
    QVector<Track> discoveryTracks(int limit = 8) const;
    QVector<Track> homeRecommendationTracks(const QString &section, int limit = 24, QString *error = nullptr,
                                             qint64 nowSeconds = -1, const QTimeZone &zone = QTimeZone()) const;
    QVector<Album> homeRecommendationAlbums(bool favorites, int limit = 24, QString *error = nullptr, bool suggestions = false) const;
    QVector<MixEngine::MixResult> homeMixes(qint64 nowSeconds, quint64 supermixSeed, quint64 replaySeed,
                                            quint64 discoverSeed,
                                            int targetSize = MixEngine::kDefaultMixTargetSize,
                                            QString *error = nullptr) const;
    MixEngine::MixResult homeMix(MixEngine::MixKind kind, qint64 nowSeconds, quint64 seed,
                                 const MixEngine::SessionFeedback &feedback = {},
                                 int targetSize = MixEngine::kDefaultMixTargetSize,
                                 QString *error = nullptr) const;
    MixEngine::TailAdaptationResult adaptMixQueueTail(MixEngine::MixKind kind, qint64 nowSeconds, quint64 seed,
                                                      const QVector<qint64> &keptTrackIds,
                                                      const QVector<qint64> &currentTailTrackIds,
                                                      const MixEngine::SessionFeedback &feedback,
                                                      QString *error = nullptr) const;
    MixEngine::ContinuationResult generateMixContinuationBatch(MixEngine::MixKind kind, qint64 nowSeconds, quint64 seed,
                                                               const QVector<qint64> &recentQueueTrackIds,
                                                               const MixEngine::SessionFeedback &feedback,
                                                               int batchSize = MixEngine::kMixContinuationBatchSize,
                                                               QString *error = nullptr) const;
    QVector<Track> tracksByIds(const QVector<qint64> &ids, QString *error = nullptr) const;
    QVector<Track> duplicateTracks() const;
    QHash<qint64, int> playlistCountsByTrack() const;
    ListeningStats listeningStats(int days = 0) const;
    QVariantMap listeningMilestones(QString *error = nullptr, qint64 checkpointId = 0) const;
    QVariantMap homePreferences() const;
    static QVariantMap defaultHomePreferences();
    QVariantList homeGenres(QString *error = nullptr) const;
    bool saveHomePreferences(const QVariantMap &preferences, QString *error = nullptr);

    // Queue & playback settings (stable queue_items IDs)
    StoredQueue loadQueue() const;
    bool saveSettings(const PlaybackSettings &settings, QString *error = nullptr);
    bool replaceQueue(QVector<QueueItem> &items, const PlaybackSettings &settings, QString *error = nullptr);
    QVector<QueueItem> replaceQueueTail(int afterPosition, const QVector<qint64> &newTailTrackIds,
                                        QString *error = nullptr);
    qint64 insertQueueItem(qint64 trackId, int position, QString *error = nullptr);
    QVector<QueueItem> insertQueueItems(const QVector<qint64> &trackIds, int position, QString *error = nullptr);
    bool removeQueueItem(qint64 queueItemId, QString *error = nullptr);
    bool moveQueueItem(qint64 queueItemId, int toIndex, QString *error = nullptr);
    bool reorderQueue(const QVector<qint64> &orderedIds, QString *error = nullptr);
    bool clearQueue(const PlaybackSettings &settings, QString *error = nullptr);

private:
    bool exec(const char *sql, QString *error = nullptr) const;
    bool migrate(QString *error);

    sqlite3 *m_db = nullptr;
    QString m_path;
    mutable QMutex m_mutex;
};
