#pragma once

#include <QEventLoopLocker>
#include <QFutureWatcher>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QVariantMap>
#include <QVector>

#include <atomic>
#include <memory>
#include <random>

#include "artworkfetcher.h"
#include "audioengine.h"
#include "database.h"
#include "filepicker.h"
#include "lyrics.h"
#include "lyricsfetcher.h"
#include "metadatamatcher.h"
#include "mixengine.h"
#include "models.h"
#include "mpris.h"
#include "notifier.h"
#include "scanner.h"
#include "watcher.h"

class QNetworkAccessManager;

class Backend : public QObject {
    Q_OBJECT

    // Models
    Q_PROPERTY(TrackListModel *tracksModel READ tracksModel CONSTANT)
    Q_PROPERTY(TrackListModel *favoritesModel READ favoritesModel CONSTANT)
    Q_PROPERTY(AlbumListModel *albumsModel READ albumsModel CONSTANT)
    Q_PROPERTY(ArtistListModel *artistsModel READ artistsModel CONSTANT)
    Q_PROPERTY(PlaylistListModel *playlistsModel READ playlistsModel CONSTANT)
    Q_PROPERTY(TrackListModel *playlistTracksModel READ playlistTracksModel CONSTANT)
    Q_PROPERTY(QueueListModel *queueModel READ queueModel CONSTANT)
    Q_PROPERTY(SourceListModel *sourcesModel READ sourcesModel CONSTANT)
    Q_PROPERTY(TrackListModel *detailTracksModel READ detailTracksModel CONSTANT)
    Q_PROPERTY(AlbumListModel *artistAlbumsModel READ artistAlbumsModel CONSTANT)
    Q_PROPERTY(TrackListModel *searchTracksModel READ searchTracksModel CONSTANT)
    Q_PROPERTY(AlbumListModel *searchAlbumsModel READ searchAlbumsModel CONSTANT)
    Q_PROPERTY(ArtistListModel *searchArtistsModel READ searchArtistsModel CONSTANT)
    Q_PROPERTY(LyricsModel *lyricsModel READ lyricsModel CONSTANT)
    Q_PROPERTY(QObject *audioEngine READ audioEngineObject CONSTANT)

    // Playback state
    Q_PROPERTY(QString playbackStatus READ playbackStatus NOTIFY playbackChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playbackChanged)
    Q_PROPERTY(bool hasCurrentTrack READ hasCurrentTrack NOTIFY playbackChanged)
    Q_PROPERTY(qint64 currentTrackId READ currentTrackId NOTIFY playbackChanged)
    Q_PROPERTY(bool currentTrackInLibrary READ currentTrackInLibrary NOTIFY playbackFavoriteChanged)
    Q_PROPERTY(bool currentTrackFavorite READ currentTrackFavorite NOTIFY playbackFavoriteChanged)
    Q_PROPERTY(qint64 currentQueueItemId READ currentQueueItemId NOTIFY playbackChanged)
    Q_PROPERTY(int currentQueueIndex READ currentQueueIndex NOTIFY playbackChanged)
    Q_PROPERTY(QString currentTitle READ currentTitle NOTIFY playbackChanged)
    Q_PROPERTY(QString currentArtist READ currentArtist NOTIFY playbackChanged)
    Q_PROPERTY(QString currentAlbum READ currentAlbum NOTIFY playbackChanged)
    Q_PROPERTY(QString currentArtworkUrl READ currentArtworkUrl NOTIFY playbackChanged)
    Q_PROPERTY(QString currentArtworkAccent READ currentArtworkAccent NOTIFY playbackChanged)
    Q_PROPERTY(QString currentCodec READ currentCodec NOTIFY playbackChanged)
    Q_PROPERTY(int currentBitrate READ currentBitrate NOTIFY playbackChanged)
    Q_PROPERTY(int currentSampleRate READ currentSampleRate NOTIFY playbackChanged)
    Q_PROPERTY(bool currentIsLossless READ currentIsLossless NOTIFY playbackChanged)
    Q_PROPERTY(QString currentAudioBadge READ currentAudioBadge NOTIFY playbackChanged)
    Q_PROPERTY(double positionSeconds READ positionSeconds NOTIFY positionChanged)
    Q_PROPERTY(double durationSeconds READ durationSeconds NOTIFY durationChanged)
    Q_PROPERTY(double volume READ volume NOTIFY settingsChanged)
    Q_PROPERTY(bool muted READ muted NOTIFY settingsChanged)
    Q_PROPERTY(bool shuffle READ shuffle NOTIFY settingsChanged)
    Q_PROPERTY(QString repeatMode READ repeatMode NOTIFY settingsChanged)

    // Audio DSP & output properties (Milestone 1)
    Q_PROPERTY(bool gapless READ gapless NOTIFY audioSettingsChanged)
    Q_PROPERTY(double crossfadeSeconds READ crossfadeSeconds NOTIFY audioSettingsChanged)
    Q_PROPERTY(QString replayGainMode READ replayGainMode NOTIFY audioSettingsChanged)
    Q_PROPERTY(double replayGainPreamp READ replayGainPreamp NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool eqEnabled READ eqEnabled NOTIFY audioSettingsChanged)
    Q_PROPERTY(QString eqPreset READ eqPreset NOTIFY audioSettingsChanged)
    Q_PROPERTY(QStringList eqPresetNames READ eqPresetNames CONSTANT)
    Q_PROPERTY(QVariantList eqBands READ eqBands NOTIFY audioSettingsChanged)
    Q_PROPERTY(QVariantList outputDevices READ outputDevices NOTIFY outputDevicesChanged)
    Q_PROPERTY(QString outputDevice READ outputDevice NOTIFY audioSettingsChanged)
    Q_PROPERTY(int outputDeviceIndex READ outputDeviceIndex NOTIFY outputDevicesChanged)
    Q_PROPERTY(bool notificationsEnabled READ notificationsEnabled NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool reducedMotion READ reducedMotion NOTIFY audioSettingsChanged)
    Q_PROPERTY(int visualizerMode READ visualizerMode NOTIFY audioSettingsChanged)
    Q_PROPERTY(QString themeMode READ themeMode NOTIFY audioSettingsChanged)
    Q_PROPERTY(QString customAccent READ customAccent NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool ambientGlow READ ambientGlow NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool autoFetchLyrics READ autoFetchLyrics NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool autoFetchMissingOnLaunch READ autoFetchMissingOnLaunch NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool onboardingCompleted READ onboardingCompleted NOTIFY audioSettingsChanged)
    Q_PROPERTY(QString visualizerPalette READ visualizerPalette NOTIFY audioSettingsChanged)
    Q_PROPERTY(QString visualizerCustomColor READ visualizerCustomColor NOTIFY audioSettingsChanged)
    Q_PROPERTY(double visualizerSensitivity READ visualizerSensitivity NOTIFY audioSettingsChanged)
    Q_PROPERTY(QString visualizerBarStyle READ visualizerBarStyle NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool visualizerPeakCaps READ visualizerPeakCaps NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool visualizerShowGrid READ visualizerShowGrid NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool visualizerBloomSpin READ visualizerBloomSpin NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool visualizerLyricsOverlay READ visualizerLyricsOverlay NOTIFY audioSettingsChanged)

    // Library & view state
    Q_PROPERTY(int totalTrackCount READ totalTrackCount NOTIFY libraryChanged)
    Q_PROPERTY(QString trackSortBy READ trackSortBy NOTIFY libraryChanged)
    Q_PROPERTY(bool trackSortAscending READ trackSortAscending NOTIFY libraryChanged)
    Q_PROPERTY(QString smartFilter READ smartFilter NOTIFY libraryChanged)
    Q_PROPERTY(QString genreFilter READ genreFilter NOTIFY libraryChanged)
    Q_PROPERTY(QVariantMap homeRecommendations READ homeRecommendations NOTIFY homeRecommendationsChanged)
    Q_PROPERTY(QString homeRecommendationsState READ homeRecommendationsState NOTIFY homeRecommendationsStateChanged)
    Q_PROPERTY(QVariantList homeMixes READ homeMixes NOTIFY homeMixesChanged)
    Q_PROPERTY(QString activeMixId READ activeMixId NOTIFY activeMixChanged)
    Q_PROPERTY(QString activeMixAdaptation READ activeMixAdaptation NOTIFY activeMixChanged)
    Q_PROPERTY(QVariantList albumGroupingSuggestions READ albumGroupingSuggestions NOTIFY albumGroupingSuggestionsChanged)
    Q_PROPERTY(QString albumGroupingSuggestionsState READ albumGroupingSuggestionsState NOTIFY albumGroupingSuggestionsChanged)
    Q_PROPERTY(QString albumGroupingApprovalState READ albumGroupingApprovalState NOTIFY albumGroupingApprovalChanged)
    Q_PROPERTY(QVariantList hiddenTracks READ hiddenTracks NOTIFY hiddenTracksChanged)
    Q_PROPERTY(int hiddenTrackCount READ hiddenTrackCount NOTIFY hiddenTracksChanged)
    Q_PROPERTY(bool exclusionsBusy READ exclusionsBusy NOTIFY exclusionsBusyChanged)
    Q_PROPERTY(QVariantList duplicateGroups READ duplicateGroups NOTIFY duplicateReviewChanged)
    Q_PROPERTY(QString duplicateReviewState READ duplicateReviewState NOTIFY duplicateReviewChanged)
    Q_PROPERTY(bool verifyingDuplicates READ verifyingDuplicates NOTIFY duplicateVerificationChanged)
    Q_PROPERTY(int duplicateVerifyProgressCurrent READ duplicateVerifyProgressCurrent NOTIFY duplicateVerificationChanged)
    Q_PROPERTY(int duplicateVerifyProgressTotal READ duplicateVerifyProgressTotal NOTIFY duplicateVerificationChanged)
    Q_PROPERTY(qint64 activeSourceId READ activeSourceId NOTIFY libraryChanged)
    Q_PROPERTY(QString activeSourceName READ activeSourceName NOTIFY libraryChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY busyChanged)
    Q_PROPERTY(bool youtubeImporting READ youtubeImporting NOTIFY youtubeImportChanged)
    Q_PROPERTY(QString youtubeImportProgress READ youtubeImportProgress NOTIFY youtubeImportChanged)
    Q_PROPERTY(QString youtubeImportFailures READ youtubeImportFailures NOTIFY youtubeImportChanged)
    Q_PROPERTY(QString defaultMusicDirectory READ defaultMusicDirectory CONSTANT)
    Q_PROPERTY(QString youtubeDestination READ youtubeDestination NOTIFY youtubeDestinationChanged)
    Q_PROPERTY(bool fetchingArtwork READ fetchingArtwork NOTIFY busyChanged)
    Q_PROPERTY(int artworkProgressCurrent READ artworkProgressCurrent NOTIFY artworkProgressChanged)
    Q_PROPERTY(int artworkProgressTotal READ artworkProgressTotal NOTIFY artworkProgressChanged)
    Q_PROPERTY(bool fetchingLyrics READ fetchingLyrics NOTIFY busyChanged)
    Q_PROPERTY(bool fetchingLyricsBatch READ fetchingLyricsBatch NOTIFY busyChanged)
    Q_PROPERTY(int lyricsProgressCurrent READ lyricsProgressCurrent NOTIFY lyricsProgressChanged)
    Q_PROPERTY(int lyricsProgressTotal READ lyricsProgressTotal NOTIFY lyricsProgressChanged)
    Q_PROPERTY(bool matchingMetadata READ matchingMetadata NOTIFY busyChanged)
    Q_PROPERTY(int metadataProgressCurrent READ metadataProgressCurrent NOTIFY metadataProgressChanged)
    Q_PROPERTY(int metadataProgressTotal READ metadataProgressTotal NOTIFY metadataProgressChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY messagesChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY messagesChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY searchChanged)
    Q_PROPERTY(bool searchActive READ searchActive NOTIFY searchChanged)

    // Detail selection & inspector state
    Q_PROPERTY(QString selectedAlbumTitle READ selectedAlbumTitle NOTIFY detailChanged)
    Q_PROPERTY(QString selectedAlbumArtist READ selectedAlbumArtist NOTIFY detailChanged)
    Q_PROPERTY(QString selectedAlbumArtworkUrl READ selectedAlbumArtworkUrl NOTIFY detailChanged)
    Q_PROPERTY(QString selectedAlbumAccent READ selectedAlbumAccent NOTIFY detailChanged)
    Q_PROPERTY(QString selectedArtistName READ selectedArtistName NOTIFY detailChanged)
    Q_PROPERTY(qint64 selectedPlaylistId READ selectedPlaylistId NOTIFY playlistSelectionChanged)
    Q_PROPERTY(QString selectedPlaylistName READ selectedPlaylistName NOTIFY playlistSelectionChanged)
    Q_PROPERTY(QStringList selectedPlaylistCovers READ selectedPlaylistCovers NOTIFY playlistSelectionChanged)
    Q_PROPERTY(QVariantMap inspectedTrack READ inspectedTrack NOTIFY inspectedTrackChanged)
    Q_PROPERTY(QVariantMap statsData READ statsData NOTIFY statsChanged)
    Q_PROPERTY(QString statsRange READ statsRange NOTIFY statsChanged)
    Q_PROPERTY(QVariantMap homePreferences READ homePreferences NOTIFY homePreferencesChanged)

public:
    explicit Backend(const QString &dataDir = {}, bool useFakeAudio = false, bool enableMpris = true,
                     FilePicker *picker = nullptr, QObject *parent = nullptr);
    ~Backend() override;

    TrackListModel *tracksModel() { return &m_tracksModel; }
    TrackListModel *favoritesModel() { return &m_favoritesModel; }
    AlbumListModel *albumsModel() { return &m_albumsModel; }
    ArtistListModel *artistsModel() { return &m_artistsModel; }
    PlaylistListModel *playlistsModel() { return &m_playlistsModel; }
    TrackListModel *playlistTracksModel() { return &m_playlistTracksModel; }
    QueueListModel *queueModel() { return &m_queueModel; }
    SourceListModel *sourcesModel() { return &m_sourcesModel; }
    TrackListModel *detailTracksModel() { return &m_detailTracksModel; }
    AlbumListModel *artistAlbumsModel() { return &m_artistAlbumsModel; }
    TrackListModel *searchTracksModel() { return &m_searchTracksModel; }
    AlbumListModel *searchAlbumsModel() { return &m_searchAlbumsModel; }
    ArtistListModel *searchArtistsModel() { return &m_searchArtistsModel; }
    LyricsModel *lyricsModel() { return &m_lyricsModel; }
    QObject *audioEngineObject() { return &m_audio; }
    AudioEngine &audioEngine() { return m_audio; }
    Database &database() { return m_database; }

    QString playbackStatus() const { return m_audio.statusString(); }
    bool playing() const { return m_audio.status() == AudioEngine::Status::Playing; }
    bool hasCurrentTrack() const { return m_currentIndex >= 0 && m_currentIndex < m_queue.size(); }
    qint64 currentTrackId() const { return hasCurrentTrack() ? m_queue[m_currentIndex].track.id : 0; }
    bool currentTrackInLibrary() const;
    bool currentTrackFavorite() const { return currentTrackInLibrary() && m_favoriteIds.contains(currentTrackId()); }
    qint64 currentQueueItemId() const { return hasCurrentTrack() ? m_queue[m_currentIndex].id : 0; }
    int currentQueueIndex() const { return m_currentIndex; }
    QString currentTitle() const { return hasCurrentTrack() ? m_queue[m_currentIndex].track.title : QString(); }
    QString currentArtist() const { return hasCurrentTrack() ? m_queue[m_currentIndex].track.artist : QString(); }
    QString currentAlbum() const { return hasCurrentTrack() ? m_queue[m_currentIndex].track.album : QString(); }
    QString currentArtworkUrl() const;
    QString currentArtworkAccent() const {
        return hasCurrentTrack() ? m_queue[m_currentIndex].track.artworkAccent : QString();
    }
    QString currentCodec() const { return hasCurrentTrack() ? m_queue[m_currentIndex].track.codec : QString(); }
    int currentBitrate() const { return hasCurrentTrack() ? m_queue[m_currentIndex].track.bitrate : 0; }
    int currentSampleRate() const { return hasCurrentTrack() ? m_queue[m_currentIndex].track.sampleRate : 0; }
    bool currentIsLossless() const;
    QString currentAudioBadge() const;
    double positionSeconds() const;
    double durationSeconds() const;
    double volume() const { return m_settings.volume; }
    bool muted() const { return m_settings.muted; }
    bool shuffle() const { return m_settings.shuffle; }
    QString repeatMode() const { return m_settings.repeatMode; }

    bool gapless() const { return m_settings.gapless; }
    double crossfadeSeconds() const { return m_settings.crossfadeSeconds; }
    QString replayGainMode() const { return m_settings.replayGainMode; }
    double replayGainPreamp() const { return m_settings.replayGainPreamp; }
    bool eqEnabled() const { return m_settings.eqEnabled; }
    QString eqPreset() const { return m_settings.eqPreset; }
    QStringList eqPresetNames() const;
    QVariantList eqBands() const;
    QVariantList outputDevices() const;
    QString outputDevice() const { return m_settings.outputDevice; }
    int outputDeviceIndex() const;
    bool notificationsEnabled() const { return m_settings.notificationsEnabled; }
    bool reducedMotion() const { return m_settings.reducedMotion; }
    int visualizerMode() const { return m_settings.visualizerMode; }
    QString themeMode() const { return m_settings.themeMode; }
    QString customAccent() const { return m_settings.customAccent; }
    bool ambientGlow() const { return m_settings.ambientGlow; }
    bool autoFetchLyrics() const { return m_settings.autoFetchLyrics; }
    bool autoFetchMissingOnLaunch() const { return m_settings.autoFetchMissingOnLaunch; }
    bool onboardingCompleted() const { return m_settings.onboardingCompleted; }
    QString visualizerPalette() const { return m_settings.visualizerPalette; }
    QString visualizerCustomColor() const { return m_settings.visualizerCustomColor; }
    double visualizerSensitivity() const { return m_settings.visualizerSensitivity; }
    QString visualizerBarStyle() const { return m_settings.visualizerBarStyle; }
    bool visualizerPeakCaps() const { return m_settings.visualizerPeakCaps; }
    bool visualizerShowGrid() const { return m_settings.visualizerShowGrid; }
    bool visualizerBloomSpin() const { return m_settings.visualizerBloomSpin; }
    bool visualizerLyricsOverlay() const { return m_settings.visualizerLyricsOverlay; }

    int totalTrackCount() const { return m_totalTrackCount; }
    bool youtubeImporting() const { return m_youtubeImporting; }
    QString youtubeImportProgress() const;
    QString youtubeImportFailures() const { return m_youtubeFailures.join(QLatin1Char('\n')); }
    QString defaultMusicDirectory() const;
    QString youtubeDestination() const { return m_youtubeDestination; }
    QString trackSortBy() const { return m_trackSortBy; }
    bool trackSortAscending() const { return m_trackSortAscending; }
    QString smartFilter() const { return m_smartFilter; }
    QString genreFilter() const { return m_genreFilter; }
    qint64 activeSourceId() const { return m_activeSourceId; }
    QString activeSourceName() const { return m_activeSourceName; }
    bool scanning() const { return m_scanning; }
    bool fetchingArtwork() const { return m_artworkFetcher.running(); }
    int artworkProgressCurrent() const { return m_artworkFetcher.progressCurrent(); }
    int artworkProgressTotal() const { return m_artworkFetcher.progressTotal(); }
    bool fetchingLyrics() const { return m_lyricsFetcher.singleRunning() || m_lyricsFetcher.batchRunning(); }
    bool fetchingLyricsBatch() const { return m_lyricsFetcher.batchRunning(); }
    int lyricsProgressCurrent() const { return m_lyricsFetcher.progressCurrent(); }
    int lyricsProgressTotal() const { return m_lyricsFetcher.progressTotal(); }
    bool matchingMetadata() const { return m_metadataMatcher.running(); }
    int metadataProgressCurrent() const { return m_metadataMatcher.progressCurrent(); }
    int metadataProgressTotal() const { return m_metadataMatcher.progressTotal(); }
    QString statusMessage() const { return m_statusMessage; }
    QString errorMessage() const { return m_errorMessage; }
    QString searchQuery() const { return m_searchQuery; }
    bool searchActive() const { return !m_searchQuery.trimmed().isEmpty(); }

    QString selectedAlbumTitle() const { return m_selectedAlbumTitle; }
    QString selectedAlbumArtist() const { return m_selectedAlbumArtist; }
    QString selectedAlbumArtworkUrl() const { return m_selectedAlbumArtworkUrl; }
    QString selectedAlbumAccent() const { return m_selectedAlbumAccent; }
    QString selectedArtistName() const { return m_selectedArtistName; }
    qint64 selectedPlaylistId() const { return m_selectedPlaylistId; }
    QString selectedPlaylistName() const { return m_selectedPlaylistName; }
    QStringList selectedPlaylistCovers() const { return m_selectedPlaylistCovers; }
    QVariantMap inspectedTrack() const { return m_inspectedTrack; }
    QVariantMap statsData() const { return m_statsData; }
    QString statsRange() const { return m_statsRange; }
    QVariantMap homePreferences() const { return m_database.homePreferences(); }

    QVariantMap mprisMetadata() const;
    QVariantMap controlStatus() const;

    // Library actions
    Q_INVOKABLE bool openExternalPath(const QString &path);
    Q_INVOKABLE void pinMiniPlayerWindow();
    Q_INVOKABLE void chooseFolder();
    Q_INVOKABLE void scanFolder(const QString &folderPath);
    Q_INVOKABLE void rescanSource(qint64 sourceId);
    Q_INVOKABLE void removeSource(qint64 sourceId);
    Q_INVOKABLE void fetchMissingArtwork();
    Q_INVOKABLE void cancelArtworkFetch();
    Q_INVOKABLE void fetchLyricsForCurrentTrack();
    Q_INVOKABLE void fetchMissingLyrics();
    Q_INVOKABLE void cancelLyricsFetch();
    Q_INVOKABLE void matchUnknownAlbums();
    Q_INVOKABLE void matchTrackMetadata(qint64 trackId);
    Q_INVOKABLE void cancelMetadataMatch();
    Q_INVOKABLE QVariantMap missingDataSummary() const;
    Q_INVOKABLE void checkMissingDataOnLaunch();
    Q_INVOKABLE void chooseAlbumCover(const QString &title, const QString &artist);
    Q_INVOKABLE void setAlbumCoverFile(const QString &title, const QString &artist, const QString &imagePath);
    Q_INVOKABLE void pruneArtworkCache();
    Q_INVOKABLE void dismissMessages();

    // Sorting, smart views, Track Info & opt-in Tag Editor
    Q_INVOKABLE void setTrackSort(const QString &sortBy, bool ascending);
    Q_INVOKABLE void toggleTrackSort(const QString &sortBy);
    Q_INVOKABLE void setSmartFilter(const QString &filter);
    Q_INVOKABLE void openSourceFolder(qint64 sourceId);
    Q_INVOKABLE void closeSourceFolder();
    Q_INVOKABLE void revealTrackInFolder(qint64 trackId);
    Q_INVOKABLE void inspectTrack(qint64 trackId);
    Q_INVOKABLE QVariantMap albumArtistGroupingPreview(const QVariantList &trackIds) const;
    Q_INVOKABLE bool setAlbumArtistGrouping(const QVariantList &trackIds, const QString &artist, bool restore = false);
    Q_INVOKABLE bool openAlbumForTrack(qint64 trackId);
    QVariantList albumGroupingSuggestions() const { return m_albumGroupingSuggestions; }
    QString albumGroupingSuggestionsState() const { return m_albumGroupingSuggestionsState; }
    QString albumGroupingApprovalState() const { return m_albumGroupingApprovalState; }
    Q_INVOKABLE void findAlbumGroupingSuggestions();
    Q_INVOKABLE QVariantMap albumGroupingSuggestionPreview(int index) const;
    Q_INVOKABLE bool approveAlbumGroupingSuggestion(int index);
    QVariantList hiddenTracks() const { return m_hiddenTracks; }
    int hiddenTrackCount() const { return static_cast<int>(m_hiddenTracks.size()); }
    bool exclusionsBusy() const;
    Q_INVOKABLE QVariantMap hideTrackPreview(qint64 trackId) const;
    Q_INVOKABLE QVariantMap hideTracksPreview(const QVariantList &trackIds) const;
    Q_INVOKABLE bool hideTrackFromLibrary(qint64 trackId);
    Q_INVOKABLE bool hideTracksFromLibrary(const QVariantList &trackIds);
    Q_INVOKABLE QVariantMap removeTracksFromLibrary(const QVariantList &trackIds, bool moveToTrash = false);
    Q_INVOKABLE bool restoreHiddenTrack(qint64 trackId);
    Q_INVOKABLE void refreshHiddenTracks();
    Q_INVOKABLE bool isTrackHidden(qint64 trackId) const { return m_hiddenIds.contains(trackId); }
    QVariantList duplicateGroups() const { return m_duplicateGroups; }
    QString duplicateReviewState() const { return m_duplicateReviewState; }
    bool verifyingDuplicates() const { return m_verifyingDuplicates; }
    int duplicateVerifyProgressCurrent() const { return m_duplicateVerifyProgressCurrent; }
    int duplicateVerifyProgressTotal() const { return m_duplicateVerifyProgressTotal; }
    Q_INVOKABLE void loadDuplicateReview();
    Q_INVOKABLE void verifyDuplicateGroup(int groupIndex);
    Q_INVOKABLE void verifyAllDuplicates();
    Q_INVOKABLE void cancelDuplicateVerification();
    Q_INVOKABLE void loadListeningStats(const QString &range = QStringLiteral("all"));
    Q_INVOKABLE bool saveTrackTags(qint64 trackId, const QString &title, const QString &artist,
                                   const QString &albumArtist, const QString &album, const QString &genre,
                                   int year, int trackNumber, int discNumber);

    // Search & detail navigation
    Q_INVOKABLE void setSearchQuery(const QString &query);
    Q_INVOKABLE void clearSearch();
    Q_INVOKABLE void openAlbum(const QString &title, const QString &artist);
    Q_INVOKABLE void closeAlbum();
    Q_INVOKABLE void openArtist(const QString &name);
    Q_INVOKABLE void closeArtist();

    // Playback & queue actions
    Q_INVOKABLE void playLibraryTrack(qint64 trackId);
    Q_INVOKABLE void playFavoriteTrack(qint64 trackId);
    Q_INVOKABLE void playDetailTrack(qint64 trackId);
    Q_INVOKABLE void playPlaylistTrack(qint64 playlistId, qint64 trackId);
    Q_INVOKABLE void playAlbum(const QString &title, const QString &artist);
    Q_INVOKABLE void playArtist(const QString &name);
    Q_INVOKABLE void playPlaylist(qint64 playlistId);
    Q_INVOKABLE void playTrack(qint64 trackId);
    Q_INVOKABLE void playQueueItem(qint64 queueItemId);
    Q_INVOKABLE void togglePlayback();
    Q_INVOKABLE void pausePlayback();
    Q_INVOKABLE void resumePlayback();
    Q_INVOKABLE QVariantList homeTracks(const QString &section) const;
    Q_INVOKABLE void setGenreFilter(const QString &genre);
    Q_INVOKABLE void browseGenre(const QString &genre);
    Q_INVOKABLE void requestHomeRecommendations();
    void checkHomeCalendar();
    QVariantMap homeRecommendations() const { return m_homeRecommendations; }
    QString homeRecommendationsState() const { return m_homeRecommendationsState; }
    QVariantList homeMixes() const { return m_homeMixes; }
    QString activeMixId() const { return m_mixSession.active ? m_mixSession.mixId : QString(); }
    QString activeMixAdaptation() const { return m_mixSession.active ? m_mixSession.adaptationNotice : QString(); }
    Q_INVOKABLE void playMix(const QString &mixId);
    Q_INVOKABLE void refreshMix(const QString &mixId);
    Q_INVOKABLE qint64 saveMixAsPlaylist(const QString &mixId, const QString &name = {});
    Q_INVOKABLE bool setHomePreferences(const QVariantMap &preferences);
    Q_INVOKABLE void resetHomePreferences();
    Q_INVOKABLE void stopPlayback();
    Q_INVOKABLE void seekPlayback(double seconds);
    Q_INVOKABLE void seekRelative(double deltaSeconds);
    Q_INVOKABLE void setVolume(double volume);
    Q_INVOKABLE void toggleMute();
    Q_INVOKABLE void nextTrack();
    Q_INVOKABLE void previousTrack();
    Q_INVOKABLE void toggleShuffle();
    Q_INVOKABLE void setShuffle(bool enabled);
    Q_INVOKABLE void cycleRepeat();
    Q_INVOKABLE void setRepeatMode(const QString &mode);

    // Audio DSP & output controls
    Q_INVOKABLE void setGapless(bool enabled);
    Q_INVOKABLE void setCrossfadeSeconds(double seconds);
    Q_INVOKABLE void setReplayGainMode(const QString &mode);
    Q_INVOKABLE void setReplayGainPreamp(double preampDb);
    Q_INVOKABLE void setEqEnabled(bool enabled);
    Q_INVOKABLE void applyEqPreset(const QString &presetName);
    Q_INVOKABLE void setEqBand(int bandIndex, double gainDb);
    Q_INVOKABLE void resetEqualizer();
    Q_INVOKABLE void setOutputDevice(const QString &deviceId);
    Q_INVOKABLE void setOutputDeviceByIndex(int index);
    Q_INVOKABLE void refreshOutputDevices();
    Q_INVOKABLE void setNotificationsEnabled(bool enabled);
    Q_INVOKABLE void setReducedMotion(bool reduced);
    Q_INVOKABLE void setVisualizerMode(int mode);
    Q_INVOKABLE void setThemeMode(const QString &mode);
    Q_INVOKABLE void setCustomAccent(const QString &hexColor);
    Q_INVOKABLE void setAmbientGlow(bool enabled);
    Q_INVOKABLE void setAutoFetchLyrics(bool enabled);
    Q_INVOKABLE void setAutoFetchMissingOnLaunch(bool enabled);
    Q_INVOKABLE void completeOnboarding();
    Q_INVOKABLE void setVisualizerPalette(const QString &palette);
    Q_INVOKABLE void setVisualizerCustomColor(const QString &hexColor);
    Q_INVOKABLE void setVisualizerSensitivity(double sensitivity);
    Q_INVOKABLE void setVisualizerBarStyle(const QString &style);
    Q_INVOKABLE void setVisualizerPeakCaps(bool enabled);
    Q_INVOKABLE void setVisualizerShowGrid(bool enabled);
    Q_INVOKABLE void setVisualizerBloomSpin(bool enabled);
    Q_INVOKABLE void setVisualizerLyricsOverlay(bool enabled);

    Q_INVOKABLE void enqueueTrack(qint64 trackId, bool playNext = false);
    Q_INVOKABLE void enqueueTracks(const QVariantList &trackIds, bool playNext = false);
    Q_INVOKABLE void removeQueueItem(qint64 queueItemId);
    Q_INVOKABLE void moveQueueItem(qint64 queueItemId, int toIndex);
    Q_INVOKABLE void clearQueue();

    // Favorites & playlists
    Q_INVOKABLE void toggleFavorite(qint64 trackId);
    Q_INVOKABLE void setTracksFavorite(const QVariantList &trackIds, bool favorite);
    Q_INVOKABLE void selectPlaylist(qint64 playlistId);
    Q_INVOKABLE qint64 createPlaylist(const QString &name);
    Q_INVOKABLE void renamePlaylist(qint64 playlistId, const QString &name);
    Q_INVOKABLE void deletePlaylist(qint64 playlistId);
    Q_INVOKABLE void addToPlaylist(qint64 playlistId, qint64 trackId);
    Q_INVOKABLE void addTracksToPlaylist(qint64 playlistId, const QVariantList &trackIds);
    Q_INVOKABLE void removeFromPlaylist(qint64 playlistId, qint64 trackId);
    Q_INVOKABLE void movePlaylistTrack(qint64 playlistId, qint64 trackId, int toIndex);
    Q_INVOKABLE void chooseImportPlaylist();
    Q_INVOKABLE void importPlaylistFile(const QString &filePath);
    Q_INVOKABLE void importYoutubePlaylist(const QString &url, const QString &name, const QString &directory,
                                           const QString &type = QStringLiteral("songs"));
    Q_INVOKABLE void cancelYoutubeImport();
    Q_INVOKABLE void chooseYoutubeDestination();
    Q_INVOKABLE void chooseExportPlaylist(qint64 playlistId);
    Q_INVOKABLE void exportPlaylistFile(qint64 playlistId, const QString &filePath);

signals:
    void homePreferencesChanged();
    void homeHistoryChanged();
    void homeRecommendationsChanged();
    void homeRecommendationsStateChanged();
    void homeMixesChanged();
    void activeMixChanged();
    void albumGroupingSuggestionsChanged();
    void albumGroupingApprovalChanged();
    void hiddenTracksChanged();
    void exclusionsBusyChanged();
    void duplicateReviewChanged();
    void duplicateVerificationChanged();
    void playbackChanged();
    void playbackFavoriteChanged();
    void positionChanged();
    void durationChanged();
    void settingsChanged();
    void audioSettingsChanged();
    void outputDevicesChanged();
    void libraryChanged();
    void busyChanged();
    void artworkProgressChanged();
    void lyricsProgressChanged();
    void metadataProgressChanged();
    void messagesChanged();
    void searchChanged();
    void detailChanged();
    void playlistSelectionChanged();
    void inspectedTrackChanged();
    void statsChanged();
    void youtubeImportChanged();
    void youtubeDestinationChanged();

private:
    void reloadLibrary();
    void reloadTracksModel();
    void reloadPlaylistsOnly();
    void reloadHiddenTracks();
    QString exclusionsBusyReason() const;
    void startDuplicateVerification(const QVector<int> &groupIndices);
    void loadLyricsForCurrentTrack(bool allowAutoFetch = false);
    void notifyCurrentTrack();
    void executeSearch();
    void playCollection(QVector<Track> tracks, qint64 startTrackId = 0);
    void startCurrentTrack(double startPosition = 0.0, bool fadeIn = false);
    void recordMeasuredPlay(qint64 trackId);
    void flushListeningTime();
    void finishListening(bool naturalEnd, bool allowMixAdaptation = false);
    void recordMixSessionSkip(const Track &track);
    void recordMixSessionCompletion(const Track &track);
    void adaptActiveMixTail();
    void ensureMixQueueReplenished();
    void clearActiveMixSession();
    QVariantMap buildMixCard(const MixEngine::MixResult &mix, const QVector<Track> &tracks) const;
    QString mixTitle(MixEngine::MixKind kind) const;
    QString mixSubtitle(MixEngine::MixKind kind) const;
    QString mixReasonText(const MixEngine::MixResult &mix) const;
    QString mixUnlockHintText(const MixEngine::MixEligibility &eligibility) const;
    void advanceTrack(bool fromEos, bool fadeInNext = false);
    void syncGaplessNextTrack();
    void onGaplessTransitioned();
    void applyShuffleOrder(bool keepCurrentFirst, qint64 avoidFirstId = 0);
    void restoreUnshuffledOrder();
    void persistQueueOrder();
    void persistSettings();
    void schedulePersistSettings();
    QNetworkAccessManager *sharedNetwork();
    void applyAllAudioSettings();
    void setStatus(const QString &message);
    void setError(const QString &message, bool homeOwned = false);
    void clearError();
    void pushMprisStatus();
    void pushMprisMetadata();
    void pushMprisSettings();
    void startScanJob(const QString &folderPath, qint64 existingSourceId, bool announceResult, bool youtubeImport = false);
    void startNextPendingScan();
    void readYoutubeOutput();
    void readYoutubeErrors(bool flush = false);
    void advanceLaunchEnrichment(int stage);
    void finishYoutubeScan(const ScanOutcome &outcome, const QString &error);

    struct PendingScan {
        QString folderPath;
        qint64 existingSourceId = 0;
        bool announceResult = true;
        bool youtubeImport = false;
    };

    Database m_database;
    ArtworkCache m_artworkCache;
    AudioEngine m_audio;
    LibraryWatcher m_watcher;
    MprisService m_mpris;
    DesktopNotifier m_notifier;
    ArtworkFetcher m_artworkFetcher;
    LyricsFetcher m_lyricsFetcher;
    MetadataMatcher m_metadataMatcher;
    std::unique_ptr<QNetworkAccessManager> m_sharedNetwork;
    FilePicker *m_picker = nullptr;
    bool m_useFakeAudio = false;
    QSet<qint64> m_lyricsTriedSession;
    quint64 m_lyricsLoadGeneration = 0;
    qint64 m_loadedLyricsTrackId = 0;
    bool m_manualLyricsRequest = false;
    qint64 m_pendingMatchedInspectId = 0;
    bool m_launchCheckActive = false;

    TrackListModel m_tracksModel;
    TrackListModel m_favoritesModel;
    AlbumListModel m_albumsModel;
    ArtistListModel m_artistsModel;
    PlaylistListModel m_playlistsModel;
    TrackListModel m_playlistTracksModel;
    QueueListModel m_queueModel;
    SourceListModel m_sourcesModel;
    TrackListModel m_detailTracksModel;
    AlbumListModel m_artistAlbumsModel;
    TrackListModel m_searchTracksModel;
    AlbumListModel m_searchAlbumsModel;
    ArtistListModel m_searchArtistsModel;
    LyricsModel m_lyricsModel;

    QVector<QueueItem> m_queue;
    int m_currentIndex = -1;
    int m_gaplessNextIndex = -1;
    double m_resumePositionSeconds = 0.0;
    QVector<qint64> m_history;
    QVector<qint64> m_unshuffledQueueOrder;
    std::mt19937_64 m_rng;
    PlaybackSettings m_settings;
    int m_consecutiveErrors = 0;
    QTimer m_positionSaveTimer;
    qint64 m_listeningHistoryId = 0;
    qint64 m_listenedMs = 0;
    qint64 m_savedListenedMs = 0;
    QTimer m_settingsSaveTimer;
    QFutureWatcher<QVariantMap> m_homeRecommendationsWatcher;
    QTimer m_homeCalendarTimer;
    QTimeZone m_homeJobZone;
    QDate m_homeJobDate;
    qint64 m_homeJobUtcDay = 0;
    QVariantMap m_homeRecommendations;
    QString m_homeRecommendationsState = QStringLiteral("loading");
    QVariantList m_homeMixes;
    QHash<QString, quint64> m_mixRefreshNonces;
    struct MixSessionContext {
        bool active = false;
        bool adaptationPending = false;
        QString mixId;
        MixEngine::MixKind kind = MixEngine::MixKind::Supermix;
        quint64 seed = 0;
        quint64 refillRound = 0;
        MixEngine::SessionFeedback feedback;
        QString adaptationNotice;
        void clear() {
            active = false;
            adaptationPending = false;
            mixId.clear();
            seed = 0;
            refillRound = 0;
            feedback = {};
            adaptationNotice.clear();
        }
    };
    MixSessionContext m_mixSession;
    void setHomeRecommendationsState(const QString &state);
    bool m_homeRecommendationsPending = false;
    bool m_homeRecommendationsInFlight = false;
    quint64 m_homeRecommendationsGeneration = 0;
    quint64 m_homeRecommendationsJobGeneration = 0;
    QFutureWatcher<QVariantMap> m_albumGroupingSuggestionsWatcher;
    QVariantList m_albumGroupingSuggestions;
    QString m_albumGroupingSuggestionsState = QStringLiteral("idle");
    quint64 m_albumGroupingSuggestionsGeneration = 0;
    quint64 m_albumGroupingSuggestionsJobGeneration = 0;
    QFutureWatcher<QVariantMap> m_albumGroupingApprovalWatcher;
    QString m_albumGroupingApprovalState = QStringLiteral("idle");
    bool m_groupingDeferredLaunchCheck = false;

    QSet<qint64> m_favoriteIds;
    QSet<qint64> m_hiddenIds;
    QVariantList m_hiddenTracks;
    QFutureWatcher<QVariantMap> m_duplicateReviewWatcher;
    QVariantList m_duplicateGroups;
    QString m_duplicateReviewState = QStringLiteral("idle");
    quint64 m_duplicateReviewGeneration = 0;
    quint64 m_duplicateReviewJobGeneration = 0;
    QFutureWatcher<QVariantMap> m_duplicateVerifyWatcher;
    std::shared_ptr<std::atomic<bool>> m_duplicateVerifyCancel;
    quint64 m_duplicateVerifyJobGeneration = 0;
    bool m_verifyingDuplicates = false;
    int m_duplicateVerifyProgressCurrent = 0;
    int m_duplicateVerifyProgressTotal = 0;
    int m_totalTrackCount = 0;
    QString m_trackSortBy = QStringLiteral("title");
    bool m_trackSortAscending = true;
    QString m_smartFilter = QStringLiteral("all");
    QString m_genreFilter;
    qint64 m_activeSourceId = 0;
    QString m_activeSourceName;
    QString m_activeSourcePath;
    QString m_searchQuery;
    QTimer m_searchTimer;

    QString m_selectedAlbumTitle;
    QString m_selectedAlbumArtist;
    QString m_selectedAlbumArtworkUrl;
    QString m_selectedAlbumAccent;
    QString m_selectedArtistName;
    qint64 m_selectedPlaylistId = 0;
    QString m_selectedPlaylistName;
    QStringList m_selectedPlaylistCovers;
    QVariantMap m_inspectedTrack;
    QVariantMap m_statsData;
    QString m_statsRange = QStringLiteral("all");

    // Pending portal file picker context
    qint64 m_pendingExportPlaylistId = 0;
    QString m_pendingCoverAlbumTitle;
    QString m_pendingCoverAlbumArtist;
    bool m_pendingCoverPicker = false;
    QString m_pendingOpenFilePath;

    bool m_scanning = false;
    QString m_statusMessage;
    QString m_errorMessage;
    bool m_errorIsHomeOwned = false;
    bool m_errorIsGroupingOwned = false;
    QVector<PendingScan> m_pendingScans;
    QFutureWatcher<ScanOutcome> m_scanWatcher;
    QFutureWatcher<QHash<QString, QString>> m_accentsWatcher;
    std::unique_ptr<QEventLoopLocker> m_scanLocker;
    PendingScan m_activeScan;
    QProcess m_youtubeProcess;
    bool m_youtubeImporting = false;
    bool m_youtubeCanceled = false;
    bool m_youtubeFailed = false;
    QString m_youtubeFolder;
    QString m_youtubeName;
    QString m_youtubeType;
    QString m_youtubeImportProgress;
    int m_youtubeItemIndex = 0;
    int m_youtubeItemTotal = 0;
    QString m_youtubeDestination;
    bool m_choosingYoutubeDestination = false;
    QByteArray m_youtubeOutput;
    QString m_youtubeError;
    QByteArray m_youtubeErrorBuffer;
    QStringList m_youtubeFailures;
    QStringList m_youtubePaths;
};
