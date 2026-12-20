#include "models.h"

#include <QFileInfo>

namespace {

QString fileUrl(const QString &path) {
    return path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString();
}

} // namespace

TrackListModel::TrackListModel(QObject *parent) : QAbstractListModel(parent) {}

int TrackListModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_tracks.size());
}

QVariant TrackListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_tracks.size())
        return {};
    const Track &track = m_tracks[index.row()];
    switch (role) {
    case TrackIdRole:
        return track.id;
    case TitleRole:
        return track.title;
    case ArtistRole:
        return track.artist;
    case AlbumRole:
        return track.album;
    case TrackNumberRole:
        return track.trackNumber;
    case DiscNumberRole:
        return track.discNumber;
    case DurationSecondsRole:
        return track.durationSeconds;
    case ArtworkUrlRole:
        return fileUrl(track.artworkPath);
    case ArtworkAccentRole:
        return track.artworkAccent;
    case FavoriteRole:
        return m_favorites.contains(track.id);
    case PathRole:
        return track.path;
    case PlayCountRole:
        return track.playCount;
    case YearRole:
        return track.year;
    case GenreRole:
        return track.genre;
    case BitrateRole:
        return track.bitrate;
    case SampleRateRole:
        return track.sampleRate;
    case CodecRole:
        return track.codec;
    case HiddenRole:
        return m_hidden.contains(track.id);
    default:
        return {};
    }
}

QHash<int, QByteArray> TrackListModel::roleNames() const {
    return {
        {TrackIdRole, "trackId"},
        {TitleRole, "title"},
        {ArtistRole, "artist"},
        {AlbumRole, "album"},
        {TrackNumberRole, "trackNumber"},
        {DiscNumberRole, "discNumber"},
        {DurationSecondsRole, "durationSeconds"},
        {ArtworkUrlRole, "artworkUrl"},
        {ArtworkAccentRole, "artworkAccent"},
        {FavoriteRole, "favorite"},
        {PathRole, "path"},
        {PlayCountRole, "playCount"},
        {YearRole, "year"},
        {GenreRole, "genre"},
        {BitrateRole, "bitrate"},
        {SampleRateRole, "sampleRate"},
        {CodecRole, "codec"},
        {HiddenRole, "hidden"},
    };
}

void TrackListModel::setTracks(QVector<Track> tracks) {
    beginResetModel();
    m_tracks = std::move(tracks);
    endResetModel();
    emit countChanged();
}

int TrackListModel::indexOfTrackId(qint64 id) const {
    for (int i = 0; i < m_tracks.size(); ++i) {
        if (m_tracks.at(i).id == id)
            return i;
    }
    return -1;
}

QVariantList TrackListModel::filterTrackIds(const QVariantList &ids) const {
    if (ids.isEmpty())
        return {};

    QSet<qint64> visibleIds;
    visibleIds.reserve(m_tracks.size());
    for (const Track &track : m_tracks)
        visibleIds.insert(track.id);

    QVariantList filtered;
    filtered.reserve(ids.size());
    for (const QVariant &id : ids) {
        bool ok = false;
        const qint64 trackId = id.toLongLong(&ok);
        if (ok && visibleIds.contains(trackId))
            filtered.append(id);
    }
    return filtered;
}

void TrackListModel::setFavoriteIds(const QSet<qint64> &ids, bool emitSignal) {
    m_favorites = ids;
    if (emitSignal && !m_tracks.isEmpty())
        emit dataChanged(index(0), index(static_cast<int>(m_tracks.size()) - 1), {FavoriteRole});
}

void TrackListModel::updateFavorite(qint64 trackId, bool favorite) {
    if (favorite)
        m_favorites.insert(trackId);
    else
        m_favorites.remove(trackId);
    for (int row = 0; row < m_tracks.size(); ++row) {
        if (m_tracks[row].id == trackId)
            emit dataChanged(index(row), index(row), {FavoriteRole});
    }
}

void TrackListModel::setHiddenIds(const QSet<qint64> &ids, bool emitSignal) {
    m_hidden = ids;
    if (emitSignal && !m_tracks.isEmpty())
        emit dataChanged(index(0), index(static_cast<int>(m_tracks.size()) - 1), {HiddenRole});
}

void TrackListModel::updateHidden(qint64 trackId, bool hidden) {
    if (hidden)
        m_hidden.insert(trackId);
    else
        m_hidden.remove(trackId);
    for (int row = 0; row < m_tracks.size(); ++row) {
        if (m_tracks[row].id == trackId)
            emit dataChanged(index(row), index(row), {HiddenRole});
    }
}

qint64 TrackListModel::trackIdAt(int row) const {
    if (row < 0 || row >= m_tracks.size())
        return 0;
    return m_tracks[row].id;
}

AlbumListModel::AlbumListModel(QObject *parent) : QAbstractListModel(parent) {}

int AlbumListModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_albums.size());
}

QVariant AlbumListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_albums.size())
        return {};
    const Album &album = m_albums[index.row()];
    switch (role) {
    case TitleRole:
        return album.title;
    case ArtistRole:
        return album.artist;
    case TrackCountRole:
        return album.trackCount;
    case TotalDurationSecondsRole:
        return album.totalDurationSeconds;
    case ArtworkUrlRole:
        return fileUrl(album.artworkPath);
    case ArtworkAccentRole:
        return album.artworkAccent;
    default:
        return {};
    }
}

QHash<int, QByteArray> AlbumListModel::roleNames() const {
    return {
        {TitleRole, "title"},
        {ArtistRole, "artist"},
        {TrackCountRole, "trackCount"},
        {TotalDurationSecondsRole, "totalDurationSeconds"},
        {ArtworkUrlRole, "artworkUrl"},
        {ArtworkAccentRole, "artworkAccent"},
    };
}

void AlbumListModel::setAlbums(QVector<Album> albums) {
    beginResetModel();
    m_albums = std::move(albums);
    endResetModel();
    emit countChanged();
}

ArtistListModel::ArtistListModel(QObject *parent) : QAbstractListModel(parent) {}

int ArtistListModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_artists.size());
}

QVariant ArtistListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_artists.size())
        return {};
    const Artist &artist = m_artists[index.row()];
    switch (role) {
    case NameRole:
        return artist.name;
    case AlbumCountRole:
        return artist.albumCount;
    case TrackCountRole:
        return artist.trackCount;
    default:
        return {};
    }
}

QHash<int, QByteArray> ArtistListModel::roleNames() const {
    return {
        {NameRole, "name"},
        {AlbumCountRole, "albumCount"},
        {TrackCountRole, "trackCount"},
    };
}

void ArtistListModel::setArtists(QVector<Artist> artists) {
    beginResetModel();
    m_artists = std::move(artists);
    endResetModel();
    emit countChanged();
}

QueueListModel::QueueListModel(QObject *parent) : QAbstractListModel(parent) {}

int QueueListModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_items.size());
}

QVariant QueueListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_items.size())
        return {};
    const QueueItem &item = m_items[index.row()];
    switch (role) {
    case QueueItemIdRole:
        return item.id;
    case TrackIdRole:
        return item.track.id;
    case TitleRole:
        return item.track.title;
    case ArtistRole:
        return item.track.artist;
    case AlbumRole:
        return item.track.album;
    case DurationSecondsRole:
        return item.track.durationSeconds;
    case ArtworkUrlRole:
        return fileUrl(item.track.artworkPath);
    case ArtworkAccentRole:
        return item.track.artworkAccent;
    default:
        return {};
    }
}

QHash<int, QByteArray> QueueListModel::roleNames() const {
    return {
        {QueueItemIdRole, "queueItemId"},
        {TrackIdRole, "trackId"},
        {TitleRole, "title"},
        {ArtistRole, "artist"},
        {AlbumRole, "album"},
        {DurationSecondsRole, "durationSeconds"},
        {ArtworkUrlRole, "artworkUrl"},
        {ArtworkAccentRole, "artworkAccent"},
    };
}

void QueueListModel::setItems(QVector<QueueItem> items) {
    beginResetModel();
    m_items = std::move(items);
    endResetModel();
    emit countChanged();
}

void QueueListModel::insertItem(int row, const QueueItem &item) {
    const int clamped = qBound(0, row, static_cast<int>(m_items.size()));
    beginInsertRows(QModelIndex(), clamped, clamped);
    m_items.insert(clamped, item);
    endInsertRows();
    emit countChanged();
}

void QueueListModel::removeItemAt(int row) {
    if (row < 0 || row >= m_items.size())
        return;
    beginRemoveRows(QModelIndex(), row, row);
    m_items.removeAt(row);
    endRemoveRows();
    emit countChanged();
}

void QueueListModel::moveItem(int fromIndex, int toIndex) {
    const int n = static_cast<int>(m_items.size());
    if (fromIndex < 0 || fromIndex >= n)
        return;
    const int clamped = qBound(0, toIndex, n - 1);
    if (fromIndex == clamped)
        return;
    const int destRow = clamped > fromIndex ? clamped + 1 : clamped;
    if (!beginMoveRows(QModelIndex(), fromIndex, fromIndex, QModelIndex(), destRow))
        return;
    m_items.move(fromIndex, clamped);
    endMoveRows();
}

PlaylistListModel::PlaylistListModel(QObject *parent) : QAbstractListModel(parent) {}

int PlaylistListModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_playlists.size());
}

QVariant PlaylistListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_playlists.size())
        return {};
    const Playlist &playlist = m_playlists[index.row()];
    switch (role) {
    case PlaylistIdRole:
        return playlist.id;
    case NameRole:
        return playlist.name;
    case TrackCountRole:
        return playlist.trackCount;
    case Cover0Role:
        return playlist.coverPaths.size() > 0 ? fileUrl(playlist.coverPaths[0]) : QString();
    case Cover1Role:
        return playlist.coverPaths.size() > 1 ? fileUrl(playlist.coverPaths[1]) : QString();
    case Cover2Role:
        return playlist.coverPaths.size() > 2 ? fileUrl(playlist.coverPaths[2]) : QString();
    case Cover3Role:
        return playlist.coverPaths.size() > 3 ? fileUrl(playlist.coverPaths[3]) : QString();
    default:
        return {};
    }
}

QHash<int, QByteArray> PlaylistListModel::roleNames() const {
    return {
        {PlaylistIdRole, "playlistId"},
        {NameRole, "name"},
        {TrackCountRole, "trackCount"},
        {Cover0Role, "cover0"},
        {Cover1Role, "cover1"},
        {Cover2Role, "cover2"},
        {Cover3Role, "cover3"},
    };
}

void PlaylistListModel::setPlaylists(QVector<Playlist> playlists) {
    beginResetModel();
    m_playlists = std::move(playlists);
    endResetModel();
    emit countChanged();
}

SourceListModel::SourceListModel(QObject *parent) : QAbstractListModel(parent) {}

int SourceListModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_sources.size());
}

QVariant SourceListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_sources.size())
        return {};
    const LibrarySource &source = m_sources[index.row()];
    switch (role) {
    case SourceIdRole:
        return source.id;
    case NameRole: {
        const QString base = QFileInfo(source.path).fileName();
        return base.isEmpty() ? source.path : base;
    }
    case PathRole:
        return source.path;
    case TrackCountRole:
        return source.trackCount;
    case LastScanAtRole:
        return source.lastScanAt;
    default:
        return {};
    }
}

QHash<int, QByteArray> SourceListModel::roleNames() const {
    return {
        {SourceIdRole, "sourceId"},
        {NameRole, "name"},
        {PathRole, "path"},
        {TrackCountRole, "trackCount"},
        {LastScanAtRole, "lastScanAt"},
    };
}

void SourceListModel::setSources(QVector<LibrarySource> sources) {
    beginResetModel();
    m_sources = std::move(sources);
    endResetModel();
    emit countChanged();
}
