#pragma once

#include <QAbstractListModel>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVector>

struct Track {
    qint64 id = 0;
    QString path;
    QString title;
    QString artist;
    QString albumArtist;
    QString album;
    int trackNumber = 0;
    int discNumber = 0;
    int durationSeconds = -1;
    qint64 fileSize = 0;
    qint64 modifiedAt = 0;
    QString artworkPath;
    QString artworkAccent;
    int playCount = 0;
    qint64 lastPlayedAt = 0;
    int year = 0;
    QString genre;
    int bitrate = 0;
    int sampleRate = 0;
    QString codec;
};

struct ExcludedTrack {
    Track track;
    qint64 excludedAt = 0;
    bool hasSource = false;
    bool fileAvailable = false;

    bool restorable() const { return hasSource && fileAvailable; }
    QString availabilityStatus() const {
        if (restorable())
            return QStringLiteral("available");
        if (!fileAvailable)
            return QStringLiteral("missing_file");
        return QStringLiteral("no_source");
    }
};

struct Album {
    QString title;
    QString artist;
    int trackCount = 0;
    int totalDurationSeconds = 0;
    QString artworkPath;
    QString artworkAccent;
};

struct Artist {
    QString name;
    int albumCount = 0;
    int trackCount = 0;
};

struct LibrarySource {
    qint64 id = 0;
    QString path;
    int trackCount = 0;
    qint64 lastScanAt = 0;
};

struct Playlist {
    qint64 id = 0;
    QString name;
    int trackCount = 0;
    QStringList coverPaths;
};

struct QueueItem {
    qint64 id = 0;
    Track track;
};

struct TopTrackStat {
    qint64 trackId = 0;
    QString title;
    QString artist;
    QString album;
    QString artworkPath;
    QString artworkAccent;
    int plays = 0;
    qint64 seconds = 0;
};

struct TopArtistStat {
    QString name;
    QString artworkPath;
    QString artworkAccent;
    int plays = 0;
    qint64 seconds = 0;
};

struct TopAlbumStat {
    QString title;
    QString artist;
    QString artworkPath;
    QString artworkAccent;
    int plays = 0;
    qint64 seconds = 0;
};

struct DailyActivityStat {
    QString label;
    int plays = 0;
    qint64 seconds = 0;
};

struct ListeningStats {
    int totalPlays = 0;
    int unmeasuredPlays = 0;
    qint64 totalSeconds = 0;
    int uniqueTracks = 0;
    int uniqueArtists = 0;
    int streakDays = 0;
    QVector<TopTrackStat> topTracks;
    QVector<TopArtistStat> topArtists;
    QVector<TopAlbumStat> topAlbums;
    QVector<DailyActivityStat> dailyActivity;
};

struct PlaybackSettings {
    qint64 currentQueueItemId = 0;
    double positionSeconds = 0.0;
    double volume = 1.0;
    bool muted = false;
    bool shuffle = false;
    QString repeatMode = QStringLiteral("off");
    bool gapless = true;
    double crossfadeSeconds = 0.0;
    QString replayGainMode = QStringLiteral("off"); // "off", "track", "album"
    double replayGainPreamp = 0.0;
    bool eqEnabled = false;
    QString eqPreset = QStringLiteral("Flat");
    QVector<double> eqBands = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    QString outputDevice;
    bool notificationsEnabled = true;
    bool reducedMotion = false;
    int visualizerMode = 0;
    QString themeMode = QStringLiteral("desktop"); // "desktop", "dark", "amoled", "light"
    QString customAccent;                          // empty = follow desktop accent
    bool ambientGlow = true;
    bool autoFetchLyrics = false;
    bool autoFetchMissingOnLaunch = false;
    bool onboardingCompleted = false;
    QString visualizerPalette = QStringLiteral("auto"); // auto, theme, neon, sunset, aurora, fire, ocean, rainbow, custom
    QString visualizerCustomColor = QStringLiteral("#00f5d4");
    double visualizerSensitivity = 1.0;
    QString visualizerBarStyle = QStringLiteral("bars"); // bars, mirror, led, glow
    bool visualizerPeakCaps = true;
    bool visualizerShowGrid = true;
    bool visualizerBloomSpin = true;
    bool visualizerLyricsOverlay = true;
};

struct OutputDevice {
    QString id;
    QString name;
    bool isDefault = false;
};

struct StoredQueue {
    QVector<QueueItem> items;
    PlaybackSettings settings;
};

struct SearchResults {
    QVector<Track> tracks;
    QVector<Album> albums;
    QVector<Artist> artists;
};

struct ScanReport {
    QString root;
    int discovered = 0;
    int indexed = 0;
    int skipped = 0;
    QStringList warnings;
};

struct ArtworkFetchReport {
    int considered = 0;
    int downloaded = 0;
    int unavailable = 0;
    int failed = 0;
    bool limited = false;
};

class TrackListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles {
        TrackIdRole = Qt::UserRole + 1,
        TitleRole,
        ArtistRole,
        AlbumRole,
        TrackNumberRole,
        DiscNumberRole,
        DurationSecondsRole,
        ArtworkUrlRole,
        ArtworkAccentRole,
        FavoriteRole,
        PathRole,
        PlayCountRole,
        YearRole,
        GenreRole,
        BitrateRole,
        SampleRateRole,
        CodecRole,
        HiddenRole,
    };

    explicit TrackListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setTracks(QVector<Track> tracks);
    void setFavoriteIds(const QSet<qint64> &ids, bool emitSignal = true);
    void updateFavorite(qint64 trackId, bool favorite);
    void setHiddenIds(const QSet<qint64> &ids, bool emitSignal = true);
    void updateHidden(qint64 trackId, bool hidden);
    const QVector<Track> &tracks() const { return m_tracks; }
    Q_INVOKABLE qint64 trackIdAt(int index) const;
    Q_INVOKABLE int indexOfTrackId(qint64 id) const;
    Q_INVOKABLE QVariantList filterTrackIds(const QVariantList &ids) const;

signals:
    void countChanged();

private:
    QVector<Track> m_tracks;
    QHash<qint64, int> m_rowById;
    QSet<qint64> m_favorites;
    QSet<qint64> m_hidden;
};

class AlbumListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles {
        TitleRole = Qt::UserRole + 1,
        ArtistRole,
        TrackCountRole,
        TotalDurationSecondsRole,
        ArtworkUrlRole,
        ArtworkAccentRole,
    };

    explicit AlbumListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setAlbums(QVector<Album> albums);
    const QVector<Album> &albums() const { return m_albums; }

signals:
    void countChanged();

private:
    QVector<Album> m_albums;
};

class ArtistListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles {
        NameRole = Qt::UserRole + 1,
        AlbumCountRole,
        TrackCountRole,
    };

    explicit ArtistListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setArtists(QVector<Artist> artists);
    const QVector<Artist> &artists() const { return m_artists; }

signals:
    void countChanged();

private:
    QVector<Artist> m_artists;
};

class QueueListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles {
        QueueItemIdRole = Qt::UserRole + 1,
        TrackIdRole,
        TitleRole,
        ArtistRole,
        AlbumRole,
        DurationSecondsRole,
        ArtworkUrlRole,
        ArtworkAccentRole,
    };

    explicit QueueListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setItems(QVector<QueueItem> items);
    void insertItem(int index, const QueueItem &item);
    void removeItemAt(int index);
    void moveItem(int fromIndex, int toIndex);
    const QVector<QueueItem> &items() const { return m_items; }

signals:
    void countChanged();

private:
    QVector<QueueItem> m_items;
};

class PlaylistListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles {
        PlaylistIdRole = Qt::UserRole + 1,
        NameRole,
        TrackCountRole,
        Cover0Role,
        Cover1Role,
        Cover2Role,
        Cover3Role,
    };

    explicit PlaylistListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setPlaylists(QVector<Playlist> playlists);
    const QVector<Playlist> &playlists() const { return m_playlists; }

signals:
    void countChanged();

private:
    QVector<Playlist> m_playlists;
};

class SourceListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles {
        SourceIdRole = Qt::UserRole + 1,
        NameRole,
        PathRole,
        TrackCountRole,
        LastScanAtRole,
    };

    explicit SourceListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setSources(QVector<LibrarySource> sources);
    const QVector<LibrarySource> &sources() const { return m_sources; }

signals:
    void countChanged();

private:
    QVector<LibrarySource> m_sources;
};
