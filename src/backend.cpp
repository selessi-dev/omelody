#include "backend.h"
#include "playbackoutcome.h"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QtConcurrent/QtConcurrent>
#include <QThread>

#include <algorithm>
#include <chrono>
#include <cmath>

#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

#include "playlistio.h"
#include "portalfilepicker.h"

namespace {

struct EqPresetDef {
    const char *name;
    std::array<double, 10> bands;
};

constexpr std::array<EqPresetDef, 7> kEqPresets = {{
    {"Flat", {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0}},
    {"Bass Boost", {5.5, 4.5, 3.0, 1.5, 0.0, 0.0, 0.0, 0.5, 1.0, 1.0}},
    {"Acoustic", {2.0, 2.0, 1.5, 0.5, 1.5, 1.5, 2.5, 3.0, 2.5, 1.5}},
    {"Electronic", {4.5, 3.5, 1.5, -1.0, -1.5, 1.0, 2.0, 3.0, 4.0, 4.5}},
    {"Vocal", {-2.0, -1.5, 0.0, 2.0, 4.0, 4.0, 2.5, 1.0, 0.0, -1.0}},
    {"Rock", {4.0, 3.0, 1.5, -1.0, -1.5, 0.5, 2.5, 3.5, 4.0, 3.5}},
    {"Late Night", {2.5, 2.0, 0.5, -1.5, -1.0, 0.0, 1.5, 2.0, 1.0, -1.0}},
}};

QString defaultDataDirectory() {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dir.isEmpty())
        dir = QDir::homePath() + QStringLiteral("/.local/share/omelody");
    return dir;
}

QString resolveDataDirectory(const QString &overrideDir) {
    return overrideDir.isEmpty() ? defaultDataDirectory() : overrideDir;
}

} // namespace

Backend::Backend(const QString &dataDir, bool useFakeAudio, bool enableMpris, FilePicker *picker, QObject *parent)
    : QObject(parent),
      m_artworkCache(resolveDataDirectory(dataDir) + QStringLiteral("/artwork")),
      m_audio(useFakeAudio, this),
      m_watcher(this),
      m_mpris(this, this),
      m_notifier(enableMpris, this),
      m_artworkFetcher(m_database, m_artworkCache, this),
      m_lyricsFetcher(resolveDataDirectory(dataDir) + QStringLiteral("/lyrics"), this),
      m_metadataMatcher(m_database, m_artworkCache, this),
      m_picker(picker ? picker : new PortalFilePicker(this)),
      m_useFakeAudio(useFakeAudio),
      m_rng(static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count())) {
    connect(this, &Backend::playbackChanged, this, &Backend::playbackFavoriteChanged);
    connect(this, &Backend::libraryChanged, this, &Backend::playbackFavoriteChanged);
    connect(this, &Backend::homeHistoryChanged, this, &Backend::playbackFavoriteChanged);
    const QString root = resolveDataDirectory(dataDir);
    QDir().mkpath(root);
    QFile::setPermissions(root, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

    // Lazily share one QNetworkAccessManager across all fetchers (0 created at startup).
    auto netProvider = [this]() { return sharedNetwork(); };
    m_artworkFetcher.setNetworkProvider(netProvider);
    m_lyricsFetcher.setNetworkProvider(netProvider);
    m_metadataMatcher.setNetworkProvider(netProvider);

    QString dbError;
    if (!m_database.open(root + QStringLiteral("/omelody.sqlite3"), &dbError))
        setError(tr("Could not open library database: %1").arg(dbError));

    const auto invalidateHome = [this] {
        ++m_homeRecommendationsGeneration;
        setHomeRecommendationsState(QStringLiteral("loading"));
        if (m_homeRecommendationsInFlight)
            m_homeRecommendationsPending = true;
    };
    connect(this, &Backend::libraryChanged, this, invalidateHome);
    connect(this, &Backend::libraryChanged, this, [this] {
        ++m_albumGroupingSuggestionsGeneration;
        if (m_albumGroupingSuggestionsState != QStringLiteral("idle")
            && m_albumGroupingSuggestionsState != QStringLiteral("loading")) {
            m_albumGroupingSuggestions.clear();
            m_albumGroupingSuggestionsState = QStringLiteral("stale");
            emit albumGroupingSuggestionsChanged();
        }
        ++m_duplicateReviewGeneration;
        if (m_duplicateVerifyCancel)
            m_duplicateVerifyCancel->store(true);
        if (m_duplicateReviewState != QStringLiteral("idle")
            && m_duplicateReviewState != QStringLiteral("loading")) {
            m_duplicateGroups.clear();
            m_duplicateReviewState = QStringLiteral("stale");
            emit duplicateReviewChanged();
        }
    });
    connect(&m_duplicateReviewWatcher, &QFutureWatcher<QVariantMap>::finished, this, [this] {
        const QVariantMap result = m_duplicateReviewWatcher.result();
        if (m_duplicateReviewJobGeneration != m_duplicateReviewGeneration) {
            m_duplicateGroups.clear();
            m_duplicateReviewState = QStringLiteral("stale");
        } else if (result.contains(QStringLiteral("error"))) {
            m_duplicateGroups.clear();
            m_duplicateReviewState = QStringLiteral("error");
            setError(tr("Could not load duplicate candidates: %1").arg(result.value(QStringLiteral("error")).toString()));
        } else {
            m_duplicateGroups = result.value(QStringLiteral("groups")).toList();
            m_duplicateReviewState = QStringLiteral("ready");
        }
        emit duplicateReviewChanged();
    });
    connect(&m_duplicateVerifyWatcher, &QFutureWatcher<QVariantMap>::finished, this, [this] {
        m_verifyingDuplicates = false;
        const QVariantMap result = m_duplicateVerifyWatcher.result();
        const bool canceled = result.value(QStringLiteral("canceled")).toBool();
        if (!canceled && m_duplicateVerifyJobGeneration == m_duplicateReviewGeneration
            && m_duplicateReviewState == QStringLiteral("ready")) {
            const QVariantMap updates = result.value(QStringLiteral("groups")).toMap();
            for (auto it = updates.constBegin(); it != updates.constEnd(); ++it) {
                bool ok = false;
                const int idx = it.key().toInt(&ok);
                if (ok && idx >= 0 && idx < m_duplicateGroups.size())
                    m_duplicateGroups[idx] = it.value();
            }
            emit duplicateReviewChanged();
        }
        m_duplicateVerifyProgressCurrent = 0;
        m_duplicateVerifyProgressTotal = 0;
        emit duplicateVerificationChanged();
    });
    connect(&m_albumGroupingSuggestionsWatcher, &QFutureWatcher<QVariantMap>::finished, this, [this] {
        const QVariantMap result = m_albumGroupingSuggestionsWatcher.result();
        if (m_albumGroupingSuggestionsJobGeneration != m_albumGroupingSuggestionsGeneration) {
            m_albumGroupingSuggestions.clear();
            m_albumGroupingSuggestionsState = QStringLiteral("stale");
        } else if (result.contains(QStringLiteral("error"))) {
            m_albumGroupingSuggestions.clear();
            m_albumGroupingSuggestionsState = QStringLiteral("error");
            setError(tr("Could not find album grouping suggestions: %1").arg(result.value(QStringLiteral("error")).toString()));
        } else {
            m_albumGroupingSuggestions = result.value(QStringLiteral("suggestions")).toList();
            m_albumGroupingSuggestionsState = QStringLiteral("ready");
        }
        emit albumGroupingSuggestionsChanged();
    });
    connect(&m_albumGroupingApprovalWatcher, &QFutureWatcher<QVariantMap>::finished, this, [this] {
        const QVariantMap result = m_albumGroupingApprovalWatcher.result();
        if (result.value(QStringLiteral("ok")).toBool()) {
            if (!m_selectedAlbumTitle.isEmpty() && m_database.albumTracks(m_selectedAlbumTitle, m_selectedAlbumArtist).isEmpty())
                closeAlbum();
            if (!m_selectedArtistName.isEmpty() && m_database.artistTracks(m_selectedArtistName).isEmpty()
                && m_database.artistAlbums(m_selectedArtistName).isEmpty())
                closeArtist();
            reloadLibrary();
            if (m_errorIsGroupingOwned)
                clearError();
            setStatus(tr("Album grouping updated."));
            m_albumGroupingApprovalState = QStringLiteral("success");
        } else {
            const QString error = result.value(QStringLiteral("error")).toString();
            const bool stale = error.startsWith(QStringLiteral("Suggestion is stale"));
            if (stale) {
                m_albumGroupingSuggestions.clear();
                m_albumGroupingSuggestionsState = QStringLiteral("stale");
                emit albumGroupingSuggestionsChanged();
            }
            setError(stale
                         ? tr("This suggestion changed. Check again before applying.")
                         : error);
            m_errorIsGroupingOwned = true;
            m_albumGroupingApprovalState = QStringLiteral("error");
        }
        emit albumGroupingApprovalChanged();
        if (!m_pendingScans.isEmpty() && !m_scanWatcher.isRunning())
            startNextPendingScan();
        if (m_groupingDeferredLaunchCheck) {
            m_groupingDeferredLaunchCheck = false;
            QTimer::singleShot(0, this, &Backend::checkMissingDataOnLaunch);
        }
    });
    connect(this, &Backend::homeHistoryChanged, this, invalidateHome);
    connect(this, &Backend::homePreferencesChanged, this, invalidateHome);
    connect(this, &Backend::busyChanged, this, &Backend::exclusionsBusyChanged);
    connect(this, &Backend::youtubeImportChanged, this, &Backend::exclusionsBusyChanged);
    connect(this, &Backend::albumGroupingApprovalChanged, this, &Backend::exclusionsBusyChanged);
    connect(&m_watcher, &LibraryWatcher::pendingChanged, this, &Backend::exclusionsBusyChanged);
    m_homeCalendarTimer.setObjectName(QStringLiteral("homeCalendarTimer"));
    m_homeCalendarTimer.setInterval(60000);
    connect(&m_homeCalendarTimer, &QTimer::timeout, this, &Backend::checkHomeCalendar);
    m_homeCalendarTimer.start();
    connect(&m_homeRecommendationsWatcher, &QFutureWatcher<QVariantMap>::finished, this, [this] {
        m_homeRecommendationsInFlight = false;
        if (m_homeRecommendationsPending) {
            m_homeRecommendationsPending = false;
            requestHomeRecommendations();
            return;
        }
        QVariantMap result = m_homeRecommendationsWatcher.result();
        if (m_homeRecommendationsJobGeneration != m_homeRecommendationsGeneration)
            return;
        const QTimeZone zone = QTimeZone::systemTimeZone();
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        if (zone != m_homeJobZone || now / 86400 != m_homeJobUtcDay
            || QDateTime::fromSecsSinceEpoch(now, zone).date() != m_homeJobDate) {
            requestHomeRecommendations();
            return;
        }
        if (result.contains(QStringLiteral("_error"))) {
            setHomeRecommendationsState(QStringLiteral("error"));
            setError(tr("Could not load Home recommendations: %1").arg(result.value(QStringLiteral("_error")).toString()), true);
        } else {
            QVariantMap milestones = result.value(QStringLiteral("milestones")).toMap();
            const qint64 snapshotId = result.take(QStringLiteral("_historyId")).toLongLong();
            const qint64 checkpoint = milestones.take(QStringLiteral("_checkpoint")).toLongLong();
            if (snapshotId > 0 && snapshotId == m_listeningHistoryId)
                milestones[QStringLiteral("milliseconds")] = milestones.value(QStringLiteral("milliseconds")).toLongLong()
                    + qMax(qint64(0), m_savedListenedMs - checkpoint);
            if (result.contains(QStringLiteral("milestones")))
                result.insert(QStringLiteral("milestones"), milestones);
            if (result.contains(QStringLiteral("_mixesRaw"))) {
                const QVariantList rawMixes = result.take(QStringLiteral("_mixesRaw")).toList();
                QVariantList localizedMixes;
                localizedMixes.reserve(rawMixes.size());
                for (const QVariant &entry : rawMixes) {
                    const QVariantMap m = entry.toMap();
                    MixEngine::MixResult mr;
                    MixEngine::parseMixKind(m.value(QStringLiteral("id")).toString(), &mr.kind);
                    mr.eligible = m.value(QStringLiteral("eligible")).toBool();
                    mr.reasonKey = m.value(QStringLiteral("reasonKey")).toString();
                    mr.primaryTopic = m.value(QStringLiteral("primaryTopic")).toString();
                    mr.avoidedTopic = m.value(QStringLiteral("avoidedTopic")).toString();
                    mr.preferredTopic = m.value(QStringLiteral("preferredTopic")).toString();
                    mr.eligibility.kind = mr.kind;
                    mr.eligibility.eligible = mr.eligible;
                    mr.eligibility.currentTracks = m.value(QStringLiteral("currentTracks")).toInt();
                    mr.eligibility.requiredTracks = m.value(QStringLiteral("requiredTracks")).toInt();
                    mr.eligibility.currentSecondary = m.value(QStringLiteral("currentSecondary")).toInt();
                    mr.eligibility.requiredSecondary = m.value(QStringLiteral("requiredSecondary")).toInt();
                    mr.eligibility.currentListenedMs = m.value(QStringLiteral("currentListenedMs")).toLongLong();
                    mr.eligibility.requiredListenedMs = m.value(QStringLiteral("requiredListenedMs")).toLongLong();
                    mr.eligibility.currentPlays = m.value(QStringLiteral("currentPlays")).toInt();
                    mr.eligibility.requiredPlays = m.value(QStringLiteral("requiredPlays")).toInt();
                    mr.eligibility.unlockHintKey = m.value(QStringLiteral("unlockHintKey")).toString();

                    QVariantMap card;
                    card.insert(QStringLiteral("id"), MixEngine::mixKindId(mr.kind));
                    card.insert(QStringLiteral("title"), mixTitle(mr.kind));
                    card.insert(QStringLiteral("subtitle"), mixSubtitle(mr.kind));
                    card.insert(QStringLiteral("eligible"), mr.eligible);
                    card.insert(QStringLiteral("reason"), mr.eligible ? mixReasonText(mr) : QString());
                    card.insert(QStringLiteral("unlockHint"), mr.eligible ? QString() : mixUnlockHintText(mr.eligibility));
                    card.insert(QStringLiteral("tracks"), m.value(QStringLiteral("tracks")).toList());
                    card.insert(QStringLiteral("trackCount"), m.value(QStringLiteral("tracks")).toList().size());
                    card.insert(QStringLiteral("coverUrls"), m.value(QStringLiteral("coverUrls")).toStringList());
                    card.insert(QStringLiteral("accent"), m.value(QStringLiteral("accent")).toString());
                    card.insert(QStringLiteral("seed"), m.value(QStringLiteral("seed")).toULongLong());
                    localizedMixes.append(card);
                }
                result.insert(QStringLiteral("mixes"), localizedMixes);
                m_homeMixes = localizedMixes;
                emit homeMixesChanged();
            } else if (!m_homeMixes.isEmpty()) {
                m_homeMixes.clear();
                emit homeMixesChanged();
            }
            m_homeRecommendations = result;
            emit homeRecommendationsChanged();
            setHomeRecommendationsState(QStringLiteral("ready"));
            if (m_errorIsHomeOwned)
                clearError();
        }
    });

    // Audio signals
    connect(&m_audio, &AudioEngine::listeningProgress, this, [this](qint64 milliseconds) {
        if (m_listeningHistoryId > 0)
            m_listenedMs += milliseconds;
    });
    connect(&m_audio, &AudioEngine::statusChanged, this, [this] {
        if (m_audio.status() == AudioEngine::Status::Playing)
            m_positionSaveTimer.start();
        else {
            m_positionSaveTimer.stop();
            flushListeningTime();
        }
        emit playbackChanged();
        pushMprisStatus();
    });
    connect(&m_audio, &AudioEngine::positionChanged, this, [this] {
        m_lyricsModel.updatePosition(m_audio.positionSeconds());
        emit positionChanged();
    });
    connect(&m_audio, &AudioEngine::durationChanged, this, &Backend::durationChanged);
    connect(&m_audio, &AudioEngine::gaplessTransitioned, this, &Backend::onGaplessTransitioned);
    connect(&m_audio, &AudioEngine::outputDevicesChanged, this, &Backend::outputDevicesChanged);
    connect(&m_audio, &AudioEngine::endOfStream, this, [this] {
        finishListening(true);
        m_consecutiveErrors = 0;
        advanceTrack(true, m_settings.crossfadeSeconds > 0.1);
    });
    connect(&m_audio, &AudioEngine::playbackError, this, [this](const QString &msg) {
        flushListeningTime();
        m_listeningHistoryId = 0;
        m_listenedMs = 0;
        m_savedListenedMs = 0;
        ++m_consecutiveErrors;
        if (m_consecutiveErrors >= qMax(1, static_cast<int>(m_queue.size()))) {
            m_audio.stop();
            setError(tr("Playback stopped: %1").arg(msg));
            emit playbackChanged();
            pushMprisStatus();
            return;
        }
        setError(tr("Playback error: %1").arg(msg));
        advanceTrack(false);
    });

    // Periodically save playback position while playing so restarts resume cleanly.
    m_positionSaveTimer.setInterval(5000);
    connect(&m_positionSaveTimer, &QTimer::timeout, this, [this] {
        flushListeningTime();
        if (hasCurrentTrack() && m_audio.status() == AudioEngine::Status::Playing) {
            m_settings.positionSeconds = m_audio.positionSeconds();
            persistSettings();
        }
    });

    // Debounce continuous slider writes (volume, EQ, crossfade, sensitivity).
    m_settingsSaveTimer.setSingleShot(true);
    m_settingsSaveTimer.setInterval(250);
    connect(&m_settingsSaveTimer, &QTimer::timeout, this, &Backend::persistSettings);

    // Portal picker
    connect(m_picker, &FilePicker::directoryChosen, this, [this](const QString &path) {
        if (m_choosingYoutubeDestination) {
            m_choosingYoutubeDestination = false;
            m_youtubeDestination = path;
            emit youtubeDestinationChanged();
        } else {
            scanFolder(path);
        }
    });
    connect(m_picker, &FilePicker::canceled, this, [this] {
        m_choosingYoutubeDestination = false;
        m_pendingCoverPicker = false;
        m_pendingCoverAlbumTitle.clear();
        m_pendingCoverAlbumArtist.clear();
    });
    connect(m_picker, &FilePicker::fileChosen, this, [this](const QString &purpose, const QString &path) {
        if (purpose == QStringLiteral("import_m3u")) {
            importPlaylistFile(path);
        } else if (purpose == QStringLiteral("export_m3u")) {
            exportPlaylistFile(m_pendingExportPlaylistId, path);
            m_pendingExportPlaylistId = 0;
        } else if (purpose == QStringLiteral("album_cover")) {
            setAlbumCoverFile(m_pendingCoverAlbumTitle, m_pendingCoverAlbumArtist, path);
            m_pendingCoverAlbumTitle.clear();
            m_pendingCoverAlbumArtist.clear();
            m_pendingCoverPicker = false;
        }
    });
    connect(m_picker, &FilePicker::failed, this, [this](const QString &error) {
        m_choosingYoutubeDestination = false;
        m_pendingCoverPicker = false;
        m_pendingCoverAlbumTitle.clear();
        m_pendingCoverAlbumArtist.clear();
        setError(error);
    });

    m_youtubeProcess.setProcessChannelMode(QProcess::SeparateChannels);
#ifdef Q_OS_UNIX
    m_youtubeProcess.setChildProcessModifier([] { ::setsid(); });
#endif
    connect(&m_youtubeProcess, &QProcess::readyReadStandardOutput, this, &Backend::readYoutubeOutput);
    connect(&m_youtubeProcess, &QProcess::readyReadStandardError, this, [this] { readYoutubeErrors(); });
    connect(&m_youtubeProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && m_youtubeImporting) {
            m_youtubeImporting = false;
            setError(tr("Could not start yt-dlp. Check that it is installed."));
            emit youtubeImportChanged();
        }
    });
    connect(&m_youtubeProcess, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus status) {
        readYoutubeOutput();
        readYoutubeErrors(true);
        m_youtubeFailed = exitCode != 0 || status != QProcess::NormalExit;
        if (m_youtubePaths.isEmpty()) {
            m_youtubeImporting = false;
            m_youtubeImportProgress.clear();
            emit youtubeImportChanged();
            if (m_youtubeCanceled)
                setStatus(tr("Import canceled; no tracks were downloaded."));
            else
                setError(tr("Download failed; no tracks were imported. %1")
                             .arg(m_youtubeError.trimmed().section('\n', -1).left(500)));
            return;
        }
        m_youtubeItemIndex = 0;
        m_youtubeItemTotal = 0;
        m_youtubeImportProgress = tr("Indexing downloaded tracks…");
        emit youtubeImportChanged();
        startScanJob(m_youtubeFolder, 0, false, true);
    });

    // Search debounce
    m_searchTimer.setSingleShot(true);
    m_searchTimer.setInterval(140);
    connect(&m_searchTimer, &QTimer::timeout, this, &Backend::executeSearch);

    // Background scan completion
    connect(&m_scanWatcher, &QFutureWatcher<ScanOutcome>::finished, this, [this] {
        const ScanOutcome outcome = m_scanWatcher.result();
        const PendingScan finished = m_activeScan;
        m_scanLocker.reset();

        if (!outcome.ok) {
            setError(outcome.error);
            if (finished.youtubeImport && m_youtubeImporting)
                finishYoutubeScan(outcome, outcome.error);
        } else {
            QString err;
            m_database.reconcileSource(finished.folderPath, outcome.tracks, &err);
            if (!err.isEmpty()) {
                setError(err);
                if (finished.youtubeImport && m_youtubeImporting)
                    finishYoutubeScan(outcome, err);
            } else {
                reloadLibrary();
                if (finished.youtubeImport && m_youtubeImporting)
                    finishYoutubeScan(outcome, {});
                if (!m_pendingOpenFilePath.isEmpty()) {
                    bool found = false;
                    const Track pending = m_database.trackByPath(m_pendingOpenFilePath, &found);
                    if (found) {
                        m_pendingOpenFilePath.clear();
                        playTrack(pending.id);
                    }
                }
                if (finished.announceResult) {
                    setStatus(tr("Indexed %Ln tracks", "", outcome.report.indexed));
                    if (!outcome.report.warnings.isEmpty())
                        setError(tr("%Ln files could not be read", "", static_cast<int>(outcome.report.warnings.size())));
                    else
                        clearError();
                }
            }
        }

        if (m_pendingScans.isEmpty()) {
            m_scanning = false;
            emit busyChanged();
        } else {
            startNextPendingScan();
        }
    });

    // Filesystem watcher incremental updates
    connect(&m_watcher, &LibraryWatcher::sourceChanged, this, [this](qint64 sourceId) {
        bool found = false;
        const LibrarySource src = m_database.sourceById(sourceId, &found);
        if (found)
            startScanJob(src.path, src.id, false);
    });

    // Manual remote artwork lookup progress & completion
    connect(&m_artworkFetcher, &ArtworkFetcher::progressChanged, this, &Backend::artworkProgressChanged);
    connect(&m_artworkFetcher, &ArtworkFetcher::finished, this,
            [this](const ArtworkFetchReport &report, bool wasCanceled) {
                emit busyChanged();
                reloadLibrary();
                const bool fromLaunch = m_launchCheckActive;
                if (wasCanceled) {
                    m_launchCheckActive = false;
                    setStatus(tr("Artwork fetch canceled"));
                } else if (report.downloaded > 0) {
                    setStatus(tr("Fetched %Ln album covers", "", report.downloaded));
                } else if (!fromLaunch) {
                    if (report.considered == 0)
                        setStatus(tr("All albums already have artwork"));
                    else
                        setStatus(tr("No matching covers were found"));
                }
                if (report.failed > 0 && !wasCanceled && !fromLaunch)
                    setError(tr("%Ln artwork lookups failed", "", report.failed));
                if (fromLaunch && !wasCanceled)
                    advanceLaunchEnrichment(3);
            });

    // LRCLIB synced lyrics single-track & batch signals
    connect(&m_lyricsFetcher, &LyricsFetcher::singleStateChanged, this, &Backend::busyChanged);
    connect(&m_lyricsFetcher, &LyricsFetcher::batchProgressChanged, this, &Backend::lyricsProgressChanged);
    connect(&m_lyricsFetcher, &LyricsFetcher::trackLyricsReady, this,
            [this](qint64 trackId, bool found, bool synced) {
                const bool manual = m_manualLyricsRequest;
                m_manualLyricsRequest = false;
                if (hasCurrentTrack() && currentTrackId() == trackId) {
                    if (found) {
                        const LoadedLyrics loaded =
                            LyricsParser::loadForAudioFile(m_queue[m_currentIndex].track.path, m_lyricsFetcher.cacheDir());
                        m_lyricsModel.setLyrics(loaded);
                        m_lyricsModel.updatePosition(positionSeconds());
                        if (manual)
                            setStatus(synced ? tr("Fetched synced lyrics") : tr("Fetched lyrics"));
                    } else if (manual) {
                        setStatus(tr("No lyrics found online for this track"));
                    }
                }
            });
    connect(&m_lyricsFetcher, &LyricsFetcher::batchFinished, this,
            [this](const LyricsFetchReport &report, bool wasCanceled) {
                emit busyChanged();
                loadLyricsForCurrentTrack(false);
                const bool fromLaunch = m_launchCheckActive;
                m_launchCheckActive = false;
                const int foundTotal = report.syncedFound + report.plainFound;
                if (wasCanceled) {
                    setStatus(tr("Lyrics fetch canceled"));
                } else if (foundTotal > 0) {
                    setStatus(tr("Fetched lyrics for %Ln tracks", "", foundTotal));
                } else if (!fromLaunch) {
                    if (report.considered == 0)
                        setStatus(tr("All tracks already have cached or local lyrics"));
                    else
                        setStatus(tr("No matching lyrics were found online"));
                }
            });

    // Unknown-album metadata matcher signals
    connect(&m_metadataMatcher, &MetadataMatcher::progressChanged, this, &Backend::metadataProgressChanged);
    connect(&m_metadataMatcher, &MetadataMatcher::finished, this,
            [this](const MetadataMatchReport &report, bool wasCanceled) {
                emit busyChanged();
                // Refresh queue track snapshots in a single query instead of N per-track queries.
                const StoredQueue refreshed = m_database.loadQueue();
                QHash<qint64, Track> freshById;
                freshById.reserve(refreshed.items.size());
                for (const QueueItem &qi : refreshed.items)
                    freshById.insert(qi.track.id, qi.track);
                for (QueueItem &item : m_queue) {
                    const auto it = freshById.constFind(item.track.id);
                    if (it != freshById.constEnd())
                        item.track = it.value();
                }
                m_queueModel.setItems(m_queue);
                reloadLibrary();
                if (m_pendingMatchedInspectId > 0) {
                    inspectTrack(m_pendingMatchedInspectId);
                    m_pendingMatchedInspectId = 0;
                }
                emit playbackChanged();
                pushMprisMetadata();

                const bool fromLaunch = m_launchCheckActive;
                if (wasCanceled) {
                    m_launchCheckActive = false;
                    setStatus(tr("Metadata matching canceled"));
                } else if (report.matched > 0) {
                    setStatus(tr("Linked album metadata for %Ln tracks", "", report.matched));
                } else if (!fromLaunch) {
                    if (report.considered == 0)
                        setStatus(tr("All tracks already have album metadata"));
                    else
                        setStatus(tr("No matching album metadata was found"));
                }
                if (fromLaunch && !wasCanceled)
                    advanceLaunchEnrichment(2);
            });

    // Restore persisted queue and settings (always starts stopped, preserving resume position).
    const StoredQueue stored = m_database.loadQueue();
    m_queue = stored.items;
    m_settings = stored.settings;
    if (m_settings.eqBands.size() != 10)
        m_settings.eqBands = QVector<double>(10, 0.0);
    m_resumePositionSeconds = m_settings.positionSeconds;
    m_currentIndex = -1;
    if (m_settings.currentQueueItemId > 0) {
        for (int i = 0; i < m_queue.size(); ++i) {
            if (m_queue[i].id == m_settings.currentQueueItemId) {
                m_currentIndex = i;
                break;
            }
        }
    }
    m_queueModel.setItems(m_queue);
    applyAllAudioSettings();

    reloadLibrary();

    // Defer non-critical post-frame startup work so the window paints immediately.
    if (hasCurrentTrack()) {
        QTimer::singleShot(0, this, [this] { loadLyricsForCurrentTrack(false); });
    }

    // On first launch with the default data directory, seamlessly import any
    // previously configured music folder from the legacy Tauri database.
    if (dataDir.isEmpty() && m_sourcesModel.rowCount() == 0) {
        const QString legacyDb = QDir::homePath() + QStringLiteral("/.local/share/org.omelody/omelody.sqlite3");
        const QStringList legacyPaths = m_database.readLegacySourcePaths(legacyDb);
        for (const QString &path : legacyPaths)
            startScanJob(path, 0, true);
    }

    if (enableMpris) {
        QTimer::singleShot(0, this, [this] {
            m_mpris.registerOnSessionBus();
            pushMprisStatus();
            pushMprisMetadata();
            pushMprisSettings();
        });
    }

    // Idle pre-warm GStreamer playbin to READY after first frame so first Play starts immediately.
    if (!m_useFakeAudio) {
        QTimer::singleShot(150, this, [this] { m_audio.prewarm(); });
    }

    // One-time background upgrade from legacy RGB-averaged artwork accents to vibrant hue-clustered accents.
    const QString accentMarker = m_artworkCache.directory() + QStringLiteral("/.accents_v2");
    if (!m_useFakeAudio && m_totalTrackCount > 0 && !QFileInfo::exists(accentMarker)) {
        QTimer::singleShot(450, this, [this, accentMarker] {
            const QSet<QString> artPaths = m_database.referencedArtworkPaths();
            if (artPaths.isEmpty()) {
                QDir().mkpath(m_artworkCache.directory());
                QFile f(accentMarker);
                if (f.open(QIODevice::WriteOnly))
                    f.close();
                return;
            }
            connect(&m_accentsWatcher, &QFutureWatcher<QHash<QString, QString>>::finished, this,
                    [this, accentMarker] {
                        const QHash<QString, QString> updated = m_accentsWatcher.result();
                        if (!updated.isEmpty()) {
                            m_database.updateArtworkAccents(updated);
                            for (QueueItem &qi : m_queue) {
                                const auto it = updated.constFind(qi.track.artworkPath);
                                if (it != updated.constEnd())
                                    qi.track.artworkAccent = it.value();
                            }
                            m_queueModel.setItems(m_queue);
                            reloadLibrary();
                            emit playbackChanged();
                        }
                        QDir().mkpath(m_artworkCache.directory());
                        QFile f(accentMarker);
                        if (f.open(QIODevice::WriteOnly))
                            f.close();
                    });
            m_accentsWatcher.setFuture(QtConcurrent::run([paths = artPaths]() {
                QHash<QString, QString> out;
                for (const QString &p : paths) {
                    const QImage img(p);
                    const QString accent = ArtworkCache::computeAccent(img);
                    if (!accent.isEmpty())
                        out.insert(p, accent);
                }
                return out;
            }));
        });
    }

    // Opt-in automatic non-blocking background check on launch for missing album
    // metadata, missing covers, and missing synced lyrics.
    if (!m_useFakeAudio && m_settings.autoFetchMissingOnLaunch && m_totalTrackCount > 0) {
        QTimer::singleShot(1200, this, &Backend::checkMissingDataOnLaunch);
    }
}

Backend::~Backend() {
    disconnect(&m_albumGroupingSuggestionsWatcher, nullptr, this, nullptr);
    disconnect(&m_albumGroupingApprovalWatcher, nullptr, this, nullptr);
    m_albumGroupingSuggestionsWatcher.waitForFinished();
    m_albumGroupingApprovalWatcher.waitForFinished();
    if (m_duplicateVerifyCancel)
        m_duplicateVerifyCancel->store(true);
    disconnect(&m_duplicateReviewWatcher, nullptr, this, nullptr);
    disconnect(&m_duplicateVerifyWatcher, nullptr, this, nullptr);
    m_duplicateReviewWatcher.waitForFinished();
    m_duplicateVerifyWatcher.waitForFinished();
    disconnect(&m_homeRecommendationsWatcher, nullptr, this, nullptr);
    m_homeRecommendationsWatcher.waitForFinished();
    flushListeningTime();
    if (m_youtubeProcess.state() != QProcess::NotRunning) {
        m_youtubeProcess.disconnect(this);
#ifdef Q_OS_UNIX
        const qint64 pid = m_youtubeProcess.processId();
        if (pid > 0)
            ::kill(-static_cast<pid_t>(pid), SIGKILL);
#endif
        m_youtubeProcess.kill();
        m_youtubeProcess.waitForFinished();
    }
    m_positionSaveTimer.stop();
    const bool hadPendingSettings = m_settingsSaveTimer.isActive();
    m_settingsSaveTimer.stop();
    if (hasCurrentTrack() && m_audio.status() != AudioEngine::Status::Stopped) {
        m_settings.positionSeconds = m_audio.positionSeconds();
        persistSettings();
    } else if (hadPendingSettings) {
        persistSettings();
    }
    disconnect(&m_accentsWatcher, nullptr, this, nullptr);
    if (m_accentsWatcher.isRunning())
        m_accentsWatcher.waitForFinished();
    disconnect(&m_scanWatcher, nullptr, this, nullptr);
    if (m_scanWatcher.isRunning())
        m_scanWatcher.waitForFinished();
}

double Backend::positionSeconds() const {
    if (m_audio.status() == AudioEngine::Status::Stopped && hasCurrentTrack())
        return m_resumePositionSeconds;
    return m_audio.positionSeconds();
}

bool Backend::currentIsLossless() const {
    if (!hasCurrentTrack())
        return false;
    const QString c = m_queue[m_currentIndex].track.codec.trimmed().toUpper();
    return c == QStringLiteral("FLAC") || c == QStringLiteral("ALAC") || c == QStringLiteral("WAV")
           || c == QStringLiteral("AIFF") || c == QStringLiteral("APE");
}

QString Backend::currentAudioBadge() const {
    if (!hasCurrentTrack())
        return {};
    const Track &t = m_queue[m_currentIndex].track;
    QString codec = t.codec.trimmed().toUpper();
    if (codec.isEmpty())
        codec = QFileInfo(t.path).suffix().toUpper();
    if (codec.isEmpty())
        return {};

    QStringList parts;
    parts << codec;
    if (currentIsLossless()) {
        if (t.sampleRate > 0) {
            const double khz = static_cast<double>(t.sampleRate) / 1000.0;
            const QString rate = (t.sampleRate % 1000 == 0)
                                     ? QString::number(t.sampleRate / 1000) + QStringLiteral(" kHz")
                                     : QString::number(khz, 'f', 1) + QStringLiteral(" kHz");
            parts << rate;
        } else if (t.bitrate > 0) {
            parts << QString::number(t.bitrate) + QStringLiteral(" kbps");
        }
    } else if (t.bitrate > 0) {
        parts << QString::number(t.bitrate) + QStringLiteral(" kbps");
    } else if (t.sampleRate > 0) {
        const double khz = static_cast<double>(t.sampleRate) / 1000.0;
        parts << QString::number(khz, 'f', 1) + QStringLiteral(" kHz");
    }
    return parts.join(QStringLiteral(" · "));
}

double Backend::durationSeconds() const {
    const double d = m_audio.durationSeconds();
    if (d > 0.0)
        return d;
    if (hasCurrentTrack() && m_queue[m_currentIndex].track.durationSeconds > 0)
        return static_cast<double>(m_queue[m_currentIndex].track.durationSeconds);
    return 0.0;
}

QStringList Backend::eqPresetNames() const {
    QStringList names;
    for (const auto &p : kEqPresets)
        names << QString::fromLatin1(p.name);
    names << QStringLiteral("Custom");
    return names;
}

QVariantList Backend::eqBands() const {
    QVariantList list;
    list.reserve(10);
    for (int i = 0; i < 10; ++i)
        list << (i < m_settings.eqBands.size() ? m_settings.eqBands[i] : 0.0);
    return list;
}

QVariantList Backend::outputDevices() const {
    QVariantList list;
    for (const OutputDevice &dev : m_audio.outputDevices()) {
        QVariantMap map;
        map.insert(QStringLiteral("id"), dev.id);
        map.insert(QStringLiteral("name"), dev.name);
        list << map;
    }
    return list;
}

int Backend::outputDeviceIndex() const {
    const QVector<OutputDevice> devs = m_audio.outputDevices();
    for (int i = 0; i < devs.size(); ++i) {
        if (devs[i].id == m_settings.outputDevice)
            return i;
    }
    return 0;
}

void Backend::applyAllAudioSettings() {
    m_audio.setVolume(m_settings.volume);
    m_audio.setMuted(m_settings.muted);
    m_audio.setGapless(m_settings.gapless);
    m_audio.setCrossfadeSeconds(m_settings.gapless ? 0.0 : m_settings.crossfadeSeconds);
    m_audio.setReplayGain(m_settings.replayGainMode, m_settings.replayGainPreamp);
    m_audio.setEqualizer(m_settings.eqEnabled, m_settings.eqBands);
    m_audio.setOutputDevice(m_settings.outputDevice);
}

QString Backend::currentArtworkUrl() const {
    if (!hasCurrentTrack())
        return {};
    const QString &path = m_queue[m_currentIndex].track.artworkPath;
    return path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString();
}

QVariantMap Backend::mprisMetadata() const {
    QVariantMap meta;
    if (!hasCurrentTrack())
        return meta;
    const Track &track = m_queue[m_currentIndex].track;
    meta.insert(QStringLiteral("mpris:trackid"),
                QVariant::fromValue(QDBusObjectPath(QStringLiteral("/org/omelody/track/%1").arg(track.id))));
    meta.insert(QStringLiteral("xesam:title"), track.title);
    meta.insert(QStringLiteral("xesam:artist"),
                QStringList{track.artist.isEmpty() ? tr("Unknown artist") : track.artist});
    meta.insert(QStringLiteral("xesam:album"), track.album.isEmpty() ? tr("Unknown album") : track.album);
    if (track.durationSeconds > 0)
        meta.insert(QStringLiteral("mpris:length"), static_cast<qlonglong>(track.durationSeconds) * 1000000LL);
    if (!track.artworkPath.isEmpty())
        meta.insert(QStringLiteral("mpris:artUrl"), QUrl::fromLocalFile(track.artworkPath).toString());
    meta.insert(QStringLiteral("omelody:favorite"), currentTrackFavorite());
    meta.insert(QStringLiteral("omelody:inLibrary"), currentTrackInLibrary());
    return meta;
}

QVariantMap Backend::controlStatus() const {
    return {
        {QStringLiteral("status"), playbackStatus()},
        {QStringLiteral("playing"), playing()},
        {QStringLiteral("title"), currentTitle()},
        {QStringLiteral("artist"), currentArtist()},
        {QStringLiteral("album"), currentAlbum()},
        {QStringLiteral("artworkUrl"), currentArtworkUrl()},
        {QStringLiteral("favorite"), currentTrackFavorite()},
        {QStringLiteral("inLibrary"), currentTrackInLibrary()},
        {QStringLiteral("position"), positionSeconds()},
        {QStringLiteral("duration"), durationSeconds()},
        {QStringLiteral("volume"), volume()},
        {QStringLiteral("muted"), muted()},
        {QStringLiteral("shuffle"), shuffle()},
        {QStringLiteral("repeat"), repeatMode()},
        {QStringLiteral("codec"), currentCodec()},
        {QStringLiteral("audioBadge"), currentAudioBadge()},
        {QStringLiteral("trackCount"), totalTrackCount()},
    };
}

bool Backend::openExternalPath(const QString &rawPath) {
    QString path = rawPath.trimmed();
    if (path.isEmpty())
        return false;
    if (path.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive))
        path = QUrl(path).toLocalFile();
    if (path.isEmpty())
        return false;

    const QFileInfo info(path);
    if (!info.exists())
        return false;

    const QString canonical = info.canonicalFilePath();
    if (canonical.isEmpty())
        return false;
    const QFileInfo canonInfo(canonical);

    if (canonInfo.isDir()) {
        scanFolder(canonical);
        return true;
    }

    if (!canonInfo.isFile())
        return false;

    const QString ext = canonInfo.suffix().toLower();
    if (ext == QStringLiteral("m3u") || ext == QStringLiteral("m3u8")) {
        importPlaylistFile(canonical);
        return true;
    }

    if (!LibraryScanner::isSupportedExtension(canonical))
        return false;

    bool found = false;
    const Track existing = m_database.trackByPath(canonical, &found);
    if (found) {
        playTrack(existing.id);
        return true;
    }

    m_pendingOpenFilePath = canonical;
    scanFolder(canonInfo.absolutePath());
    return true;
}

QVariantMap Backend::albumArtistGroupingPreview(const QVariantList &trackIds) const {
    QVariantList rows;
    QSet<qint64> seen;
    if (trackIds.isEmpty() || trackIds.size() > 500)
        return {{QStringLiteral("error"), tr("Select between 1 and 500 tracks.")}};
    for (const QVariant &value : trackIds) {
        bool ok = false;
        const qint64 id = value.toLongLong(&ok);
        // Reject fractional, malformed, duplicate and unsafe JavaScript IDs.
        bool numberOk = false;
        const double number = value.toDouble(&numberOk);
        if (!ok || !numberOk || id <= 0 || number != static_cast<double>(id) ||
            number > 9007199254740991.0 || seen.contains(id))
            return {{QStringLiteral("error"), tr("The selection contains invalid or duplicate tracks.")}};
        seen.insert(id);
        bool found = false;
        const Track track = m_database.trackById(id, &found);
        if (!found)
            return {{QStringLiteral("error"), tr("A selected track is no longer in the library.")}};
        rows.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("title"), track.title},
                                {QStringLiteral("album"), track.album}, {QStringLiteral("artist"), track.artist},
                                {QStringLiteral("albumArtist"), track.albumArtist},
                                {QStringLiteral("path"), track.path}, {QStringLiteral("year"), track.year},
                                {QStringLiteral("discNumber"), track.discNumber}, {QStringLiteral("trackNumber"), track.trackNumber},
                                {QStringLiteral("override"), m_database.albumArtistOverride(id)}});
    }
    return {{QStringLiteral("tracks"), rows}};
}

void Backend::findAlbumGroupingSuggestions() {
    if (m_albumGroupingSuggestionsWatcher.isRunning())
        return;
    const QString path = m_database.path();
    if (path.isEmpty()) {
        m_albumGroupingSuggestionsState = QStringLiteral("error");
        setError(tr("Could not find album grouping suggestions: %1").arg(tr("No database connection")));
        emit albumGroupingSuggestionsChanged();
        return;
    }
    m_albumGroupingSuggestions.clear();
    m_albumGroupingSuggestionsState = QStringLiteral("loading");
    m_albumGroupingSuggestionsJobGeneration = m_albumGroupingSuggestionsGeneration;
    emit albumGroupingSuggestionsChanged();
    m_albumGroupingSuggestionsWatcher.setFuture(QtConcurrent::run([path] {
        Database database;
        QString error;
        if (!database.openReadOnly(path, &error) || !database.beginReadSnapshot(&error))
            return QVariantMap{{QStringLiteral("error"), error}};
        const auto suggestions = database.albumGroupingSuggestions(100, &error);
        if (!error.isEmpty())
            return QVariantMap{{QStringLiteral("error"), error}};
        QVariantList results;
        for (const AlbumGroupingSuggestion &suggestion : suggestions) {
            QVariantList ids;
            QVariantList baselineIds;
            for (qint64 id : suggestion.trackIds) ids.append(id);
            for (qint64 id : suggestion.baselineTrackIds) baselineIds.append(id);
            results.append(QVariantMap{
                {QStringLiteral("album"), suggestion.album},
                {QStringLiteral("artist"), suggestion.artist},
                {QStringLiteral("trackIds"), ids},
                {QStringLiteral("baselineTrackIds"), baselineIds},
                {QStringLiteral("baselineCount"), suggestion.baselineCount},
                {QStringLiteral("collaborationCount"), suggestion.collaborationCount},
                {QStringLiteral("fingerprint"), suggestion.snapshotFingerprint},
            });
        }
        return QVariantMap{{QStringLiteral("suggestions"), results}};
    }));
}

QVariantMap Backend::albumGroupingSuggestionPreview(int index) const {
    if (m_albumGroupingSuggestionsState != QStringLiteral("ready")
        || index < 0 || index >= m_albumGroupingSuggestions.size())
        return {{QStringLiteral("error"), tr("This suggestion is no longer current. Check again.")}};
    const QVariantMap suggestion = m_albumGroupingSuggestions.at(index).toMap();
    const QVariantMap proposed = albumArtistGroupingPreview(suggestion.value(QStringLiteral("trackIds")).toList());
    if (proposed.contains(QStringLiteral("error")))
        return proposed;
    const QVariantMap destination = albumArtistGroupingPreview(suggestion.value(QStringLiteral("baselineTrackIds")).toList());
    if (destination.contains(QStringLiteral("error")))
        return destination;
    return {{QStringLiteral("album"), suggestion.value(QStringLiteral("album"))},
            {QStringLiteral("artist"), suggestion.value(QStringLiteral("artist"))},
            {QStringLiteral("ids"), suggestion.value(QStringLiteral("trackIds"))},
            {QStringLiteral("rows"), proposed.value(QStringLiteral("tracks"))},
            {QStringLiteral("destinationRows"), destination.value(QStringLiteral("tracks"))}};
}

bool Backend::approveAlbumGroupingSuggestion(int index) {
    if (m_albumGroupingApprovalWatcher.isRunning())
        return false;
    if (m_scanning || !m_pendingScans.isEmpty() || m_youtubeImporting) {
        setError(tr("Wait for the current library import or scan to finish before changing grouping."));
        m_errorIsGroupingOwned = true;
        return false;
    }
    if (m_artworkFetcher.running() || m_metadataMatcher.running() || m_pendingCoverPicker) {
        setError(tr("Wait for artwork fetching, metadata matching, or the cover picker to finish before changing grouping."));
        m_errorIsGroupingOwned = true;
        return false;
    }
    if (m_albumGroupingSuggestionsState != QStringLiteral("ready")
        || index < 0 || index >= m_albumGroupingSuggestions.size()) {
        setError(tr("This suggestion is no longer current. Check again."));
        m_errorIsGroupingOwned = true;
        return false;
    }
    const QVariantMap stored = m_albumGroupingSuggestions.at(index).toMap();
    AlbumGroupingSuggestion suggestion;
    suggestion.album = stored.value(QStringLiteral("album")).toString();
    suggestion.artist = stored.value(QStringLiteral("artist")).toString();
    suggestion.baselineCount = stored.value(QStringLiteral("baselineCount")).toInt();
    suggestion.collaborationCount = stored.value(QStringLiteral("collaborationCount")).toInt();
    suggestion.snapshotFingerprint = stored.value(QStringLiteral("fingerprint")).toByteArray();
    for (const QVariant &id : stored.value(QStringLiteral("trackIds")).toList())
        suggestion.trackIds.append(id.toLongLong());
    for (const QVariant &id : stored.value(QStringLiteral("baselineTrackIds")).toList())
        suggestion.baselineTrackIds.append(id.toLongLong());
    const QString path = m_database.path();
    m_albumGroupingApprovalState = QStringLiteral("running");
    emit albumGroupingApprovalChanged();
    m_albumGroupingApprovalWatcher.setFuture(QtConcurrent::run([path, suggestion] {
        Database database;
        QString error;
        if (!database.openExistingWritable(path, &error)
            || !database.applyAlbumGroupingSuggestion(suggestion, &error))
            return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
        return QVariantMap{{QStringLiteral("ok"), true}};
    }));
    return true;
}

bool Backend::setAlbumArtistGrouping(const QVariantList &trackIds, const QString &artist, bool restore) {
    const auto groupingError = [this](const QString &message) {
        setError(message);
        m_errorIsGroupingOwned = true;
        return false;
    };
    if (m_albumGroupingApprovalState == QStringLiteral("running"))
        return groupingError(tr("Wait for the album grouping change to finish."));
    if (m_artworkFetcher.running() || m_metadataMatcher.running() || m_pendingCoverPicker) {
        return groupingError(tr("Wait for artwork fetching, metadata matching, or the cover picker to finish before changing grouping."));
    }
    const QVariantMap preview = albumArtistGroupingPreview(trackIds);
    if (preview.contains(QStringLiteral("error")))
        return groupingError(preview.value(QStringLiteral("error")).toString());
    if (!restore && artist.trimmed().isEmpty()) {
        return groupingError(tr("Enter a grouping album artist."));
    }
    QVector<qint64> ids;
    for (const QVariant &value : trackIds)
        ids.append(value.toLongLong());
    QString error;
    if (!m_database.setAlbumArtistOverride(ids, restore ? QString() : artist.trimmed(), &error))
        return groupingError(error);
    if (!m_selectedAlbumTitle.isEmpty() && m_database.albumTracks(m_selectedAlbumTitle, m_selectedAlbumArtist).isEmpty())
        closeAlbum();
    if (!m_selectedArtistName.isEmpty() && m_database.artistTracks(m_selectedArtistName).isEmpty()
        && m_database.artistAlbums(m_selectedArtistName).isEmpty())
        closeArtist();
    reloadLibrary();
    if (m_errorIsGroupingOwned)
        clearError();
    setStatus(tr("Album grouping updated."));
    return true;
}

void Backend::reloadLibrary() {
    m_favoriteIds = m_database.favoriteTrackIds();
    m_tracksModel.setFavoriteIds(m_favoriteIds, false);
    m_detailTracksModel.setFavoriteIds(m_favoriteIds);
    m_playlistTracksModel.setFavoriteIds(m_favoriteIds);
    m_searchTracksModel.setFavoriteIds(m_favoriteIds);
    m_favoritesModel.setFavoriteIds(m_favoriteIds, false);

    m_hiddenIds = m_database.excludedTrackIds();
    m_tracksModel.setHiddenIds(m_hiddenIds, false);
    m_detailTracksModel.setHiddenIds(m_hiddenIds);
    m_playlistTracksModel.setHiddenIds(m_hiddenIds);
    m_searchTracksModel.setHiddenIds(m_hiddenIds);
    m_favoritesModel.setHiddenIds(m_hiddenIds, false);

    // Avoid duplicate full-table scan: reuse allTracks() directly when showing unfiltered "all".
    if (m_smartFilter == QStringLiteral("all") && m_activeSourceId == 0) {
        QVector<Track> full = m_database.allTracks(m_trackSortBy, m_trackSortAscending);
        m_totalTrackCount = static_cast<int>(full.size());
        m_tracksModel.setTracks(std::move(full));
    } else {
        m_totalTrackCount = m_database.trackCount();
        reloadTracksModel();
    }

    m_favoritesModel.setTracks(m_database.favoriteTracks(m_trackSortBy, m_trackSortAscending));
    m_albumsModel.setAlbums(m_database.albums());
    m_artistsModel.setArtists(m_database.artists());

    const QVector<LibrarySource> srcList = m_database.sources();
    m_sourcesModel.setSources(srcList);
    m_watcher.setSources(srcList);

    reloadPlaylistsOnly();

    if (!m_selectedAlbumTitle.isEmpty()) {
        const QVector<Track> tracks = m_database.albumTracks(m_selectedAlbumTitle, m_selectedAlbumArtist);
        m_detailTracksModel.setTracks(tracks);
        if (!tracks.isEmpty()) {
            m_selectedAlbumArtworkUrl =
                tracks.first().artworkPath.isEmpty() ? QString() : QUrl::fromLocalFile(tracks.first().artworkPath).toString();
            m_selectedAlbumAccent = tracks.first().artworkAccent;
            emit detailChanged();
        }
    } else if (!m_selectedArtistName.isEmpty()) {
        m_artistAlbumsModel.setAlbums(m_database.artistAlbums(m_selectedArtistName));
        m_detailTracksModel.setTracks(m_database.artistTracks(m_selectedArtistName));
    }

    if (searchActive())
        executeSearch();

    reloadHiddenTracks();
    emit libraryChanged();
}

void Backend::reloadHiddenTracks() {
    const QVector<ExcludedTrack> excluded = m_database.excludedTracks();
    QVariantList rows;
    rows.reserve(excluded.size());
    for (const ExcludedTrack &entry : excluded) {
        rows.append(QVariantMap{
            {QStringLiteral("trackId"), entry.track.id},
            {QStringLiteral("title"), entry.track.title},
            {QStringLiteral("artist"), entry.track.artist},
            {QStringLiteral("album"), entry.track.album},
            {QStringLiteral("path"), entry.track.path},
            {QStringLiteral("excludedAt"), entry.excludedAt},
            {QStringLiteral("hasSource"), entry.hasSource},
            {QStringLiteral("fileAvailable"), entry.fileAvailable},
            {QStringLiteral("restorable"), entry.restorable()},
            {QStringLiteral("status"), entry.availabilityStatus()},
        });
    }
    m_hiddenTracks = std::move(rows);
    emit hiddenTracksChanged();
}

QString Backend::exclusionsBusyReason() const {
    if (m_youtubeImporting || m_youtubeProcess.state() != QProcess::NotRunning)
        return tr("Wait for the current import to finish before hiding or restoring tracks.");
    if (m_scanning || !m_pendingScans.isEmpty() || m_scanWatcher.isRunning() || m_watcher.hasPendingChanges())
        return tr("Wait for the current library scan to finish before hiding or restoring tracks.");
    if (m_albumGroupingApprovalState == QStringLiteral("running"))
        return tr("Wait for the album grouping change to finish.");
    return {};
}

bool Backend::exclusionsBusy() const {
    return !exclusionsBusyReason().isEmpty();
}

QVariantMap Backend::hideTrackPreview(qint64 trackId) const {
    bool found = false;
    const Track track = m_database.trackById(trackId, &found);
    if (!found)
        return {{QStringLiteral("error"), tr("Track not found.")}};
    const QString busyReason = exclusionsBusyReason();
    bool inQueue = false;
    for (const QueueItem &item : m_queue) {
        if (item.track.id == trackId) {
            inQueue = true;
            break;
        }
    }
    return {
        {QStringLiteral("trackId"), track.id},
        {QStringLiteral("title"), track.title},
        {QStringLiteral("artist"), track.artist},
        {QStringLiteral("album"), track.album},
        {QStringLiteral("path"), track.path},
        {QStringLiteral("hidden"), m_hiddenIds.contains(track.id)},
        {QStringLiteral("inFavorites"), m_favoriteIds.contains(track.id)},
        {QStringLiteral("inQueue"), inQueue},
        {QStringLiteral("busy"), !busyReason.isEmpty()},
        {QStringLiteral("busyReason"), busyReason},
    };
}

QVariantMap Backend::hideTracksPreview(const QVariantList &trackIds) const {
    if (trackIds.isEmpty() || trackIds.size() > 500)
        return {{QStringLiteral("error"), tr("Select between 1 and 500 tracks.")}};
    QSet<qint64> seen;
    QSet<qint64> queueIds;
    for (const QueueItem &item : m_queue)
        queueIds.insert(item.track.id);
    QVariantList rows;
    rows.reserve(trackIds.size());
    int alreadyHiddenCount = 0;
    for (const QVariant &value : trackIds) {
        bool ok = false;
        const qint64 id = value.toLongLong(&ok);
        bool numberOk = false;
        const double number = value.toDouble(&numberOk);
        if (!ok || !numberOk || id <= 0 || number != static_cast<double>(id)
            || number > 9007199254740991.0 || seen.contains(id))
            return {{QStringLiteral("error"), tr("The selection contains invalid or duplicate tracks.")}};
        seen.insert(id);
        bool found = false;
        const Track track = m_database.trackById(id, &found);
        if (!found)
            return {{QStringLiteral("error"), tr("A selected track is no longer in the library.")}};
        const bool isHidden = m_hiddenIds.contains(track.id);
        if (isHidden)
            ++alreadyHiddenCount;
        rows.append(QVariantMap{
            {QStringLiteral("trackId"), track.id},
            {QStringLiteral("title"), track.title},
            {QStringLiteral("artist"), track.artist},
            {QStringLiteral("album"), track.album},
            {QStringLiteral("path"), track.path},
            {QStringLiteral("hidden"), isHidden},
            {QStringLiteral("inFavorites"), m_favoriteIds.contains(track.id)},
            {QStringLiteral("inQueue"), queueIds.contains(track.id)},
        });
    }
    const QString busyReason = exclusionsBusyReason();
    return {
        {QStringLiteral("tracks"), rows},
        {QStringLiteral("alreadyHiddenCount"), alreadyHiddenCount},
        {QStringLiteral("busy"), !busyReason.isEmpty()},
        {QStringLiteral("busyReason"), busyReason},
    };
}

bool Backend::hideTrackFromLibrary(qint64 trackId) {
    const QString busyReason = exclusionsBusyReason();
    if (!busyReason.isEmpty()) {
        setError(busyReason);
        return false;
    }
    QString err;
    if (!m_database.excludeTrack(trackId, &err)) {
        setError(err);
        return false;
    }
    if (!m_selectedAlbumTitle.isEmpty() && m_database.albumTracks(m_selectedAlbumTitle, m_selectedAlbumArtist).isEmpty())
        closeAlbum();
    if (!m_selectedArtistName.isEmpty() && m_database.artistTracks(m_selectedArtistName).isEmpty()
        && m_database.artistAlbums(m_selectedArtistName).isEmpty())
        closeArtist();
    // Preserve in-memory queue and active playback; reloadLibrary() refreshes
    // library views, hidden-state indicators, and invalidates Home/grouping snapshots.
    reloadLibrary();
    clearError();
    setStatus(tr("Track hidden from library."));
    return true;
}

bool Backend::hideTracksFromLibrary(const QVariantList &trackIds) {
    const QString busyReason = exclusionsBusyReason();
    if (!busyReason.isEmpty()) {
        setError(busyReason);
        return false;
    }
    if (trackIds.isEmpty() || trackIds.size() > 500) {
        setError(tr("Select between 1 and 500 tracks."));
        return false;
    }
    QVector<qint64> ids;
    ids.reserve(trackIds.size());
    QSet<qint64> seen;
    for (const QVariant &value : trackIds) {
        bool ok = false;
        const qint64 id = value.toLongLong(&ok);
        bool numberOk = false;
        const double number = value.toDouble(&numberOk);
        if (!ok || !numberOk || id <= 0 || number != static_cast<double>(id)
            || number > 9007199254740991.0 || seen.contains(id)) {
            setError(tr("The selection contains invalid or duplicate tracks."));
            return false;
        }
        seen.insert(id);
        ids.append(id);
    }
    QString err;
    if (!m_database.excludeTracks(ids, &err)) {
        setError(err);
        return false;
    }
    if (!m_selectedAlbumTitle.isEmpty() && m_database.albumTracks(m_selectedAlbumTitle, m_selectedAlbumArtist).isEmpty())
        closeAlbum();
    if (!m_selectedArtistName.isEmpty() && m_database.artistTracks(m_selectedArtistName).isEmpty()
        && m_database.artistAlbums(m_selectedArtistName).isEmpty())
        closeArtist();
    reloadLibrary();
    clearError();
    setStatus(tr("Hidden %Ln tracks from library.", "", static_cast<int>(ids.size())));
    return true;
}

QVariantMap Backend::removeTracksFromLibrary(const QVariantList &trackIds, bool moveToTrash) {
    QVariantMap report;
    report.insert(QStringLiteral("ok"), false);
    report.insert(QStringLiteral("succeededCount"), 0);
    report.insert(QStringLiteral("failedCount"), 0);
    report.insert(QStringLiteral("movedToTrash"), moveToTrash);
    report.insert(QStringLiteral("failures"), QVariantList{});

    const QString busyReason = exclusionsBusyReason();
    if (!busyReason.isEmpty()) {
        setError(busyReason);
        report.insert(QStringLiteral("error"), busyReason);
        return report;
    }
    if (trackIds.isEmpty() || trackIds.size() > 500) {
        const QString msg = tr("Select between 1 and 500 tracks.");
        setError(msg);
        report.insert(QStringLiteral("error"), msg);
        return report;
    }
    QVector<qint64> ids;
    ids.reserve(trackIds.size());
    QSet<qint64> seen;
    for (const QVariant &value : trackIds) {
        bool ok = false;
        const qint64 id = value.toLongLong(&ok);
        bool numberOk = false;
        const double number = value.toDouble(&numberOk);
        if (!ok || !numberOk || id <= 0 || number != static_cast<double>(id)
            || number > 9007199254740991.0 || seen.contains(id)) {
            const QString msg = tr("The selection contains invalid or duplicate tracks.");
            setError(msg);
            report.insert(QStringLiteral("error"), msg);
            return report;
        }
        seen.insert(id);
        ids.append(id);
    }

    if (!moveToTrash) {
        QString err;
        if (!m_database.excludeTracks(ids, &err)) {
            setError(err);
            report.insert(QStringLiteral("error"), err);
            return report;
        }
        if (!m_selectedAlbumTitle.isEmpty() && m_database.albumTracks(m_selectedAlbumTitle, m_selectedAlbumArtist).isEmpty())
            closeAlbum();
        if (!m_selectedArtistName.isEmpty() && m_database.artistTracks(m_selectedArtistName).isEmpty()
            && m_database.artistAlbums(m_selectedArtistName).isEmpty())
            closeArtist();
        reloadLibrary();
        clearError();
        setStatus(ids.size() == 1 ? tr("Track hidden from library.")
                                  : tr("Hidden %Ln tracks from library.", "", static_cast<int>(ids.size())));
        report.insert(QStringLiteral("ok"), true);
        report.insert(QStringLiteral("succeededCount"), static_cast<int>(ids.size()));
        return report;
    }

    // Opt-in reversible Desktop Trash flow: never permanently delete, never
    // follow symlinks, and never silently hide a track whose Trash move failed.
    QVector<qint64> succeededIds;
    QVariantList failures;
    for (qint64 id : ids) {
        bool found = false;
        const Track track = m_database.trackById(id, &found);
        if (!found) {
            failures.append(QVariantMap{
                {QStringLiteral("trackId"), id},
                {QStringLiteral("title"), QString()},
                {QStringLiteral("path"), QString()},
                {QStringLiteral("error"), tr("Track not found.")},
            });
            continue;
        }
        const QFileInfo fi(track.path);
        if (fi.isSymLink()) {
            failures.append(QVariantMap{
                {QStringLiteral("trackId"), track.id},
                {QStringLiteral("title"), track.title},
                {QStringLiteral("path"), track.path},
                {QStringLiteral("error"), tr("Refused to move a symbolic link to Trash.")},
            });
            continue;
        }
        if (!fi.exists()) {
            failures.append(QVariantMap{
                {QStringLiteral("trackId"), track.id},
                {QStringLiteral("title"), track.title},
                {QStringLiteral("path"), track.path},
                {QStringLiteral("error"), tr("Audio file is missing.")},
            });
            continue;
        }
        if (!fi.isFile() || fi.canonicalFilePath() != track.path) {
            failures.append(QVariantMap{
                {QStringLiteral("trackId"), track.id},
                {QStringLiteral("title"), track.title},
                {QStringLiteral("path"), track.path},
                {QStringLiteral("error"), tr("Audio file path changed or is not a regular file.")},
            });
            continue;
        }
        QString trashedPath;
        if (!QFile::moveToTrash(track.path, &trashedPath)) {
            failures.append(QVariantMap{
                {QStringLiteral("trackId"), track.id},
                {QStringLiteral("title"), track.title},
                {QStringLiteral("path"), track.path},
                {QStringLiteral("error"), tr("Could not move audio file to Trash.")},
            });
            continue;
        }
        succeededIds.append(track.id);
    }

    if (!succeededIds.isEmpty()) {
        QString err;
        if (!m_database.excludeTracks(succeededIds, &err)) {
            setError(err);
            report.insert(QStringLiteral("error"), err);
            report.insert(QStringLiteral("trashedCount"), static_cast<int>(succeededIds.size()));
            report.insert(QStringLiteral("failures"), failures);
            report.insert(QStringLiteral("failedCount"), static_cast<int>(failures.size()));
            return report;
        }
        if (!m_selectedAlbumTitle.isEmpty() && m_database.albumTracks(m_selectedAlbumTitle, m_selectedAlbumArtist).isEmpty())
            closeAlbum();
        if (!m_selectedArtistName.isEmpty() && m_database.artistTracks(m_selectedArtistName).isEmpty()
            && m_database.artistAlbums(m_selectedArtistName).isEmpty())
            closeArtist();
        reloadLibrary();
    }

    const int okCount = static_cast<int>(succeededIds.size());
    const int failCount = static_cast<int>(failures.size());
    report.insert(QStringLiteral("ok"), failCount == 0 && okCount > 0);
    report.insert(QStringLiteral("succeededCount"), okCount);
    report.insert(QStringLiteral("failedCount"), failCount);
    report.insert(QStringLiteral("failures"), failures);

    if (failCount == 0 && okCount > 0) {
        clearError();
        setStatus(tr("Moved %Ln audio files to Trash and hid them from the library.", "", okCount));
    } else if (okCount > 0 && failCount > 0) {
        const QString msg = tr("Moved %1 files to Trash, but %2 could not be moved and stayed in the library.").arg(okCount).arg(failCount);
        setError(msg);
        report.insert(QStringLiteral("error"), msg);
    } else {
        const QString msg = tr("Could not move the selected audio files to Trash. No tracks were hidden.");
        setError(msg);
        report.insert(QStringLiteral("error"), msg);
    }
    return report;
}

void Backend::loadDuplicateReview() {
    if (m_duplicateReviewWatcher.isRunning())
        return;
    cancelDuplicateVerification();
    const QString path = m_database.path();
    if (path.isEmpty()) {
        m_duplicateGroups.clear();
        m_duplicateReviewState = QStringLiteral("error");
        setError(tr("Could not load duplicate candidates: %1").arg(tr("No database connection")));
        emit duplicateReviewChanged();
        return;
    }
    m_duplicateGroups.clear();
    m_duplicateReviewState = QStringLiteral("loading");
    m_duplicateReviewJobGeneration = m_duplicateReviewGeneration;
    emit duplicateReviewChanged();

    m_duplicateReviewWatcher.setFuture(QtConcurrent::run([path]() -> QVariantMap {
        Database database;
        QString error;
        if (!database.openReadOnly(path, &error) || !database.beginReadSnapshot(&error))
            return {{QStringLiteral("error"), error}};
        const QVector<Track> candidates = database.duplicateTracks();
        const QSet<qint64> favorites = database.favoriteTrackIds();
        const QHash<qint64, int> playlistCounts = database.playlistCountsByTrack();

        auto isLossless = [](const QString &codec) {
            const QString c = codec.trimmed().toLower();
            return c == QLatin1String("flac") || c == QLatin1String("alac") || c == QLatin1String("wav")
                || c == QLatin1String("aiff") || c == QLatin1String("ape") || c == QLatin1String("wv");
        };

        struct GroupBucket {
            QString key;
            QString title;
            QString artist;
            QVector<Track> tracks;
        };
        QVector<GroupBucket> buckets;
        QHash<QString, int> indexByKey;
        for (const Track &t : candidates) {
            const QString key = t.title.toLower() + QChar(0x1f) + t.artist.toLower();
            auto it = indexByKey.find(key);
            if (it == indexByKey.end()) {
                if (buckets.size() >= 200)
                    continue;
                indexByKey.insert(key, static_cast<int>(buckets.size()));
                buckets.append({key, t.title, t.artist, {t}});
            } else {
                buckets[it.value()].tracks.append(t);
            }
        }

        QVariantList groups;
        groups.reserve(buckets.size());
        for (const GroupBucket &bucket : buckets) {
            if (bucket.tracks.size() < 2)
                continue;
            // Pick a transparent suggested copy to keep.
            int bestIdx = 0;
            for (int i = 1; i < bucket.tracks.size(); ++i) {
                const Track &cur = bucket.tracks[i];
                const Track &best = bucket.tracks[bestIdx];
                const bool curLossless = isLossless(cur.codec);
                const bool bestLossless = isLossless(best.codec);
                bool better = false;
                if (curLossless != bestLossless)
                    better = curLossless;
                else if (cur.bitrate != best.bitrate)
                    better = cur.bitrate > best.bitrate;
                else if (cur.sampleRate != best.sampleRate)
                    better = cur.sampleRate > best.sampleRate;
                else if (cur.fileSize != best.fileSize)
                    better = cur.fileSize > best.fileSize;
                else if (cur.playCount != best.playCount)
                    better = cur.playCount > best.playCount;
                else
                    better = cur.id < best.id;
                if (better)
                    bestIdx = i;
            }
            const Track &best = bucket.tracks[bestIdx];
            QString reasonKey = QStringLiteral("earliest");
            for (int i = 0; i < bucket.tracks.size(); ++i) {
                if (i == bestIdx)
                    continue;
                const Track &other = bucket.tracks[i];
                if (isLossless(best.codec) && !isLossless(other.codec)) {
                    reasonKey = QStringLiteral("lossless");
                    break;
                }
                if (best.bitrate > other.bitrate && reasonKey == QLatin1String("earliest"))
                    reasonKey = QStringLiteral("bitrate");
                else if (best.sampleRate > other.sampleRate && reasonKey == QLatin1String("earliest"))
                    reasonKey = QStringLiteral("sample_rate");
                else if (best.fileSize > other.fileSize && reasonKey == QLatin1String("earliest"))
                    reasonKey = QStringLiteral("file_size");
                else if (best.playCount > other.playCount && reasonKey == QLatin1String("earliest"))
                    reasonKey = QStringLiteral("plays");
            }

            QVariantList trackRows;
            trackRows.reserve(bucket.tracks.size());
            for (const Track &t : bucket.tracks) {
                trackRows.append(QVariantMap{
                    {QStringLiteral("trackId"), t.id},
                    {QStringLiteral("title"), t.title},
                    {QStringLiteral("artist"), t.artist},
                    {QStringLiteral("album"), t.album},
                    {QStringLiteral("durationSeconds"), t.durationSeconds},
                    {QStringLiteral("codec"), t.codec},
                    {QStringLiteral("bitrate"), t.bitrate},
                    {QStringLiteral("sampleRate"), t.sampleRate},
                    {QStringLiteral("fileSize"), t.fileSize},
                    {QStringLiteral("playCount"), t.playCount},
                    {QStringLiteral("favorite"), favorites.contains(t.id)},
                    {QStringLiteral("playlistCount"), playlistCounts.value(t.id, 0)},
                    {QStringLiteral("path"), t.path},
                    {QStringLiteral("verificationStatus"), QStringLiteral("unverified")},
                    {QStringLiteral("hashGroup"), QString()},
                });
            }
            groups.append(QVariantMap{
                {QStringLiteral("groupKey"), bucket.key},
                {QStringLiteral("title"), bucket.title},
                {QStringLiteral("artist"), bucket.artist},
                {QStringLiteral("suggestedKeepId"), best.id},
                {QStringLiteral("suggestedReasonKey"), reasonKey},
                {QStringLiteral("verificationState"), QStringLiteral("unverified")},
                {QStringLiteral("tracks"), trackRows},
            });
        }
        return {{QStringLiteral("groups"), groups}};
    }));
}

void Backend::verifyDuplicateGroup(int groupIndex) {
    if (groupIndex < 0 || groupIndex >= m_duplicateGroups.size())
        return;
    startDuplicateVerification({groupIndex});
}

void Backend::verifyAllDuplicates() {
    QVector<int> indices;
    indices.reserve(m_duplicateGroups.size());
    for (int i = 0; i < m_duplicateGroups.size(); ++i)
        indices.append(i);
    startDuplicateVerification(indices);
}

void Backend::startDuplicateVerification(const QVector<int> &groupIndices) {
    if (m_verifyingDuplicates || m_duplicateReviewState != QStringLiteral("ready") || groupIndices.isEmpty())
        return;
    QVector<QPair<int, QVariantMap>> snapshot;
    int totalTracks = 0;
    for (int idx : groupIndices) {
        if (idx >= 0 && idx < m_duplicateGroups.size()) {
            const QVariantMap group = m_duplicateGroups[idx].toMap();
            totalTracks += static_cast<int>(group.value(QStringLiteral("tracks")).toList().size());
            snapshot.append({idx, group});
        }
    }
    if (snapshot.isEmpty())
        return;

    m_duplicateVerifyCancel = std::make_shared<std::atomic<bool>>(false);
    auto cancelFlag = m_duplicateVerifyCancel;
    m_duplicateVerifyJobGeneration = m_duplicateReviewGeneration;
    m_verifyingDuplicates = true;
    m_duplicateVerifyProgressCurrent = 0;
    m_duplicateVerifyProgressTotal = totalTracks;
    emit duplicateVerificationChanged();

    m_duplicateVerifyWatcher.setFuture(QtConcurrent::run([this, snapshot, cancelFlag]() -> QVariantMap {
        QVariantMap updatedGroups;
        int processed = 0;
        for (const auto &pair : snapshot) {
            if (cancelFlag->load())
                return {{QStringLiteral("canceled"), true}};
            QVariantMap group = pair.second;
            QVariantList tracks = group.value(QStringLiteral("tracks")).toList();

            // Fast path: compare actual on-disk file sizes before reading any bytes.
            QVector<qint64> sizes(tracks.size(), -1);
            QHash<qint64, int> sizeFreq;
            for (int i = 0; i < tracks.size(); ++i) {
                const QString path = tracks[i].toMap().value(QStringLiteral("path")).toString();
                const QFileInfo fi(path);
                if (fi.isFile() && fi.isReadable() && !fi.isSymLink() && fi.canonicalFilePath() == path) {
                    sizes[i] = fi.size();
                    sizeFreq[sizes[i]] += 1;
                }
            }

            QVector<QByteArray> hashes(tracks.size());
            QHash<QByteArray, int> hashFreq;
            bool hadMissing = false;
            for (int i = 0; i < tracks.size(); ++i) {
                if (cancelFlag->load())
                    return {{QStringLiteral("canceled"), true}};
                QVariantMap row = tracks[i].toMap();
                if (sizes[i] < 0) {
                    row[QStringLiteral("verificationStatus")] = QStringLiteral("missing");
                    row[QStringLiteral("hashGroup")] = QString();
                    hadMissing = true;
                } else if (sizeFreq.value(sizes[i]) < 2) {
                    // Unique size within this group: guaranteed non-identical with zero reads.
                    row[QStringLiteral("verificationStatus")] = QStringLiteral("different");
                    row[QStringLiteral("hashGroup")] = QString();
                    row[QStringLiteral("fileSize")] = sizes[i];
                } else {
                    QFile file(row.value(QStringLiteral("path")).toString());
                    if (!file.open(QIODevice::ReadOnly)) {
                        row[QStringLiteral("verificationStatus")] = QStringLiteral("missing");
                        row[QStringLiteral("hashGroup")] = QString();
                        hadMissing = true;
                    } else {
                        QCryptographicHash hasher(QCryptographicHash::Sha256);
                        char buffer[65536];
                        qint64 n = 0;
                        bool readError = false;
                        while ((n = file.read(buffer, sizeof(buffer))) > 0) {
                            if (cancelFlag->load())
                                return {{QStringLiteral("canceled"), true}};
                            hasher.addData(QByteArrayView(buffer, n));
                        }
                        if (n < 0)
                            readError = true;
                        if (readError) {
                            row[QStringLiteral("verificationStatus")] = QStringLiteral("missing");
                            row[QStringLiteral("hashGroup")] = QString();
                            hadMissing = true;
                        } else {
                            hashes[i] = hasher.result();
                            hashFreq[hashes[i]] += 1;
                            row[QStringLiteral("fileSize")] = sizes[i];
                        }
                    }
                }
                tracks[i] = row;
                ++processed;
                const int p = processed;
                QMetaObject::invokeMethod(this, [this, p] {
                    if (m_verifyingDuplicates) {
                        m_duplicateVerifyProgressCurrent = p;
                        emit duplicateVerificationChanged();
                    }
                }, Qt::QueuedConnection);
            }

            int identicalCount = 0;
            int readableCount = 0;
            for (int i = 0; i < tracks.size(); ++i) {
                QVariantMap row = tracks[i].toMap();
                if (sizes[i] >= 0 && row.value(QStringLiteral("verificationStatus")).toString() != QLatin1String("missing"))
                    ++readableCount;
                if (!hashes[i].isEmpty()) {
                    if (hashFreq.value(hashes[i]) > 1) {
                        row[QStringLiteral("verificationStatus")] = QStringLiteral("identical");
                        row[QStringLiteral("hashGroup")] = QString::fromLatin1(hashes[i].toHex().left(8));
                        ++identicalCount;
                    } else {
                        row[QStringLiteral("verificationStatus")] = QStringLiteral("different");
                        row[QStringLiteral("hashGroup")] = QString();
                    }
                    tracks[i] = row;
                }
            }

            QString groupState;
            if (hadMissing)
                groupState = QStringLiteral("incomplete");
            else if (identicalCount == readableCount && readableCount >= 2 && hashFreq.size() == 1)
                groupState = QStringLiteral("identical");
            else if (identicalCount >= 2)
                groupState = QStringLiteral("partial_identical");
            else
                groupState = QStringLiteral("different");

            group[QStringLiteral("verificationState")] = groupState;
            group[QStringLiteral("tracks")] = tracks;
            updatedGroups.insert(QString::number(pair.first), group);
        }
        return {{QStringLiteral("canceled"), false}, {QStringLiteral("groups"), updatedGroups}};
    }));
}

void Backend::cancelDuplicateVerification() {
    if (m_duplicateVerifyCancel)
        m_duplicateVerifyCancel->store(true);
}

bool Backend::restoreHiddenTrack(qint64 trackId) {
    const QString busyReason = exclusionsBusyReason();
    if (!busyReason.isEmpty()) {
        setError(busyReason);
        return false;
    }
    QString err;
    if (!m_database.restoreExcludedTrack(trackId, &err)) {
        reloadHiddenTracks();
        if (err.startsWith(QStringLiteral("Audio file is missing")))
            setError(tr("This audio file is missing or unreadable. The track remains hidden."));
        else if (err.startsWith(QStringLiteral("No library folder")))
            setError(tr("No library folder currently contains this track. Add or rescan its folder first."));
        else if (err == QStringLiteral("Excluded track not found"))
            setError(tr("That hidden track was not found."));
        else
            setError(err);
        return false;
    }
    reloadLibrary();
    clearError();
    setStatus(tr("Track restored to library."));
    return true;
}

void Backend::refreshHiddenTracks() {
    m_hiddenIds = m_database.excludedTrackIds();
    m_tracksModel.setHiddenIds(m_hiddenIds);
    m_detailTracksModel.setHiddenIds(m_hiddenIds);
    m_playlistTracksModel.setHiddenIds(m_hiddenIds);
    m_searchTracksModel.setHiddenIds(m_hiddenIds);
    m_favoritesModel.setHiddenIds(m_hiddenIds);
    reloadHiddenTracks();
}

void Backend::reloadTracksModel() {
    QVector<Track> list;
    if (!m_genreFilter.isEmpty() || (m_activeSourceId > 0 && !m_activeSourcePath.isEmpty()))
        list = m_database.filteredTracks(m_genreFilter, m_activeSourcePath, m_smartFilter,
                                         m_trackSortBy, m_trackSortAscending);
    else if (m_smartFilter == QStringLiteral("recent"))
        list = m_database.recentlyPlayedTracks(100);
    else if (m_smartFilter == QStringLiteral("most_played"))
        list = m_database.mostPlayedTracks(100);
    else if (m_smartFilter == QStringLiteral("added"))
        list = m_database.recentlyAddedTracks(100);
    else if (m_smartFilter == QStringLiteral("duplicates"))
        list = m_database.duplicateTracks();
    else
        list = m_database.allTracks(m_trackSortBy, m_trackSortAscending);

    m_tracksModel.setTracks(std::move(list));
}

void Backend::reloadPlaylistsOnly() {
    const QVector<Playlist> list = m_database.playlists();
    m_playlistsModel.setPlaylists(list);
    if (m_selectedPlaylistId > 0) {
        bool stillExists = false;
        m_selectedPlaylistCovers.clear();
        for (const Playlist &p : list) {
            if (p.id == m_selectedPlaylistId) {
                stillExists = true;
                m_selectedPlaylistName = p.name;
                for (const QString &cp : p.coverPaths)
                    m_selectedPlaylistCovers << QUrl::fromLocalFile(cp).toString();
                break;
            }
        }
        if (stillExists) {
            m_playlistTracksModel.setTracks(m_database.playlistTracks(m_selectedPlaylistId));
        } else {
            m_selectedPlaylistId = 0;
            m_selectedPlaylistName.clear();
            m_selectedPlaylistCovers.clear();
            m_playlistTracksModel.setTracks({});
        }
        emit playlistSelectionChanged();
    }
}

void Backend::chooseFolder() {
    clearError();
    m_picker->chooseDirectory(tr("Choose music folder"));
}

void Backend::scanFolder(const QString &folderPath) {
    if (folderPath.trimmed().isEmpty())
        return;
    clearError();
    qint64 existingId = 0;
    const QString canonical = QFileInfo(folderPath).canonicalFilePath();
    for (const LibrarySource &s : m_sourcesModel.sources()) {
        if (s.path == folderPath || (!canonical.isEmpty() && s.path == canonical)) {
            existingId = s.id;
            break;
        }
    }
    startScanJob(folderPath, existingId, true);
}

void Backend::rescanSource(qint64 sourceId) {
    bool found = false;
    const LibrarySource src = m_database.sourceById(sourceId, &found);
    if (!found) {
        setError(tr("That library folder no longer exists in Omelody."));
        return;
    }
    clearError();
    startScanJob(src.path, src.id, true);
}

void Backend::startScanJob(const QString &folderPath, qint64 existingSourceId, bool announceResult, bool youtubeImport) {
    for (const PendingScan &pending : m_pendingScans) {
        if (!youtubeImport && !pending.youtubeImport && pending.folderPath == folderPath)
            return;
    }
    m_pendingScans.append({folderPath, existingSourceId, announceResult, youtubeImport});
    if (m_albumGroupingApprovalState == QStringLiteral("running")) {
        if (!m_scanning) {
            m_scanning = true;
            emit busyChanged();
        }
        return;
    }
    if (!m_scanning)
        startNextPendingScan();
}

void Backend::startNextPendingScan() {
    if (m_pendingScans.isEmpty())
        return;
    m_activeScan = m_pendingScans.takeFirst();
    m_scanning = true;
    emit busyChanged();

    m_scanLocker = std::make_unique<QEventLoopLocker>();
    const QString path = m_activeScan.folderPath;
    const QHash<QString, Track> cache =
        m_activeScan.existingSourceId > 0 ? m_database.sourceScanCache(m_activeScan.existingSourceId)
                                          : QHash<QString, Track>{};

    m_scanWatcher.setFuture(
        QtConcurrent::run([this, path, cache] { return LibraryScanner::scanFolder(path, m_artworkCache, cache); }));
}

void Backend::removeSource(qint64 sourceId) {
    if (m_albumGroupingApprovalState == QStringLiteral("running")) {
        setError(tr("Wait for the album grouping change to finish."));
        return;
    }
    QString err;
    if (!m_database.removeSource(sourceId, &err)) {
        setError(err);
        return;
    }
    // Reload queue in case orphaned tracks were cascade-deleted.
    const qint64 prevItemId = currentQueueItemId();
    const StoredQueue stored = m_database.loadQueue();
    m_queue = stored.items;
    int nextIdx = -1;
    if (prevItemId > 0) {
        for (int i = 0; i < m_queue.size(); ++i) {
            if (m_queue[i].id == prevItemId) {
                nextIdx = i;
                break;
            }
        }
    }
    const bool activeRemoved = (prevItemId > 0 && nextIdx < 0);
    if (nextIdx >= 0) {
        m_currentIndex = nextIdx;
    } else if (m_queue.isEmpty()) {
        m_currentIndex = -1;
    } else {
        m_currentIndex = qBound(0, m_currentIndex, static_cast<int>(m_queue.size()) - 1);
    }
    m_settings.currentQueueItemId = hasCurrentTrack() ? m_queue[m_currentIndex].id : 0;
    if (activeRemoved || m_queue.isEmpty()) {
        finishListening(false);
        m_audio.stop();
        m_resumePositionSeconds = 0.0;
        m_settings.positionSeconds = 0.0;
        if (hasCurrentTrack())
            loadLyricsForCurrentTrack(false);
        else
            m_lyricsModel.clear();
    }
    m_queueModel.setItems(m_queue);
    persistSettings();
    syncGaplessNextTrack();
    reloadLibrary();
    emit playbackChanged();
    pushMprisStatus();
    pushMprisMetadata();
}

void Backend::fetchMissingArtwork() {
    if (m_albumGroupingApprovalState == QStringLiteral("running")) {
        setError(tr("Wait for the album grouping change to finish."));
        return;
    }
    if (m_artworkFetcher.running())
        return;
    clearError();
    m_artworkFetcher.start();
    emit busyChanged();
}

void Backend::cancelArtworkFetch() {
    m_artworkFetcher.cancel();
}

void Backend::fetchLyricsForCurrentTrack() {
    if (!hasCurrentTrack())
        return;
    clearError();
    const Track &track = m_queue[m_currentIndex].track;
    m_lyricsTriedSession.remove(track.id);
    m_manualLyricsRequest = true;
    m_lyricsFetcher.fetchForTrack(track);
    emit busyChanged();
}

void Backend::fetchMissingLyrics() {
    if (m_lyricsFetcher.batchRunning())
        return;
    clearError();
    m_lyricsFetcher.startBatch(m_database.allTracks());
    emit busyChanged();
}

void Backend::cancelLyricsFetch() {
    m_lyricsFetcher.cancelBatch();
}

void Backend::matchUnknownAlbums() {
    if (m_albumGroupingApprovalState == QStringLiteral("running")) {
        setError(tr("Wait for the album grouping change to finish."));
        return;
    }
    if (m_metadataMatcher.running())
        return;
    clearError();
    m_pendingMatchedInspectId = 0;
    m_metadataMatcher.startBatch();
    emit busyChanged();
}

void Backend::matchTrackMetadata(qint64 trackId) {
    if (m_albumGroupingApprovalState == QStringLiteral("running")) {
        setError(tr("Wait for the album grouping change to finish."));
        return;
    }
    if (m_metadataMatcher.running() || trackId <= 0)
        return;
    bool found = false;
    const Track t = m_database.trackById(trackId, &found);
    if (!found)
        return;
    clearError();
    m_pendingMatchedInspectId = trackId;
    m_metadataMatcher.matchSingleTrack(t);
    emit busyChanged();
}

void Backend::cancelMetadataMatch() {
    m_metadataMatcher.cancel();
}

QVariantMap Backend::missingDataSummary() const {
    const int unknownAlbums = static_cast<int>(m_database.tracksNeedingAlbumMetadata().size());

    int missingArtwork = 0;
    for (const Album &a : m_database.albumsMissingArtwork()) {
        if (a.title != QStringLiteral("Unknown album") && a.artist != QStringLiteral("Unknown artist"))
            ++missingArtwork;
    }

    int missingLyrics = 0;
    for (const Track &t : m_database.allTracks()) {
        if (t.title.trimmed().isEmpty() || t.artist.trimmed().isEmpty()
            || t.artist == QStringLiteral("Unknown artist")) {
            continue;
        }
        // Check fast .miss stat first before sidecar/embedded checks.
        if (LyricsParser::wasRecentlyUnavailable(m_lyricsFetcher.cacheDir(), t.path))
            continue;
        if (!LyricsParser::hasLocalOrCachedLyrics(t.path, m_lyricsFetcher.cacheDir()))
            ++missingLyrics;
    }

    return {
        {QStringLiteral("unknownAlbums"), unknownAlbums},
        {QStringLiteral("missingArtwork"), missingArtwork},
        {QStringLiteral("missingLyrics"), missingLyrics},
    };
}

void Backend::checkMissingDataOnLaunch() {
    if (m_albumGroupingApprovalState == QStringLiteral("running")) {
        m_groupingDeferredLaunchCheck = true;
        return;
    }
    if (m_launchCheckActive || m_scanning || m_metadataMatcher.running() || m_artworkFetcher.running()
        || m_lyricsFetcher.batchRunning() || m_totalTrackCount == 0) {
        return;
    }
    m_launchCheckActive = true;
    advanceLaunchEnrichment(1);
}

void Backend::advanceLaunchEnrichment(int stage) {
    if (!m_launchCheckActive)
        return;

    if (stage <= 1) {
        if (!m_database.tracksNeedingAlbumMetadata().isEmpty()) {
            m_metadataMatcher.startBatch(true /* unattendedBackground */);
            emit busyChanged();
            return;
        }
    }

    if (stage <= 2) {
        bool hasFetchableArt = false;
        for (const Album &a : m_database.albumsMissingArtwork()) {
            if (a.title != QStringLiteral("Unknown album") && a.artist != QStringLiteral("Unknown artist")) {
                hasFetchableArt = true;
                break;
            }
        }
        if (hasFetchableArt) {
            m_artworkFetcher.start();
            emit busyChanged();
            return;
        }
    }

    if (stage <= 3 && m_settings.autoFetchLyrics) {
        // LyricsFetcher::startBatch filters candidates asynchronously off the GUI thread.
        const QVector<Track> all = m_database.allTracks();
        if (!all.isEmpty()) {
            m_lyricsFetcher.startBatch(all, true /* skipRecentlyUnavailable */);
            emit busyChanged();
            return;
        }
    }

    m_launchCheckActive = false;
}

void Backend::chooseAlbumCover(const QString &title, const QString &artist) {
    if (m_albumGroupingApprovalState == QStringLiteral("running")) {
        setError(tr("Wait for the album grouping change to finish."));
        return;
    }
    m_pendingCoverPicker = true;
    m_pendingCoverAlbumTitle = title;
    m_pendingCoverAlbumArtist = artist;
    m_picker->chooseOpenFile(QStringLiteral("album_cover"), tr("Choose album cover image"));
}

void Backend::setAlbumCoverFile(const QString &title, const QString &artist, const QString &imagePath) {
    if (m_albumGroupingApprovalState == QStringLiteral("running")) {
        setError(tr("Wait for the album grouping change to finish."));
        return;
    }
    if (title.isEmpty() || imagePath.isEmpty())
        return;
    const ArtworkResult art = m_artworkCache.storeLocalFile(imagePath);
    if (art.path.isEmpty()) {
        setError(tr("Could not read that cover image file."));
        return;
    }
    QString err;
    if (!m_database.setAlbumArtwork(title, artist, art.path, art.accent, &err)) {
        setError(err);
        return;
    }
    clearError();
    reloadLibrary();
    setStatus(tr("Updated album cover"));
}

void Backend::pruneArtworkCache() {
    const QSet<QString> refs = m_database.referencedArtworkPaths();
    const int removed = m_artworkCache.pruneUnused(refs);
    if (removed > 0)
        setStatus(tr("Removed %Ln unused cached artwork files", "", removed));
    else
        setStatus(tr("Artwork cache is already clean"));
}

void Backend::setTrackSort(const QString &sortBy, bool ascending) {
    if (m_trackSortBy == sortBy && m_trackSortAscending == ascending)
        return;
    m_trackSortBy = sortBy;
    m_trackSortAscending = ascending;
    reloadTracksModel();
    m_favoritesModel.setTracks(m_database.favoriteTracks(m_trackSortBy, m_trackSortAscending));
    emit libraryChanged();
}

void Backend::toggleTrackSort(const QString &sortBy) {
    if (m_trackSortBy == sortBy)
        setTrackSort(sortBy, !m_trackSortAscending);
    else
        setTrackSort(sortBy, sortBy != QStringLiteral("plays") && sortBy != QStringLiteral("added"));
}

void Backend::setGenreFilter(const QString &genre) {
    if (m_genreFilter == genre)
        return;
    m_genreFilter = genre;
    reloadTracksModel();
    emit libraryChanged();
}

void Backend::browseGenre(const QString &genre) {
    if (m_genreFilter == genre && m_smartFilter == QStringLiteral("all") && m_activeSourceId == 0)
        return;
    m_genreFilter = genre;
    m_smartFilter = QStringLiteral("all");
    m_activeSourceId = 0;
    m_activeSourceName.clear();
    m_activeSourcePath.clear();
    reloadTracksModel();
    emit libraryChanged();
}

void Backend::setSmartFilter(const QString &filter) {
    if (m_smartFilter == filter)
        return;
    m_smartFilter = filter;
    reloadTracksModel();
    emit libraryChanged();
}

void Backend::openSourceFolder(qint64 sourceId) {
    const QVector<LibrarySource> sources = m_database.sources();
    for (const LibrarySource &s : sources) {
        if (s.id == sourceId) {
            if (m_activeSourceId == sourceId) {
                closeSourceFolder();
                return;
            }
            m_activeSourceId = s.id;
            m_activeSourcePath = s.path;
            m_activeSourceName = QFileInfo(s.path).fileName();
            if (m_activeSourceName.isEmpty())
                m_activeSourceName = s.path;
            reloadTracksModel();
            emit libraryChanged();
            return;
        }
    }
}

void Backend::closeSourceFolder() {
    if (m_activeSourceId == 0)
        return;
    m_activeSourceId = 0;
    m_activeSourceName.clear();
    m_activeSourcePath.clear();
    reloadTracksModel();
    emit libraryChanged();
}

void Backend::revealTrackInFolder(qint64 trackId) {
    bool found = false;
    const Track t = m_database.trackById(trackId, &found);
    if (!found || t.path.isEmpty())
        return;
    const QString dir = QFileInfo(t.path).absolutePath();
    if (!dir.isEmpty() && QFileInfo(dir).isDir())
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void Backend::inspectTrack(qint64 trackId) {
    bool found = false;
    const Track t = m_database.trackById(trackId, &found);
    if (!found)
        return;
    QVariantMap m;
    m.insert(QStringLiteral("id"), t.id);
    m.insert(QStringLiteral("path"), t.path);
    m.insert(QStringLiteral("title"), t.title);
    m.insert(QStringLiteral("artist"), t.artist);
    m.insert(QStringLiteral("albumArtist"), t.albumArtist);
    m.insert(QStringLiteral("album"), t.album);
    m.insert(QStringLiteral("genre"), t.genre);
    m.insert(QStringLiteral("year"), t.year);
    m.insert(QStringLiteral("trackNumber"), t.trackNumber);
    m.insert(QStringLiteral("discNumber"), t.discNumber);
    m.insert(QStringLiteral("durationSeconds"), t.durationSeconds);
    m.insert(QStringLiteral("bitrate"), t.bitrate);
    m.insert(QStringLiteral("sampleRate"), t.sampleRate);
    m.insert(QStringLiteral("codec"), t.codec);
    m.insert(QStringLiteral("playCount"), t.playCount);
    m.insert(QStringLiteral("artworkUrl"),
             t.artworkPath.isEmpty() ? QString() : QUrl::fromLocalFile(t.artworkPath).toString());
    m.insert(QStringLiteral("artworkAccent"), t.artworkAccent);
    m_inspectedTrack = std::move(m);
    emit inspectedTrackChanged();
}

void Backend::loadListeningStats(const QString &range) {
    flushListeningTime();
    const QString clean =
        (range == QStringLiteral("week") || range == QStringLiteral("month")) ? range : QStringLiteral("all");
    m_statsRange = clean;
    const int days = (clean == QStringLiteral("week")) ? 7 : ((clean == QStringLiteral("month")) ? 30 : 0);
    const ListeningStats st = m_database.listeningStats(days);

    auto artUrl = [](const QString &path) {
        return path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString();
    };

    QVariantList topTracks;
    int maxTrackPlays = 1;
    for (const TopTrackStat &t : st.topTracks)
        maxTrackPlays = qMax(maxTrackPlays, t.plays);
    for (const TopTrackStat &t : st.topTracks) {
        QVariantMap row;
        row.insert(QStringLiteral("id"), t.trackId);
        row.insert(QStringLiteral("title"), t.title);
        row.insert(QStringLiteral("artist"), t.artist);
        row.insert(QStringLiteral("album"), t.album);
        row.insert(QStringLiteral("artworkUrl"), artUrl(t.artworkPath));
        row.insert(QStringLiteral("artworkAccent"), t.artworkAccent);
        row.insert(QStringLiteral("plays"), t.plays);
        row.insert(QStringLiteral("minutes"), static_cast<int>(t.seconds / 60));
        row.insert(QStringLiteral("ratio"), static_cast<double>(t.plays) / static_cast<double>(maxTrackPlays));
        topTracks << row;
    }

    QVariantList topArtists;
    int maxArtistPlays = 1;
    for (const TopArtistStat &a : st.topArtists)
        maxArtistPlays = qMax(maxArtistPlays, a.plays);
    for (const TopArtistStat &a : st.topArtists) {
        QVariantMap row;
        row.insert(QStringLiteral("name"), a.name);
        row.insert(QStringLiteral("artworkUrl"), artUrl(a.artworkPath));
        row.insert(QStringLiteral("artworkAccent"), a.artworkAccent);
        row.insert(QStringLiteral("plays"), a.plays);
        row.insert(QStringLiteral("minutes"), static_cast<int>(a.seconds / 60));
        row.insert(QStringLiteral("ratio"), static_cast<double>(a.plays) / static_cast<double>(maxArtistPlays));
        topArtists << row;
    }

    QVariantList topAlbums;
    int maxAlbumPlays = 1;
    for (const TopAlbumStat &a : st.topAlbums)
        maxAlbumPlays = qMax(maxAlbumPlays, a.plays);
    for (const TopAlbumStat &a : st.topAlbums) {
        QVariantMap row;
        row.insert(QStringLiteral("title"), a.title);
        row.insert(QStringLiteral("artist"), a.artist);
        row.insert(QStringLiteral("artworkUrl"), artUrl(a.artworkPath));
        row.insert(QStringLiteral("artworkAccent"), a.artworkAccent);
        row.insert(QStringLiteral("plays"), a.plays);
        row.insert(QStringLiteral("minutes"), static_cast<int>(a.seconds / 60));
        row.insert(QStringLiteral("ratio"), static_cast<double>(a.plays) / static_cast<double>(maxAlbumPlays));
        topAlbums << row;
    }

    QVariantList daily;
    int maxDailyPlays = 1;
    for (const DailyActivityStat &d : st.dailyActivity)
        maxDailyPlays = qMax(maxDailyPlays, d.plays);
    for (const DailyActivityStat &d : st.dailyActivity) {
        QVariantMap row;
        row.insert(QStringLiteral("label"), d.label);
        row.insert(QStringLiteral("plays"), d.plays);
        row.insert(QStringLiteral("minutes"), static_cast<int>(d.seconds / 60));
        row.insert(QStringLiteral("ratio"), static_cast<double>(d.plays) / static_cast<double>(maxDailyPlays));
        daily << row;
    }

    QVariantMap out;
    out.insert(QStringLiteral("totalPlays"), st.totalPlays);
    out.insert(QStringLiteral("totalSeconds"), st.totalSeconds);
    out.insert(QStringLiteral("unmeasuredPlays"), st.unmeasuredPlays);
    out.insert(QStringLiteral("totalMinutes"), static_cast<int>(st.totalSeconds / 60));
    out.insert(QStringLiteral("uniqueTracks"), st.uniqueTracks);
    out.insert(QStringLiteral("uniqueArtists"), st.uniqueArtists);
    out.insert(QStringLiteral("streakDays"), st.streakDays);
    out.insert(QStringLiteral("topTracks"), topTracks);
    out.insert(QStringLiteral("topArtists"), topArtists);
    out.insert(QStringLiteral("topAlbums"), topAlbums);
    out.insert(QStringLiteral("dailyActivity"), daily);
    m_statsData = std::move(out);
    emit statsChanged();
}

bool Backend::saveTrackTags(qint64 trackId, const QString &title, const QString &artist,
                            const QString &albumArtist, const QString &album, const QString &genre,
                            int year, int trackNumber, int discNumber) {
    if (m_albumGroupingApprovalState == QStringLiteral("running")) {
        setError(tr("Wait for the album grouping change to finish."));
        return false;
    }
    bool found = false;
    Track t = m_database.trackById(trackId, &found);
    if (!found) {
        setError(tr("That track is no longer in your library."));
        return false;
    }
    const QString cleanTitle = title.trimmed();
    if (cleanTitle.isEmpty()) {
        setError(tr("Track title cannot be empty."));
        return false;
    }
    t.title = cleanTitle;
    t.artist = artist.trimmed();
    t.albumArtist = albumArtist.trimmed();
    t.album = album.trimmed();
    t.genre = genre.trimmed();
    t.year = qMax(0, year);
    t.trackNumber = qMax(0, trackNumber);
    t.discNumber = qMax(0, discNumber);

    QString err;
    if (!LibraryScanner::writeTrackTags(t.path, t, &err)) {
        setError(err);
        return false;
    }
    if (!m_database.updateTrackMetadata(trackId, t, &err)) {
        setError(err);
        return false;
    }

    // Update queue entry metadata in memory if this track is queued.
    bool updatedCurrent = false;
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue[i].track.id == trackId) {
            m_queue[i].track = t;
            if (i == m_currentIndex)
                updatedCurrent = true;
        }
    }
    m_queueModel.setItems(m_queue);
    reloadLibrary();
    inspectTrack(trackId);
    if (updatedCurrent) {
        emit playbackChanged();
        pushMprisMetadata();
    }
    clearError();
    setStatus(tr("Saved tags to audio file"));
    return true;
}

void Backend::dismissMessages() {
    if (m_statusMessage.isEmpty() && m_errorMessage.isEmpty())
        return;
    m_statusMessage.clear();
    m_errorMessage.clear();
    m_errorIsHomeOwned = false;
    emit messagesChanged();
}

void Backend::setSearchQuery(const QString &query) {
    if (m_searchQuery == query)
        return;
    if (!query.trimmed().isEmpty() && !m_genreFilter.isEmpty())
        setGenreFilter({});
    m_searchQuery = query;
    emit searchChanged();
    if (m_searchQuery.trimmed().isEmpty()) {
        m_searchTimer.stop();
        m_searchTracksModel.setTracks({});
        m_searchAlbumsModel.setAlbums({});
        m_searchArtistsModel.setArtists({});
        return;
    }
    m_searchTimer.start();
}

void Backend::clearSearch() {
    setSearchQuery({});
}

void Backend::executeSearch() {
    const SearchResults res = m_database.search(m_searchQuery);
    m_searchTracksModel.setTracks(res.tracks);
    m_searchAlbumsModel.setAlbums(res.albums);
    m_searchArtistsModel.setArtists(res.artists);
}

void Backend::openAlbum(const QString &title, const QString &artist) {
    m_selectedAlbumTitle = title;
    m_selectedAlbumArtist = artist;
    m_selectedArtistName.clear();
    const QVector<Track> tracks = m_database.albumTracks(title, artist);
    m_detailTracksModel.setTracks(tracks);
    m_selectedAlbumArtworkUrl = (!tracks.isEmpty() && !tracks.first().artworkPath.isEmpty())
                                    ? QUrl::fromLocalFile(tracks.first().artworkPath).toString()
                                    : QString();
    m_selectedAlbumAccent = tracks.isEmpty() ? QString() : tracks.first().artworkAccent;
    emit detailChanged();
}

bool Backend::openAlbumForTrack(qint64 trackId) {
    bool found = false;
    const Track track = m_database.trackById(trackId, &found);
    if (!found) {
        setError(tr("That track is no longer in your library."));
        return false;
    }
    const QString overrideArtist = m_database.albumArtistOverride(trackId);
    const QString artist = !overrideArtist.isEmpty() ? overrideArtist
                           : !track.albumArtist.isEmpty() ? track.albumArtist
                           : !track.artist.isEmpty() ? track.artist : QStringLiteral("Unknown artist");
    const QString title = track.album.isEmpty() ? QStringLiteral("Unknown album") : track.album;
    openAlbum(title, artist);
    return true;
}

void Backend::closeAlbum() {
    if (m_selectedAlbumTitle.isEmpty())
        return;
    m_selectedAlbumTitle.clear();
    m_selectedAlbumArtist.clear();
    m_selectedAlbumArtworkUrl.clear();
    m_selectedAlbumAccent.clear();
    m_detailTracksModel.setTracks({});
    emit detailChanged();
}

void Backend::openArtist(const QString &name) {
    m_selectedArtistName = name;
    m_selectedAlbumTitle.clear();
    m_selectedAlbumArtist.clear();
    m_artistAlbumsModel.setAlbums(m_database.artistAlbums(name));
    m_detailTracksModel.setTracks(m_database.artistTracks(name));
    emit detailChanged();
}

void Backend::closeArtist() {
    if (m_selectedArtistName.isEmpty())
        return;
    m_selectedArtistName.clear();
    m_artistAlbumsModel.setAlbums({});
    m_detailTracksModel.setTracks({});
    emit detailChanged();
}

void Backend::playCollection(QVector<Track> tracks, qint64 startTrackId) {
    if (tracks.isEmpty()) {
        setError(tr("There are no tracks in this collection."));
        return;
    }
    finishListening(false);
    clearActiveMixSession();
    if (startTrackId > 0) {
        int pos = -1;
        for (int i = 0; i < tracks.size(); ++i) {
            if (tracks[i].id == startTrackId) {
                pos = i;
                break;
            }
        }
        if (pos > 0)
            std::rotate(tracks.begin(), tracks.begin() + pos, tracks.end());
    }

    // Shuffle in-memory BEFORE writing queue_items (eliminates second N-row reorderQueue transaction)
    // while tracking each track's original index so turning Shuffle OFF restores original order.
    const int n = static_cast<int>(tracks.size());
    QVector<int> order(n);
    for (int i = 0; i < n; ++i)
        order[i] = i;
    if (m_settings.shuffle && n > 1) {
        if (startTrackId > 0)
            std::shuffle(order.begin() + 1, order.end(), m_rng);
        else
            std::shuffle(order.begin(), order.end(), m_rng);
    }

    // Play-first: kick off GStreamer decoding immediately while SQLite persists the queue.
    const Track &firstTrack = tracks[order.first()];
    bool audioStartedEarly = false;
    if (QFileInfo(firstTrack.path).isFile()) {
        clearError();
        audioStartedEarly = m_audio.playFile(firstTrack.path, firstTrack.durationSeconds, 0.0, false);
    }

    QVector<QueueItem> items;
    items.reserve(n);
    for (int idx : order)
        items.append({0, std::move(tracks[idx])});

    m_settings.currentQueueItemId = 0;
    QString err;
    if (!m_database.replaceQueue(items, m_settings, &err)) {
        if (audioStartedEarly)
            m_audio.stop();
        setError(err);
        return;
    }

    m_queue = std::move(items);
    m_unshuffledQueueOrder.resize(n);
    for (int pos = 0; pos < n; ++pos)
        m_unshuffledQueueOrder[order[pos]] = m_queue[pos].id;

    m_currentIndex = 0;
    m_resumePositionSeconds = 0.0;
    m_settings.currentQueueItemId = m_queue.first().id;
    m_settings.positionSeconds = 0.0;
    m_history.clear();
    m_consecutiveErrors = 0;
    m_queueModel.setItems(m_queue);

    if (audioStartedEarly) {
        recordMeasuredPlay(m_queue.first().track.id);
        loadLyricsForCurrentTrack(true);
        syncGaplessNextTrack();
        emit playbackChanged();
        pushMprisStatus();
        pushMprisMetadata();
        notifyCurrentTrack();
    } else {
        startCurrentTrack();
    }
}

void Backend::playLibraryTrack(qint64 trackId) {
    playCollection(m_tracksModel.tracks(), trackId);
}

void Backend::playFavoriteTrack(qint64 trackId) {
    playCollection(m_favoritesModel.tracks(), trackId);
}

void Backend::playDetailTrack(qint64 trackId) {
    playCollection(m_detailTracksModel.tracks(), trackId);
}

void Backend::playPlaylistTrack(qint64 playlistId, qint64 trackId) {
    playCollection(m_database.playlistTracks(playlistId), trackId);
}

void Backend::playAlbum(const QString &title, const QString &artist) {
    playCollection(m_database.albumTracks(title, artist));
}

void Backend::playArtist(const QString &name) {
    playCollection(m_database.artistTracks(name));
}

void Backend::playPlaylist(qint64 playlistId) {
    playCollection(m_database.playlistTracks(playlistId));
}

void Backend::playTrack(qint64 trackId) {
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue[i].track.id == trackId) {
            finishListening(false);
            m_currentIndex = i;
            m_settings.currentQueueItemId = m_queue[i].id;
            m_consecutiveErrors = 0;
            persistSettings();
            startCurrentTrack();
            return;
        }
    }
    bool found = false;
    const Track track = m_database.trackById(trackId, &found);
    if (!found) {
        setError(tr("That track is no longer in your library."));
        return;
    }
    const int insertPos = m_currentIndex >= 0 ? m_currentIndex + 1 : static_cast<int>(m_queue.size());
    QString err;
    const qint64 qid = m_database.insertQueueItem(track.id, insertPos, &err);
    if (qid <= 0) {
        setError(err);
        return;
    }
    finishListening(false);
    m_queue.insert(insertPos, QueueItem{qid, track});
    m_currentIndex = insertPos;
    m_settings.currentQueueItemId = qid;
    m_consecutiveErrors = 0;
    m_queueModel.setItems(m_queue);
    persistSettings();
    startCurrentTrack();
}

void Backend::playQueueItem(qint64 queueItemId) {
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue[i].id == queueItemId) {
            finishListening(false, false);
            if (hasCurrentTrack())
                m_history.append(m_queue[m_currentIndex].id);
            m_currentIndex = i;
            m_settings.currentQueueItemId = queueItemId;
            m_consecutiveErrors = 0;
            adaptActiveMixTail();
            persistSettings();
            startCurrentTrack();
            return;
        }
    }
}

void Backend::startCurrentTrack(double startPosition, bool fadeIn) {
    if (!hasCurrentTrack()) {
        m_audio.stop();
        m_audio.setNextFile({});
        m_gaplessNextIndex = -1;
        emit playbackChanged();
        pushMprisStatus();
        pushMprisMetadata();
        return;
    }

    double curStartPos = startPosition;
    bool curFadeIn = fadeIn;
    while (hasCurrentTrack()) {
        const Track &track = m_queue[m_currentIndex].track;
        const QFileInfo fi(track.path);
        QString err;
        bool ok = false;
        if (!fi.exists() || !fi.isFile()) {
            err = tr("Skipped missing file: %1").arg(track.title);
        } else {
            clearError();
            ok = m_audio.playFile(track.path, track.durationSeconds, curStartPos, curFadeIn, &err);
        }

        if (ok) {
            m_consecutiveErrors = 0;
            m_resumePositionSeconds = 0.0;
            recordMeasuredPlay(track.id);
            loadLyricsForCurrentTrack(true);
            syncGaplessNextTrack();
            emit playbackChanged();
            pushMprisStatus();
            pushMprisMetadata();
            notifyCurrentTrack();
            return;
        }

        ++m_consecutiveErrors;
        if (m_consecutiveErrors >= static_cast<int>(m_queue.size())) {
            m_audio.stop();
            setError(!fi.exists() || !fi.isFile() ? tr("No playable files were found in the queue.") : err);
            persistSettings();
            emit playbackChanged();
            pushMprisStatus();
            return;
        }

        setError(err);
        // Advance iteratively to the next track without unbounded recursion.
        if (m_currentIndex + 1 < m_queue.size()) {
            m_history.append(m_queue[m_currentIndex].id);
            ++m_currentIndex;
        } else if (m_settings.repeatMode == QStringLiteral("all")) {
            m_history.append(m_queue[m_currentIndex].id);
            m_currentIndex = 0;
        } else {
            m_audio.stop();
            m_audio.setNextFile({});
            m_gaplessNextIndex = -1;
            persistSettings();
            emit playbackChanged();
            pushMprisStatus();
            return;
        }
        m_settings.currentQueueItemId = m_queue[m_currentIndex].id;
        m_settings.positionSeconds = 0.0;
        curStartPos = 0.0;
        curFadeIn = false;
    }
}

void Backend::syncGaplessNextTrack() {
    m_gaplessNextIndex = -1;
    if (!m_settings.gapless || m_queue.isEmpty() || !hasCurrentTrack()) {
        m_audio.setNextFile({});
        return;
    }

    int nextIdx = -1;
    if (m_settings.repeatMode == QStringLiteral("one")) {
        nextIdx = m_currentIndex;
    } else if (m_currentIndex + 1 < m_queue.size()) {
        nextIdx = m_currentIndex + 1;
    } else if (m_settings.repeatMode == QStringLiteral("all")) {
        nextIdx = 0;
    }

    if (nextIdx >= 0 && nextIdx < m_queue.size() && QFileInfo(m_queue[nextIdx].track.path).isFile()) {
        m_gaplessNextIndex = nextIdx;
        m_audio.setNextFile(m_queue[nextIdx].track.path);
    } else {
        m_audio.setNextFile({});
    }
}

void Backend::onGaplessTransitioned() {
    finishListening(true);
    if (m_gaplessNextIndex < 0 || m_gaplessNextIndex >= m_queue.size()) {
        advanceTrack(true);
        return;
    }
    if (hasCurrentTrack() && m_gaplessNextIndex != m_currentIndex)
        m_history.append(m_queue[m_currentIndex].id);
    m_currentIndex = m_gaplessNextIndex;
    m_gaplessNextIndex = -1;
    m_settings.currentQueueItemId = m_queue[m_currentIndex].id;
    m_settings.positionSeconds = 0.0;
    m_consecutiveErrors = 0;
    recordMeasuredPlay(m_queue[m_currentIndex].track.id);
    ensureMixQueueReplenished();
    persistSettings();
    loadLyricsForCurrentTrack(true);
    syncGaplessNextTrack();
    emit playbackChanged();
    emit durationChanged();
    pushMprisStatus();
    pushMprisMetadata();
    notifyCurrentTrack();
}

void Backend::flushListeningTime() {
    if (m_listeningHistoryId <= 0 || m_savedListenedMs == m_listenedMs)
        return;
    QString error;
    if (m_database.saveListeningTime(m_listeningHistoryId, m_listenedMs, &error)) {
        const qint64 delta = m_listenedMs - m_savedListenedMs;
        m_savedListenedMs = m_listenedMs;
        if (!m_homeRecommendationsInFlight && m_homeRecommendationsState == QStringLiteral("ready")
            && m_homeRecommendations.contains(QStringLiteral("milestones"))) {
            QVariantMap milestones = m_homeRecommendations.value(QStringLiteral("milestones")).toMap();
            const qint64 previous = milestones.value(QStringLiteral("milliseconds")).toLongLong();
            const qint64 total = previous + delta;
            milestones.insert(QStringLiteral("milliseconds"), total);
            m_homeRecommendations.insert(QStringLiteral("milestones"), milestones);
            // Update the aggregate cache on every checkpoint, but only wake
            // the view when its displayed whole-minute value changes.
            if (previous / 60000 != total / 60000)
                emit homeRecommendationsChanged();
        }
    } else if (!error.isEmpty())
        setError(error);
}

void Backend::recordMeasuredPlay(qint64 trackId) {
    flushListeningTime();
    m_listenedMs = 0;
    m_savedListenedMs = 0;
    QString error;
    if (!m_database.recordPlay(trackId, &error, &m_listeningHistoryId)) {
        if (!error.isEmpty())
            setError(error);
    } else {
        emit homeHistoryChanged();
    }
}

void Backend::finishListening(bool naturalEnd, bool allowMixAdaptation) {
    if (m_listeningHistoryId <= 0)
        return;
    QString outcome;
    const double duration = m_audio.durationSeconds();
    if (!naturalEnd) {
        if (m_audio.status() == AudioEngine::Status::Playing
            || m_audio.status() == AudioEngine::Status::Paused
            || m_audio.status() == AudioEngine::Status::Buffering) {
            outcome = qualifiesAsCompleted(m_listenedMs, duration)
                          ? QStringLiteral("completed")
                          : QStringLiteral("skipped");
        }
    } else {
        if (qualifiesAsCompleted(m_listenedMs, duration))
            outcome = QStringLiteral("completed");
    }
    if (outcome.isEmpty()) {
        flushListeningTime();
    } else {
        QString error;
        if (!m_database.finishListening(m_listeningHistoryId, m_listenedMs, outcome, &error) && !error.isEmpty())
            setError(error);
    }
    if (outcome == QStringLiteral("skipped") && m_mixSession.active && hasCurrentTrack()) {
        recordMixSessionSkip(m_queue[m_currentIndex].track);
        if (allowMixAdaptation)
            adaptActiveMixTail();
    } else if (outcome == QStringLiteral("completed") && m_mixSession.active && hasCurrentTrack()) {
        recordMixSessionCompletion(m_queue[m_currentIndex].track);
    }
    m_listeningHistoryId = 0;
    m_listenedMs = 0;
    m_savedListenedMs = 0;
    emit homeHistoryChanged();
}

void Backend::clearActiveMixSession() {
    if (!m_mixSession.active)
        return;
    m_mixSession.clear();
    emit activeMixChanged();
}

void Backend::recordMixSessionSkip(const Track &track) {
    if (!m_mixSession.active)
        return;
    m_mixSession.feedback.skippedTrackIds.insert(track.id);
    if (!track.genre.isEmpty())
        m_mixSession.feedback.genreSkips[track.genre] = m_mixSession.feedback.genreSkips.value(track.genre, 0) + 1;
    const QString artistKey = MixEngine::normalizeArtistKey(track.artist);
    if (!artistKey.isEmpty())
        m_mixSession.feedback.artistSkips[artistKey] = m_mixSession.feedback.artistSkips.value(artistKey, 0) + 1;
    m_mixSession.adaptationPending = true;
}

void Backend::recordMixSessionCompletion(const Track &track) {
    if (!m_mixSession.active)
        return;
    m_mixSession.feedback.completedTrackIds.insert(track.id);
    if (!track.genre.isEmpty()) {
        m_mixSession.feedback.completedGenres[track.genre] =
            m_mixSession.feedback.completedGenres.value(track.genre, 0) + 1;
    }
    const QString artistKey = MixEngine::normalizeArtistKey(track.artist);
    if (!artistKey.isEmpty()) {
        m_mixSession.feedback.completedArtists[artistKey] =
            m_mixSession.feedback.completedArtists.value(artistKey, 0) + 1;
    }
}

void Backend::ensureMixQueueReplenished() {
    // Only Supermix runs as an endless radio station; Replay and Discover remain curated finite mixes.
    if (!m_mixSession.active || m_mixSession.kind != MixEngine::MixKind::Supermix || !hasCurrentTrack())
        return;
    const int remainingAfterCurrent = static_cast<int>(m_queue.size()) - (m_currentIndex + 1);
    if (remainingAfterCurrent > MixEngine::kMixLowWaterMark)
        return;

    QVector<qint64> recentIds;
    recentIds.reserve(m_queue.size());
    for (const QueueItem &qi : m_queue)
        recentIds.append(qi.track.id);

    ++m_mixSession.refillRound;
    const quint64 waveSeed = m_mixSession.seed ^ (m_mixSession.refillRound * UINT64_C(0x9e3779b97f4a7c15));
    QString err;
    const auto batch = m_database.generateMixContinuationBatch(
        m_mixSession.kind, QDateTime::currentSecsSinceEpoch(), waveSeed,
        recentIds, m_mixSession.feedback, MixEngine::kMixContinuationBatchSize, &err);
    if (!err.isEmpty() || batch.trackIds.isEmpty())
        return;

    const QVector<QueueItem> appended = m_database.insertQueueItems(batch.trackIds, m_queue.size(), &err);
    if (!err.isEmpty() || appended.isEmpty())
        return;

    m_queue.reserve(m_queue.size() + appended.size());
    m_unshuffledQueueOrder.reserve(m_unshuffledQueueOrder.size() + appended.size());
    for (const QueueItem &qi : appended) {
        m_queue.append(qi);
        m_unshuffledQueueOrder.append(qi.id);
    }

    m_queueModel.setItems(m_queue);
    syncGaplessNextTrack();
}

void Backend::adaptActiveMixTail() {
    if (!m_mixSession.active || !m_mixSession.adaptationPending || !hasCurrentTrack())
        return;
    m_mixSession.adaptationPending = false;
    if (m_currentIndex + 1 >= m_queue.size())
        return;

    QVector<qint64> keptIds;
    keptIds.reserve(m_currentIndex + 1);
    for (int i = 0; i <= m_currentIndex; ++i)
        keptIds.append(m_queue[i].track.id);

    QVector<qint64> tailIds;
    tailIds.reserve(m_queue.size() - (m_currentIndex + 1));
    for (int i = m_currentIndex + 1; i < m_queue.size(); ++i)
        tailIds.append(m_queue[i].track.id);

    QString err;
    const auto adaptation = m_database.adaptMixQueueTail(
        m_mixSession.kind, QDateTime::currentSecsSinceEpoch(), m_mixSession.seed,
        keptIds, tailIds, m_mixSession.feedback, &err);
    if (!err.isEmpty() || !adaptation.adapted)
        return;

    const QVector<QueueItem> newTailItems = m_database.replaceQueueTail(m_currentIndex, adaptation.newTailTrackIds, &err);
    if (!err.isEmpty())
        return;

    m_queue.resize(m_currentIndex + 1);
    m_queue.reserve(m_currentIndex + 1 + newTailItems.size());
    for (const QueueItem &qi : newTailItems)
        m_queue.append(qi);

    m_unshuffledQueueOrder.clear();
    m_unshuffledQueueOrder.reserve(m_queue.size());
    for (const QueueItem &qi : m_queue)
        m_unshuffledQueueOrder.append(qi.id);

    m_queueModel.setItems(m_queue);
    syncGaplessNextTrack();

    if (!adaptation.avoidedTopic.isEmpty() && !adaptation.preferredTopic.isEmpty()) {
        m_mixSession.adaptationNotice = tr("Adjusted mix: fewer %1 tracks, more %2")
                                            .arg(adaptation.avoidedTopic, adaptation.preferredTopic);
    } else if (!adaptation.avoidedTopic.isEmpty()) {
        m_mixSession.adaptationNotice = tr("Adjusted mix: fewer %1 tracks").arg(adaptation.avoidedTopic);
    } else {
        m_mixSession.adaptationNotice = tr("Adjusted mix based on recent skips");
    }
    setStatus(m_mixSession.adaptationNotice);
    emit activeMixChanged();
}

QString Backend::mixTitle(MixEngine::MixKind kind) const {
    switch (kind) {
    case MixEngine::MixKind::Supermix: return tr("Supermix");
    case MixEngine::MixKind::Replay: return tr("Replay Mix");
    case MixEngine::MixKind::Discover: return tr("Discover Mix");
    }
    return tr("Supermix");
}

QString Backend::mixSubtitle(MixEngine::MixKind kind) const {
    switch (kind) {
    case MixEngine::MixKind::Supermix: return tr("Favorites, momentum, and fresh picks");
    case MixEngine::MixKind::Replay: return tr("Heavy rotation and dependable repeats");
    case MixEngine::MixKind::Discover: return tr("Underplayed gems tailored to your taste");
    }
    return {};
}

QString Backend::mixReasonText(const MixEngine::MixResult &mix) const {
    if (mix.reasonKey == QStringLiteral("adapted_genre") || mix.reasonKey == QStringLiteral("adapted_artist")) {
        if (!mix.avoidedTopic.isEmpty() && !mix.preferredTopic.isEmpty())
            return tr("Shifted away from %1 toward %2 after recent skips").arg(mix.avoidedTopic, mix.preferredTopic);
        if (!mix.avoidedTopic.isEmpty())
            return tr("Shifted away from %1 after recent skips").arg(mix.avoidedTopic);
    }
    if (mix.reasonKey == QStringLiteral("supermix_genre") && !mix.primaryTopic.isEmpty())
        return tr("Built from your %1 completions, favorites, and fresh picks").arg(mix.primaryTopic);
    if (mix.reasonKey == QStringLiteral("supermix_balanced"))
        return tr("Built from your recent completions, favorites, and underplayed tracks");
    if (mix.reasonKey == QStringLiteral("replay_rotation"))
        return tr("Ranked by your recent plays, completed listens, and favorites");
    if (mix.reasonKey == QStringLiteral("discover_genre") && !mix.primaryTopic.isEmpty())
        return tr("Underplayed tracks matched to your %1 listening").arg(mix.primaryTopic);
    if (mix.reasonKey == QStringLiteral("discover_taste"))
        return tr("Underplayed tracks matched to your completed listens and favorites");
    return tr("Generated locally from your library and listening history");
}

QString Backend::mixUnlockHintText(const MixEngine::MixEligibility &e) const {
    if (e.unlockHintKey == QStringLiteral("need_tracks")) {
        const int remaining = qMax(1, e.requiredTracks - e.currentTracks);
        return tr("Add %1 more tracks to unlock (%2/%3)")
            .arg(remaining).arg(e.currentTracks).arg(e.requiredTracks);
    }
    if (e.unlockHintKey == QStringLiteral("need_listening")) {
        const int remaining = qMax(1, e.requiredSecondary - e.currentSecondary);
        return tr("Play %1 more tracks or listen for 15 min to unlock").arg(remaining);
    }
    if (e.unlockHintKey == QStringLiteral("need_played_tracks")) {
        const int remaining = qMax(1, e.requiredTracks - e.currentTracks);
        return tr("Play %1 more distinct tracks to unlock (%2/%3)")
            .arg(remaining).arg(e.currentTracks).arg(e.requiredTracks);
    }
    if (e.unlockHintKey == QStringLiteral("need_replay_depth")) {
        const int mins = static_cast<int>(e.currentListenedMs / 60000);
        return tr("Listen for 30 min (%1/30 min) or record 15 plays (%2/15) to unlock")
            .arg(mins).arg(e.currentPlays);
    }
    if (e.unlockHintKey == QStringLiteral("need_underplayed")) {
        return tr("Needs at least %1 underplayed tracks (%2/%1)")
            .arg(e.requiredSecondary).arg(e.currentSecondary);
    }
    if (e.unlockHintKey == QStringLiteral("need_taste_profile")) {
        return tr("Favorite or complete 5 tracks, or listen for 10 min to unlock");
    }
    if (e.unlockHintKey == QStringLiteral("need_more_variety")) {
        return tr("Needs more artist variety in your library to build a 10-track mix");
    }
    return tr("Keep listening to unlock this mix");
}

QVariantMap Backend::buildMixCard(const MixEngine::MixResult &mix, const QVector<Track> &tracks) const {
    QVariantList trackEntries;
    QStringList coverUrls;
    QSet<QString> seenCovers;
    QString accent;
    trackEntries.reserve(tracks.size());
    for (const Track &track : tracks) {
        const QString artUrl = track.artworkPath.isEmpty() ? QString() : QUrl::fromLocalFile(track.artworkPath).toString();
        if (!artUrl.isEmpty() && !seenCovers.contains(artUrl) && coverUrls.size() < 4) {
            seenCovers.insert(artUrl);
            coverUrls.append(artUrl);
        }
        if (accent.isEmpty() && !track.artworkAccent.isEmpty())
            accent = track.artworkAccent;
        trackEntries.append(QVariantMap{
            {QStringLiteral("id"), track.id},
            {QStringLiteral("title"), track.title},
            {QStringLiteral("artist"), track.artist},
            {QStringLiteral("album"), track.album},
            {QStringLiteral("duration"), track.durationSeconds},
            {QStringLiteral("genre"), track.genre},
            {QStringLiteral("artwork"), artUrl},
            {QStringLiteral("accent"), track.artworkAccent},
        });
    }
    return QVariantMap{
        {QStringLiteral("id"), MixEngine::mixKindId(mix.kind)},
        {QStringLiteral("title"), mixTitle(mix.kind)},
        {QStringLiteral("subtitle"), mixSubtitle(mix.kind)},
        {QStringLiteral("eligible"), mix.eligible},
        {QStringLiteral("reason"), mix.eligible ? mixReasonText(mix) : QString()},
        {QStringLiteral("unlockHint"), mix.eligible ? QString() : mixUnlockHintText(mix.eligibility)},
        {QStringLiteral("tracks"), trackEntries},
        {QStringLiteral("trackCount"), static_cast<int>(trackEntries.size())},
        {QStringLiteral("coverUrls"), coverUrls},
        {QStringLiteral("accent"), accent},
    };
}

void Backend::playMix(const QString &mixId) {
    MixEngine::MixKind kind;
    if (!MixEngine::parseMixKind(mixId, &kind)) {
        setError(tr("Unknown mix."));
        return;
    }

    QVector<qint64> trackIds;
    quint64 mixSeed = static_cast<quint64>(QDateTime::currentSecsSinceEpoch() / 86400)
                      ^ (m_mixRefreshNonces.value(mixId, 0) * UINT64_C(0x9e3779b97f4a7c15));

    for (const QVariant &entry : m_homeMixes) {
        const QVariantMap card = entry.toMap();
        if (card.value(QStringLiteral("id")).toString() == mixId) {
            if (!card.value(QStringLiteral("eligible")).toBool()) {
                setError(card.value(QStringLiteral("unlockHint")).toString());
                return;
            }
            if (card.contains(QStringLiteral("seed")))
                mixSeed = card.value(QStringLiteral("seed")).toULongLong();
            for (const QVariant &t : card.value(QStringLiteral("tracks")).toList()) {
                const qint64 tid = t.toMap().value(QStringLiteral("id")).toLongLong();
                if (tid > 0)
                    trackIds.append(tid);
            }
            break;
        }
    }

    // Fallback: compute directly if Home hasn't loaded mixes yet.
    if (trackIds.isEmpty()) {
        QString err;
        const auto res = m_database.homeMix(kind, QDateTime::currentSecsSinceEpoch(), mixSeed, {}, MixEngine::kDefaultMixTargetSize, &err);
        if (!err.isEmpty()) {
            setError(err);
            return;
        }
        if (!res.eligible || res.trackIds.isEmpty()) {
            setError(mixUnlockHintText(res.eligibility));
            return;
        }
        trackIds = res.trackIds;
    }

    QString err;
    const QVector<Track> tracks = m_database.tracksByIds(trackIds, &err);
    if (!err.isEmpty()) {
        setError(err);
        return;
    }
    if (tracks.isEmpty()) {
        setError(tr("No playable tracks are available for this mix."));
        return;
    }

    playCollection(tracks);
    if (hasCurrentTrack()) {
        m_mixSession.clear();
        m_mixSession.active = true;
        m_mixSession.mixId = mixId;
        m_mixSession.kind = kind;
        m_mixSession.seed = mixSeed;
        emit activeMixChanged();
    }
}

void Backend::refreshMix(const QString &mixId) {
    MixEngine::MixKind kind;
    if (!MixEngine::parseMixKind(mixId, &kind))
        return;
    m_mixRefreshNonces[mixId] = m_mixRefreshNonces.value(mixId, 0) + 1;
    requestHomeRecommendations();
}

qint64 Backend::saveMixAsPlaylist(const QString &mixId, const QString &name) {
    MixEngine::MixKind kind;
    if (!MixEngine::parseMixKind(mixId, &kind)) {
        setError(tr("Unknown mix."));
        return 0;
    }

    QVector<qint64> trackIds;
    for (const QVariant &entry : m_homeMixes) {
        const QVariantMap card = entry.toMap();
        if (card.value(QStringLiteral("id")).toString() == mixId) {
            if (!card.value(QStringLiteral("eligible")).toBool()) {
                setError(card.value(QStringLiteral("unlockHint")).toString());
                return 0;
            }
            for (const QVariant &t : card.value(QStringLiteral("tracks")).toList()) {
                const qint64 tid = t.toMap().value(QStringLiteral("id")).toLongLong();
                if (tid > 0)
                    trackIds.append(tid);
            }
            break;
        }
    }
    if (trackIds.isEmpty()) {
        QString err;
        const quint64 seed = static_cast<quint64>(QDateTime::currentSecsSinceEpoch() / 86400)
                             ^ (m_mixRefreshNonces.value(mixId, 0) * UINT64_C(0x9e3779b97f4a7c15));
        const auto res = m_database.homeMix(kind, QDateTime::currentSecsSinceEpoch(), seed, {}, MixEngine::kDefaultMixTargetSize, &err);
        if (!err.isEmpty() || !res.eligible || res.trackIds.isEmpty()) {
            setError(err.isEmpty() ? mixUnlockHintText(res.eligibility) : err);
            return 0;
        }
        trackIds = res.trackIds;
    }

    QString targetName = name.trimmed();
    if (targetName.isEmpty())
        targetName = mixTitle(kind);

    QString err;
    Playlist created = m_database.createPlaylist(targetName, &err);
    if (created.id <= 0 && name.trimmed().isEmpty()) {
        // Append local date if default mix name already exists as a playlist.
        const QString datedName = QStringLiteral("%1 (%2)").arg(targetName, QDate::currentDate().toString(Qt::ISODate));
        err.clear();
        created = m_database.createPlaylist(datedName, &err);
        if (created.id <= 0) {
            for (int n = 2; n <= 99 && created.id <= 0; ++n) {
                err.clear();
                created = m_database.createPlaylist(QStringLiteral("%1 (%2)").arg(datedName).arg(n), &err);
            }
        }
    }
    if (created.id <= 0) {
        setError(err.isEmpty() ? tr("Could not save mix as playlist.") : err);
        return 0;
    }

    const int added = m_database.addTracksToPlaylist(created.id, trackIds, &err);
    if (added <= 0 && !err.isEmpty()) {
        setError(err);
        return 0;
    }

    reloadPlaylistsOnly();
    setStatus(tr("Saved %1 as playlist \"%2\".").arg(mixTitle(kind), created.name));
    return created.id;
}

void Backend::pinMiniPlayerWindow() {
    if (m_useFakeAudio || qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")
        || !qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT"))
        return;
    // Wait briefly so Hyprland has mapped the newly shown Wayland surface before dispatching pin.
    QTimer::singleShot(140, this, [this] {
        // Omarchy runs Hyprland 0.57+ with Lua dispatchers; fall back to legacy dispatcher syntax if unsupported.
        auto *proc = new QProcess(this);
        connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [proc](int exitCode, QProcess::ExitStatus status) {
                    const QString out = QString::fromUtf8(proc->readAllStandardOutput())
                                        + QString::fromUtf8(proc->readAllStandardError());
                    proc->deleteLater();
                    const bool luaFailed = (status != QProcess::NormalExit || exitCode != 0
                                            || out.contains(QStringLiteral("error"), Qt::CaseInsensitive)
                                            || out.contains(QStringLiteral("Invalid dispatcher"), Qt::CaseInsensitive));
                    if (luaFailed) {
                        QProcess::startDetached(
                            QStringLiteral("hyprctl"),
                            {QStringLiteral("--batch"),
                             QStringLiteral("dispatch setfloating title:^(Omelody Mini)$; dispatch pin title:^(Omelody Mini)$")});
                    }
                });
        connect(proc, &QProcess::errorOccurred, proc, [proc](QProcess::ProcessError) {
            proc->deleteLater();
        });
        proc->start(
            QStringLiteral("hyprctl"),
            {QStringLiteral("--batch"),
             QStringLiteral("dispatch hl.dsp.window.float({ action = \"on\", window = \"title:^(Omelody Mini)$\" }) ; "
                            "dispatch hl.dsp.window.pin({ action = \"on\", window = \"title:^(Omelody Mini)$\" })")});
    });
}

bool Backend::setHomePreferences(const QVariantMap &preferences) {
    QString error;
    if (!m_database.saveHomePreferences(preferences, &error)) {
        setError(error);
        return false;
    }
    emit homePreferencesChanged();
    return true;
}

void Backend::resetHomePreferences() {
    setHomePreferences(Database::defaultHomePreferences());
}

QVariantList Backend::homeTracks(const QString &section) const {
    QVector<Track> tracks;
    if (section == QStringLiteral("recent"))
        tracks = m_database.recentlyPlayedTracks(8);
    else if (section == QStringLiteral("added"))
        tracks = m_database.recentlyAddedTracks(12);
    else if (section == QStringLiteral("discover") || section == QStringLiteral("favorites")
             || section == QStringLiteral("forgotten") || section == QStringLiteral("rotation"))
        tracks = m_database.homeRecommendationTracks(section, 24);
    QVariantList result;
    for (const Track &track : tracks) {
        result.append(QVariantMap{
            {QStringLiteral("id"), track.id},
            {QStringLiteral("title"), track.title},
            {QStringLiteral("artist"), track.artist},
            {QStringLiteral("artwork"), track.artworkPath.isEmpty() ? QString() : QUrl::fromLocalFile(track.artworkPath).toString()},
            {QStringLiteral("accent"), track.artworkAccent},
        });
    }
    return result;
}

void Backend::setHomeRecommendationsState(const QString &state) {
    if (m_homeRecommendationsState == state)
        return;
    m_homeRecommendationsState = state;
    emit homeRecommendationsStateChanged();
}

void Backend::checkHomeCalendar() {
    if (!m_homeJobDate.isValid())
        return;
    const QTimeZone zone = QTimeZone::systemTimeZone();
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (zone != m_homeJobZone
        || QDateTime::fromSecsSinceEpoch(now, zone).date() != m_homeJobDate
        || now / 86400 != m_homeJobUtcDay)
        requestHomeRecommendations();
}

void Backend::requestHomeRecommendations() {
    Q_ASSERT(QThread::currentThread() == thread());
    setHomeRecommendationsState(QStringLiteral("loading"));
    if (m_homeRecommendationsInFlight) {
        m_homeRecommendationsPending = true;
        return;
    }
    const QString path = m_database.path();
    if (path.isEmpty()) {
        setHomeRecommendationsState(QStringLiteral("error"));
        setError(tr("Could not load Home recommendations: %1").arg(tr("No database connection")), true);
        return;
    }
    m_homeRecommendationsInFlight = true;
    m_homeRecommendationsJobGeneration = m_homeRecommendationsGeneration;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const QTimeZone zone = QTimeZone::systemTimeZone();
    const QDateTime localNow = QDateTime::fromSecsSinceEpoch(now, zone);
    const qint64 historyId = m_listeningHistoryId;
    QSet<QString> visibleSections;
    for (const QVariant &entry : m_database.homePreferences().value(QStringLiteral("sections")).toList()) {
        const QVariantMap section = entry.toMap();
        if (section.value(QStringLiteral("visible")).toBool())
            visibleSections.insert(section.value(QStringLiteral("id")).toString());
    }
    m_homeJobZone = zone;
    m_homeJobDate = localNow.date();
    m_homeJobUtcDay = now / 86400;
    const quint64 dayBaseSeed = static_cast<quint64>(now / 86400);
    const quint64 supermixSeed = dayBaseSeed ^ (m_mixRefreshNonces.value(QStringLiteral("supermix"), 0) * UINT64_C(0x9e3779b97f4a7c15));
    const quint64 replaySeed = (dayBaseSeed ^ UINT64_C(0x9e3779b97f4a7c15)) ^ (m_mixRefreshNonces.value(QStringLiteral("replay"), 0) * UINT64_C(0xbf58476d1ce4e5b9));
    const quint64 discoverSeed = (dayBaseSeed ^ UINT64_C(0xbf58476d1ce4e5b9)) ^ (m_mixRefreshNonces.value(QStringLiteral("discover"), 0) * UINT64_C(0x94d049bb133111eb));
    m_homeRecommendationsWatcher.setFuture(QtConcurrent::run([path, now, localNow, zone, historyId, visibleSections,
                                                              supermixSeed, replaySeed, discoverSeed] {
        QVariantMap result;
        result.insert(QStringLiteral("_day"), now / 86400);
        result.insert(QStringLiteral("_localDate"), localNow.date());
        result.insert(QStringLiteral("_timeZone"), QString::fromUtf8(zone.id()));
        result.insert(QStringLiteral("_historyId"), historyId);
        Database database;
        QString error;
        if (!database.openReadOnly(path, &error) || !database.beginReadSnapshot(&error))
            return QVariantMap{{QStringLiteral("_error"), error}};
        if (visibleSections.contains(QStringLiteral("mixes"))) {
            const auto mixes = database.homeMixes(now, supermixSeed, replaySeed, discoverSeed,
                                                  MixEngine::kDefaultMixTargetSize, &error);
            if (!error.isEmpty())
                return QVariantMap{{QStringLiteral("_error"), error}};
            QVariantList rawMixes;
            rawMixes.reserve(mixes.size());
            const quint64 seeds[3] = {supermixSeed, replaySeed, discoverSeed};
            for (int idx = 0; idx < mixes.size(); ++idx) {
                const auto &mix = mixes[idx];
                QVector<Track> resolved;
                if (mix.eligible && !mix.trackIds.isEmpty()) {
                    resolved = database.tracksByIds(mix.trackIds, &error);
                    if (!error.isEmpty())
                        return QVariantMap{{QStringLiteral("_error"), error}};
                }
                QVariantList trackEntries;
                QStringList coverUrls;
                QSet<QString> seenCovers;
                QString accent;
                trackEntries.reserve(resolved.size());
                for (const Track &track : resolved) {
                    const QString artUrl = track.artworkPath.isEmpty() ? QString() : QUrl::fromLocalFile(track.artworkPath).toString();
                    if (!artUrl.isEmpty() && !seenCovers.contains(artUrl) && coverUrls.size() < 4) {
                        seenCovers.insert(artUrl);
                        coverUrls.append(artUrl);
                    }
                    if (accent.isEmpty() && !track.artworkAccent.isEmpty())
                        accent = track.artworkAccent;
                    trackEntries.append(QVariantMap{
                        {QStringLiteral("id"), track.id},
                        {QStringLiteral("title"), track.title},
                        {QStringLiteral("artist"), track.artist},
                        {QStringLiteral("album"), track.album},
                        {QStringLiteral("duration"), track.durationSeconds},
                        {QStringLiteral("genre"), track.genre},
                        {QStringLiteral("artwork"), artUrl},
                        {QStringLiteral("accent"), track.artworkAccent},
                    });
                }
                rawMixes.append(QVariantMap{
                    {QStringLiteral("id"), MixEngine::mixKindId(mix.kind)},
                    {QStringLiteral("eligible"), mix.eligible},
                    {QStringLiteral("reasonKey"), mix.reasonKey},
                    {QStringLiteral("primaryTopic"), mix.primaryTopic},
                    {QStringLiteral("avoidedTopic"), mix.avoidedTopic},
                    {QStringLiteral("preferredTopic"), mix.preferredTopic},
                    {QStringLiteral("currentTracks"), mix.eligibility.currentTracks},
                    {QStringLiteral("requiredTracks"), mix.eligibility.requiredTracks},
                    {QStringLiteral("currentSecondary"), mix.eligibility.currentSecondary},
                    {QStringLiteral("requiredSecondary"), mix.eligibility.requiredSecondary},
                    {QStringLiteral("currentListenedMs"), mix.eligibility.currentListenedMs},
                    {QStringLiteral("requiredListenedMs"), mix.eligibility.requiredListenedMs},
                    {QStringLiteral("currentPlays"), mix.eligibility.currentPlays},
                    {QStringLiteral("requiredPlays"), mix.eligibility.requiredPlays},
                    {QStringLiteral("unlockHintKey"), mix.eligibility.unlockHintKey},
                    {QStringLiteral("tracks"), trackEntries},
                    {QStringLiteral("coverUrls"), coverUrls},
                    {QStringLiteral("accent"), accent},
                    {QStringLiteral("seed"), idx < 3 ? seeds[idx] : supermixSeed},
                });
            }
            result.insert(QStringLiteral("_mixesRaw"), rawMixes);
        }
        if (visibleSections.contains(QStringLiteral("milestones"))) {
            result.insert(QStringLiteral("milestones"), database.listeningMilestones(&error, historyId));
            if (!error.isEmpty())
                return QVariantMap{{QStringLiteral("_error"), error}};
        }
        if (visibleSections.contains(QStringLiteral("genres"))) {
            result.insert(QStringLiteral("genres"), database.homeGenres(&error));
            if (!error.isEmpty())
                return QVariantMap{{QStringLiteral("_error"), error}};
        }
        // At most 53 distinct tracks can be displayed across all track shelves
        // (including Continue). Keep this bounded: sampled shelves probe at
        // most eight indexed rows per candidate, even in large libraries.
        for (const QString &section : {QStringLiteral("recent"), QStringLiteral("added"),
                                       QStringLiteral("favorites"), QStringLiteral("forgotten"),
                                       QStringLiteral("rotation"), QStringLiteral("discover"), QStringLiteral("dailyMix"),
                                       QStringLiteral("onThisDay")}) {
            if (!visibleSections.contains(section))
                continue;
            QVector<Track> tracks;
            if (section == QStringLiteral("recent"))
                tracks = database.recentlyPlayedTracks(53, &error);
            else if (section == QStringLiteral("added"))
                // Enough candidates to fill the shelf even if every track
                // displayed by earlier track shelves has already been seen.
                tracks = database.recentlyAddedTracks(53, &error);
            else
                tracks = database.homeRecommendationTracks(section, 53, &error, now, zone);
            if (!error.isEmpty())
                return QVariantMap{{QStringLiteral("_error"), error}};
            QVariantList entries;
            for (const Track &track : tracks)
                entries.append(QVariantMap{{"id", track.id}, {"title", track.title},
                                           {"artist", track.artist},
                                           {"artwork", track.artworkPath.isEmpty() ? QString()
                                               : QUrl::fromLocalFile(track.artworkPath).toString()},
                                           {"accent", track.artworkAccent}});
            result.insert(section, entries);
        }
        for (const QString &section : {QStringLiteral("unplayedAlbums"), QStringLiteral("favoriteAlbums"), QStringLiteral("suggestedAlbums")}) {
            if (!visibleSections.contains(section))
                continue;
            const auto albums = database.homeRecommendationAlbums(section == QStringLiteral("favoriteAlbums"), 24, &error, section == QStringLiteral("suggestedAlbums"));
            if (!error.isEmpty())
                return QVariantMap{{QStringLiteral("_error"), error}};
            QVariantList entries;
            for (const Album &album : albums)
                entries.append(QVariantMap{{"title", album.title}, {"artist", album.artist},
                                           {"artwork", album.artworkPath.isEmpty() ? QString()
                                               : QUrl::fromLocalFile(album.artworkPath).toString()},
                                           {"accent", album.artworkAccent}});
            result.insert(section, entries);
        }
        for (const QString &period : {QStringLiteral("today"), QStringLiteral("week"), QStringLiteral("month")}) {
            if (!visibleSections.contains(QStringLiteral("added")))
                break;
            const auto tracks = database.recentlyAddedTracksForPeriod(period, localNow, 53, &error);
            if (!error.isEmpty())
                return QVariantMap{{QStringLiteral("_error"), error}};
            QVariantList entries;
            for (const Track &track : tracks)
                entries.append(QVariantMap{{"id", track.id}, {"title", track.title}, {"artist", track.artist},
                    {"artwork", track.artworkPath.isEmpty() ? QString() : QUrl::fromLocalFile(track.artworkPath).toString()},
                    {"accent", track.artworkAccent}});
            result.insert(QStringLiteral("added_") + period, entries);
        }
        return result;
    }));
}

void Backend::togglePlayback() {
    if (m_audio.status() == AudioEngine::Status::Playing) {
        pausePlayback();
    } else {
        resumePlayback();
    }
}

void Backend::pausePlayback() {
    if (!hasCurrentTrack())
        return;
    QString err;
    if (!m_audio.pause(&err)) {
        setError(err);
        return;
    }
    m_settings.positionSeconds = m_audio.positionSeconds();
    persistSettings();
}

void Backend::resumePlayback() {
    if (!hasCurrentTrack()) {
        if (!m_tracksModel.tracks().isEmpty())
            playCollection(m_tracksModel.tracks());
        return;
    }
    if (m_audio.status() == AudioEngine::Status::Stopped) {
        const double resumeAt = m_resumePositionSeconds;
        m_resumePositionSeconds = 0.0;
        startCurrentTrack(resumeAt, false);
        return;
    }
    QString err;
    if (!m_audio.resume(&err))
        setError(err);
}

void Backend::stopPlayback() {
    m_audio.stop();
    m_listeningHistoryId = 0;
    m_listenedMs = 0;
    m_savedListenedMs = 0;
    m_resumePositionSeconds = 0.0;
    m_settings.positionSeconds = 0.0;
    persistSettings();
    emit playbackChanged();
    pushMprisStatus();
}

void Backend::seekPlayback(double seconds) {
    if (!hasCurrentTrack() || !std::isfinite(seconds))
        return;
    QString err;
    if (!m_audio.seek(seconds, &err)) {
        setError(err);
        return;
    }
    m_mpris.notifySeeked(static_cast<qint64>(m_audio.positionSeconds() * 1000000.0));
}

void Backend::seekRelative(double deltaSeconds) {
    if (!hasCurrentTrack() || !std::isfinite(deltaSeconds))
        return;
    seekPlayback(qMax(0.0, m_audio.positionSeconds() + deltaSeconds));
}

void Backend::setVolume(double volume) {
    if (!std::isfinite(volume))
        return;
    const double clamped = qBound(0.0, volume, 1.0);
    if (qFuzzyCompare(m_settings.volume, clamped))
        return;
    m_settings.volume = clamped;
    m_audio.setVolume(clamped);
    schedulePersistSettings();
    emit settingsChanged();
    pushMprisSettings();
}

void Backend::toggleMute() {
    m_settings.muted = !m_settings.muted;
    m_audio.setMuted(m_settings.muted);
    persistSettings();
    emit settingsChanged();
    pushMprisSettings();
}

void Backend::nextTrack() {
    if (hasCurrentTrack()
        && (m_currentIndex + 1 < m_queue.size()
            || m_settings.repeatMode == QStringLiteral("all")
            || (m_mixSession.active && m_mixSession.kind == MixEngine::MixKind::Supermix)))
        finishListening(false, true);
    m_consecutiveErrors = 0;
    advanceTrack(false);
}

void Backend::advanceTrack(bool fromEos, bool fadeInNext) {
    if (m_queue.isEmpty()) {
        stopPlayback();
        return;
    }
    if (fromEos && m_settings.repeatMode == QStringLiteral("one")) {
        startCurrentTrack(0.0, fadeInNext);
        return;
    }

    // Keep Supermix seamlessly replenished before advancing so playback never dead-ends at track 25.
    ensureMixQueueReplenished();

    int candidate = -1;
    if (m_currentIndex + 1 < m_queue.size()) {
        candidate = m_currentIndex + 1;
    } else if (m_settings.repeatMode == QStringLiteral("all")) {
        if (m_settings.shuffle && m_queue.size() > 1) {
            const qint64 justFinishedId = hasCurrentTrack() ? m_queue[m_currentIndex].id : 0;
            applyShuffleOrder(false, justFinishedId);
            m_queueModel.setItems(m_queue);
        }
        candidate = 0;
    }

    if (candidate >= 0) {
        if (hasCurrentTrack())
            m_history.append(m_queue[m_currentIndex].id);
        m_currentIndex = candidate;
        m_settings.currentQueueItemId = m_queue[m_currentIndex].id;
        m_settings.positionSeconds = 0.0;
        ensureMixQueueReplenished();
        persistSettings();
        startCurrentTrack(0.0, fadeInNext);
    } else {
        stopPlayback();
    }
}

void Backend::previousTrack() {
    if (!hasCurrentTrack())
        return;
    if (m_audio.positionSeconds() > 3.0) {
        seekPlayback(0.0);
        return;
    }

    int target = -1;
    while (!m_history.isEmpty() && target < 0) {
        const qint64 prevId = m_history.takeLast();
        for (int i = 0; i < m_queue.size(); ++i) {
            if (m_queue[i].id == prevId) {
                target = i;
                break;
            }
        }
    }
    if (target < 0 && m_currentIndex > 0)
        target = m_currentIndex - 1;

    if (target >= 0) {
        finishListening(false, false);
        m_currentIndex = target;
        m_settings.currentQueueItemId = m_queue[m_currentIndex].id;
        m_consecutiveErrors = 0;
        adaptActiveMixTail();
        persistSettings();
        startCurrentTrack();
    } else {
        seekPlayback(0.0);
    }
}

void Backend::persistQueueOrder() {
    QVector<qint64> ids;
    ids.reserve(m_queue.size());
    for (const QueueItem &qi : m_queue)
        ids.append(qi.id);
    m_database.reorderQueue(ids);
}

void Backend::applyShuffleOrder(bool keepCurrentFirst, qint64 avoidFirstId) {
    if (m_queue.size() <= 1)
        return;

    if (keepCurrentFirst && hasCurrentTrack()) {
        if (m_currentIndex > 0)
            m_queue.move(m_currentIndex, 0);
        m_currentIndex = 0;
        std::shuffle(m_queue.begin() + 1, m_queue.end(), m_rng);
    } else {
        std::shuffle(m_queue.begin(), m_queue.end(), m_rng);
        if (avoidFirstId > 0 && m_queue.first().id == avoidFirstId && m_queue.size() > 1)
            std::swap(m_queue[0], m_queue[m_queue.size() - 1]);
    }
    persistQueueOrder();
}

void Backend::restoreUnshuffledOrder() {
    if (m_queue.size() <= 1 || m_unshuffledQueueOrder.isEmpty())
        return;

    const qint64 activeId = currentQueueItemId();
    QHash<qint64, QueueItem> byId;
    byId.reserve(m_queue.size());
    for (const QueueItem &qi : m_queue)
        byId.insert(qi.id, qi);

    QVector<QueueItem> restored;
    restored.reserve(m_queue.size());
    QSet<qint64> placed;
    for (qint64 id : m_unshuffledQueueOrder) {
        auto it = byId.constFind(id);
        if (it != byId.constEnd()) {
            restored.append(it.value());
            placed.insert(id);
        }
    }
    for (const QueueItem &qi : m_queue) {
        if (!placed.contains(qi.id))
            restored.append(qi);
    }

    m_queue = std::move(restored);
    m_currentIndex = -1;
    if (activeId > 0) {
        for (int i = 0; i < m_queue.size(); ++i) {
            if (m_queue[i].id == activeId) {
                m_currentIndex = i;
                break;
            }
        }
    }
    persistQueueOrder();
}

void Backend::toggleShuffle() {
    setShuffle(!m_settings.shuffle);
}

void Backend::setShuffle(bool enabled) {
    if (m_settings.shuffle == enabled)
        return;
    m_settings.shuffle = enabled;
    if (enabled) {
        m_unshuffledQueueOrder.clear();
        m_unshuffledQueueOrder.reserve(m_queue.size());
        for (const QueueItem &qi : m_queue)
            m_unshuffledQueueOrder.append(qi.id);
        if (m_queue.size() > 1) {
            applyShuffleOrder(hasCurrentTrack());
            m_queueModel.setItems(m_queue);
        }
    } else {
        if (m_queue.size() > 1 && !m_unshuffledQueueOrder.isEmpty()) {
            restoreUnshuffledOrder();
            m_queueModel.setItems(m_queue);
        }
    }
    persistSettings();
    syncGaplessNextTrack();
    emit playbackChanged();
    emit settingsChanged();
    pushMprisSettings();
}

void Backend::cycleRepeat() {
    if (m_settings.repeatMode == QStringLiteral("off"))
        setRepeatMode(QStringLiteral("all"));
    else if (m_settings.repeatMode == QStringLiteral("all"))
        setRepeatMode(QStringLiteral("one"));
    else
        setRepeatMode(QStringLiteral("off"));
}

void Backend::setRepeatMode(const QString &mode) {
    const QString clean =
        (mode == QStringLiteral("all") || mode == QStringLiteral("one")) ? mode : QStringLiteral("off");
    if (m_settings.repeatMode == clean)
        return;
    m_settings.repeatMode = clean;
    persistSettings();
    syncGaplessNextTrack();
    emit settingsChanged();
    pushMprisSettings();
}

void Backend::setGapless(bool enabled) {
    if (m_settings.gapless == enabled)
        return;
    m_settings.gapless = enabled;
    if (enabled && m_settings.crossfadeSeconds > 0.0)
        m_settings.crossfadeSeconds = 0.0;
    m_audio.setGapless(enabled);
    m_audio.setCrossfadeSeconds(m_settings.crossfadeSeconds);
    syncGaplessNextTrack();
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setCrossfadeSeconds(double seconds) {
    const double clamped = qBound(0.0, seconds, 12.0);
    if (qFuzzyCompare(m_settings.crossfadeSeconds, clamped))
        return;
    m_settings.crossfadeSeconds = clamped;
    if (clamped > 0.1 && m_settings.gapless) {
        m_settings.gapless = false;
        m_audio.setGapless(false);
        m_audio.setNextFile({});
    }
    m_audio.setCrossfadeSeconds(clamped);
    schedulePersistSettings();
    emit audioSettingsChanged();
}

void Backend::setReplayGainMode(const QString &mode) {
    const QString clean =
        (mode == QStringLiteral("track") || mode == QStringLiteral("album")) ? mode : QStringLiteral("off");
    if (m_settings.replayGainMode == clean)
        return;
    m_settings.replayGainMode = clean;
    m_audio.setReplayGain(clean, m_settings.replayGainPreamp);
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setReplayGainPreamp(double preampDb) {
    const double clamped = qBound(-12.0, preampDb, 12.0);
    if (qFuzzyCompare(m_settings.replayGainPreamp, clamped))
        return;
    m_settings.replayGainPreamp = clamped;
    m_audio.setReplayGain(m_settings.replayGainMode, clamped);
    schedulePersistSettings();
    emit audioSettingsChanged();
}

void Backend::setEqEnabled(bool enabled) {
    if (m_settings.eqEnabled == enabled)
        return;
    m_settings.eqEnabled = enabled;
    m_audio.setEqualizer(enabled, m_settings.eqBands);
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::applyEqPreset(const QString &presetName) {
    for (const auto &preset : kEqPresets) {
        if (presetName == QLatin1String(preset.name)) {
            m_settings.eqPreset = presetName;
            m_settings.eqBands.resize(10);
            for (int i = 0; i < 10; ++i)
                m_settings.eqBands[i] = preset.bands[static_cast<size_t>(i)];
            m_audio.setEqualizer(m_settings.eqEnabled, m_settings.eqBands);
            persistSettings();
            emit audioSettingsChanged();
            return;
        }
    }
}

void Backend::setEqBand(int bandIndex, double gainDb) {
    if (bandIndex < 0 || bandIndex >= 10)
        return;
    if (m_settings.eqBands.size() != 10)
        m_settings.eqBands = QVector<double>(10, 0.0);
    const double clamped = qBound(-12.0, gainDb, 12.0);
    if (qFuzzyCompare(m_settings.eqBands[bandIndex], clamped))
        return;
    m_settings.eqBands[bandIndex] = clamped;
    m_settings.eqPreset = QStringLiteral("Custom");
    m_audio.setEqualizer(m_settings.eqEnabled, m_settings.eqBands);
    schedulePersistSettings();
    emit audioSettingsChanged();
}

void Backend::resetEqualizer() {
    applyEqPreset(QStringLiteral("Flat"));
}

void Backend::setOutputDevice(const QString &deviceId) {
    if (m_settings.outputDevice == deviceId)
        return;
    QString err;
    if (!m_audio.setOutputDevice(deviceId, &err)) {
        setError(err);
        return;
    }
    m_settings.outputDevice = deviceId;
    persistSettings();
    emit audioSettingsChanged();
    emit outputDevicesChanged();
}

void Backend::setOutputDeviceByIndex(int index) {
    const QVector<OutputDevice> devs = m_audio.outputDevices();
    if (index < 0 || index >= devs.size())
        return;
    setOutputDevice(devs[index].id);
}

void Backend::refreshOutputDevices() {
    m_audio.refreshOutputDevices();
}

void Backend::setNotificationsEnabled(bool enabled) {
    if (m_settings.notificationsEnabled == enabled)
        return;
    m_settings.notificationsEnabled = enabled;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setReducedMotion(bool reduced) {
    if (m_settings.reducedMotion == reduced)
        return;
    m_settings.reducedMotion = reduced;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setVisualizerMode(int mode) {
    const int clamped = qBound(0, mode, 10);
    if (m_settings.visualizerMode == clamped)
        return;
    m_settings.visualizerMode = clamped;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setThemeMode(const QString &mode) {
    const QString clean =
        (mode == QStringLiteral("dark") || mode == QStringLiteral("amoled") || mode == QStringLiteral("light"))
            ? mode
            : QStringLiteral("desktop");
    if (m_settings.themeMode == clean)
        return;
    m_settings.themeMode = clean;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setCustomAccent(const QString &hexColor) {
    const QString trimmed = hexColor.trimmed();
    QString validated;
    if (!trimmed.isEmpty()) {
        static const QRegularExpression hexRe(QStringLiteral(R"(^#[0-9a-fA-F]{6}$)"));
        if (!hexRe.match(trimmed).hasMatch())
            return;
        validated = trimmed.toLower();
    }
    if (m_settings.customAccent == validated)
        return;
    m_settings.customAccent = validated;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setAmbientGlow(bool enabled) {
    if (m_settings.ambientGlow == enabled)
        return;
    m_settings.ambientGlow = enabled;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setAutoFetchLyrics(bool enabled) {
    if (m_settings.autoFetchLyrics == enabled)
        return;
    m_settings.autoFetchLyrics = enabled;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setAutoFetchMissingOnLaunch(bool enabled) {
    if (m_settings.autoFetchMissingOnLaunch == enabled)
        return;
    m_settings.autoFetchMissingOnLaunch = enabled;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::completeOnboarding() {
    if (m_settings.onboardingCompleted)
        return;
    m_settings.onboardingCompleted = true;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setVisualizerPalette(const QString &palette) {
    static const QSet<QString> kAllowed = {
        QStringLiteral("auto"),   QStringLiteral("classic"), QStringLiteral("theme"),
        QStringLiteral("neon"),   QStringLiteral("sunset"),  QStringLiteral("aurora"),
        QStringLiteral("fire"),   QStringLiteral("ocean"),   QStringLiteral("rainbow"),
        QStringLiteral("custom"),
    };
    const QString clean = kAllowed.contains(palette) ? palette : QStringLiteral("auto");
    if (m_settings.visualizerPalette == clean)
        return;
    m_settings.visualizerPalette = clean;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setVisualizerCustomColor(const QString &hexColor) {
    const QString trimmed = hexColor.trimmed();
    static const QRegularExpression hexRe(QStringLiteral(R"(^#[0-9a-fA-F]{6}$)"));
    if (!hexRe.match(trimmed).hasMatch())
        return;
    const QString clean = trimmed.toLower();
    if (m_settings.visualizerCustomColor == clean && m_settings.visualizerPalette == QStringLiteral("custom"))
        return;
    m_settings.visualizerCustomColor = clean;
    m_settings.visualizerPalette = QStringLiteral("custom");
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setVisualizerSensitivity(double sensitivity) {
    const double clamped = qBound(0.4, sensitivity, 2.2);
    if (qFuzzyCompare(m_settings.visualizerSensitivity, clamped))
        return;
    m_settings.visualizerSensitivity = clamped;
    schedulePersistSettings();
    emit audioSettingsChanged();
}

void Backend::setVisualizerBarStyle(const QString &style) {
    static const QSet<QString> kAllowed = {
        QStringLiteral("bars"),
        QStringLiteral("mirror"),
        QStringLiteral("led"),
        QStringLiteral("glow"),
    };
    const QString clean = kAllowed.contains(style) ? style : QStringLiteral("bars");
    if (m_settings.visualizerBarStyle == clean)
        return;
    m_settings.visualizerBarStyle = clean;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setVisualizerPeakCaps(bool enabled) {
    if (m_settings.visualizerPeakCaps == enabled)
        return;
    m_settings.visualizerPeakCaps = enabled;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setVisualizerShowGrid(bool enabled) {
    if (m_settings.visualizerShowGrid == enabled)
        return;
    m_settings.visualizerShowGrid = enabled;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setVisualizerBloomSpin(bool enabled) {
    if (m_settings.visualizerBloomSpin == enabled)
        return;
    m_settings.visualizerBloomSpin = enabled;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::setVisualizerLyricsOverlay(bool enabled) {
    if (m_settings.visualizerLyricsOverlay == enabled)
        return;
    m_settings.visualizerLyricsOverlay = enabled;
    persistSettings();
    emit audioSettingsChanged();
}

void Backend::loadLyricsForCurrentTrack(bool allowAutoFetch) {
    if (!hasCurrentTrack()) {
        ++m_lyricsLoadGeneration;
        m_loadedLyricsTrackId = 0;
        m_lyricsFetcher.cancelSingle();
        m_lyricsModel.clear();
        return;
    }
    const Track track = m_queue[m_currentIndex].track;
    if (m_loadedLyricsTrackId == track.id && m_lyricsModel.hasLyrics()) {
        m_lyricsModel.updatePosition(positionSeconds());
        return;
    }

    const quint64 gen = ++m_lyricsLoadGeneration;
    const QString cacheDir = m_lyricsFetcher.cacheDir();

    // Fast path (<0.1ms): exact sidecar .lrc or cached LRCLIB file.
    const LoadedLyrics fast = LyricsParser::loadFastLocalOrCached(track.path, cacheDir);
    if (!fast.lines.isEmpty()) {
        m_loadedLyricsTrackId = track.id;
        m_lyricsModel.setLyrics(fast);
        m_lyricsModel.updatePosition(positionSeconds());
        return;
    }

    // Clear stale lyrics from previous track immediately, then probe embedded tags /
    // case-insensitive sidecar on a background thread so playback never stalls.
    m_loadedLyricsTrackId = 0;
    m_lyricsModel.clear();

    auto *watcher = new QFutureWatcher<LoadedLyrics>(this);
    connect(watcher, &QFutureWatcher<LoadedLyrics>::finished, this,
            [this, watcher, gen, track, cacheDir, allowAutoFetch] {
                const LoadedLyrics loaded = watcher->result();
                watcher->deleteLater();
                if (gen != m_lyricsLoadGeneration || !hasCurrentTrack() || currentTrackId() != track.id)
                    return;

                if (!loaded.lines.isEmpty()) {
                    m_loadedLyricsTrackId = track.id;
                    m_lyricsModel.setLyrics(loaded);
                    m_lyricsModel.updatePosition(positionSeconds());
                    return;
                }

                if (allowAutoFetch && m_settings.autoFetchLyrics && !m_useFakeAudio
                    && !m_lyricsTriedSession.contains(track.id)
                    && !LyricsParser::wasRecentlyUnavailable(cacheDir, track.path)) {
                    m_lyricsTriedSession.insert(track.id);
                    m_manualLyricsRequest = false;
                    m_lyricsFetcher.fetchForTrack(track);
                }
            });
    watcher->setFuture(QtConcurrent::run([path = track.path]() {
        return LyricsParser::loadSlowEmbeddedOrFallback(path);
    }));
}

void Backend::notifyCurrentTrack() {
    if (!m_settings.notificationsEnabled || !hasCurrentTrack())
        return;
    const Track &track = m_queue[m_currentIndex].track;
    m_notifier.notifyTrack(track.title, track.artist, track.album, track.artworkPath);
}

void Backend::enqueueTrack(qint64 trackId, bool playNext) {
    bool found = false;
    const Track track = m_database.trackById(trackId, &found);
    if (!found) {
        setError(tr("That track is no longer in your library."));
        return;
    }
    const int pos = playNext ? (m_currentIndex >= 0 ? m_currentIndex + 1 : 0) : static_cast<int>(m_queue.size());
    QString err;
    const qint64 qid = m_database.insertQueueItem(track.id, pos, &err);
    if (qid <= 0) {
        setError(err);
        return;
    }
    const QueueItem item{qid, track};
    m_queue.insert(pos, item);
    m_unshuffledQueueOrder.append(qid);
    if (m_currentIndex >= 0 && pos <= m_currentIndex)
        ++m_currentIndex;
    m_queueModel.insertItem(pos, item);
    syncGaplessNextTrack();
    emit playbackChanged();
    setStatus(playNext ? tr("Playing next: %1").arg(track.title) : tr("Added to queue: %1").arg(track.title));
}

void Backend::enqueueTracks(const QVariantList &trackIds, bool playNext) {
    if (trackIds.isEmpty())
        return;
    if (trackIds.size() == 1) {
        enqueueTrack(trackIds.first().toLongLong(), playNext);
        return;
    }

    QVector<qint64> ids;
    ids.reserve(trackIds.size());
    for (const QVariant &v : trackIds) {
        const qint64 trackId = v.toLongLong();
        if (trackId > 0)
            ids.append(trackId);
    }
    if (ids.isEmpty())
        return;

    const int insertPos = playNext ? (m_currentIndex >= 0 ? m_currentIndex + 1 : 0) : static_cast<int>(m_queue.size());
    QString err;
    const QVector<QueueItem> inserted = m_database.insertQueueItems(ids, insertPos, &err);
    if (!err.isEmpty())
        setError(err);
    if (inserted.isEmpty())
        return;

    for (int i = 0; i < inserted.size(); ++i) {
        m_queue.insert(insertPos + i, inserted[i]);
        m_unshuffledQueueOrder.append(inserted[i].id);
    }
    if (m_currentIndex >= 0 && insertPos <= m_currentIndex)
        m_currentIndex += static_cast<int>(inserted.size());

    m_queueModel.setItems(m_queue);
    syncGaplessNextTrack();
    emit playbackChanged();
    const int added = static_cast<int>(inserted.size());
    setStatus(playNext ? tr("Playing %Ln tracks next", "", added) : tr("Added %Ln tracks to queue", "", added));
}

void Backend::removeQueueItem(qint64 queueItemId) {
    int idx = -1;
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue[i].id == queueItemId) {
            idx = i;
            break;
        }
    }
    if (idx < 0)
        return;

    QString err;
    if (!m_database.removeQueueItem(queueItemId, &err)) {
        setError(err);
        return;
    }

    const bool wasCurrent = (idx == m_currentIndex);
    m_queue.removeAt(idx);
    m_unshuffledQueueOrder.removeAll(queueItemId);

    if (m_queue.isEmpty()) {
        m_currentIndex = -1;
        m_settings.currentQueueItemId = 0;
        m_queueModel.setItems(m_queue);
        persistSettings();
        stopPlayback();
        return;
    }

    if (wasCurrent) {
        m_currentIndex = qMin(idx, static_cast<int>(m_queue.size()) - 1);
        m_settings.currentQueueItemId = m_queue[m_currentIndex].id;
    } else if (idx < m_currentIndex) {
        --m_currentIndex;
    }
    m_queueModel.removeItemAt(idx);
    persistSettings();
    syncGaplessNextTrack();

    if (wasCurrent) {
        if (m_audio.status() == AudioEngine::Status::Playing) {
            startCurrentTrack();
        } else {
            finishListening(false);
            m_audio.stop();
            m_resumePositionSeconds = 0.0;
            m_settings.positionSeconds = 0.0;
            loadLyricsForCurrentTrack(false);
            emit playbackChanged();
            pushMprisStatus();
            pushMprisMetadata();
        }
    } else {
        emit playbackChanged();
    }
}

void Backend::moveQueueItem(qint64 queueItemId, int toIndex) {
    int from = -1;
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue[i].id == queueItemId) {
            from = i;
            break;
        }
    }
    if (from < 0)
        return;

    const int target = qBound(0, toIndex, static_cast<int>(m_queue.size()) - 1);
    if (from == target)
        return;

    QString err;
    if (!m_database.moveQueueItem(queueItemId, target, &err)) {
        setError(err);
        return;
    }

    const qint64 activeId = currentQueueItemId();
    m_queue.move(from, target);
    if (activeId > 0) {
        for (int i = 0; i < m_queue.size(); ++i) {
            if (m_queue[i].id == activeId) {
                m_currentIndex = i;
                break;
            }
        }
    }
    m_queueModel.moveItem(from, target);
    syncGaplessNextTrack();
    emit playbackChanged();
}

void Backend::clearQueue() {
    finishListening(false);
    clearActiveMixSession();
    m_audio.stop();
    m_audio.setNextFile({});
    m_gaplessNextIndex = -1;
    m_listeningHistoryId = 0;
    m_listenedMs = 0;
    m_savedListenedMs = 0;
    m_lyricsModel.clear();
    m_queue.clear();
    m_currentIndex = -1;
    m_history.clear();
    m_unshuffledQueueOrder.clear();
    m_settings.currentQueueItemId = 0;
    m_database.clearQueue(m_settings);
    m_queueModel.setItems(m_queue);
    emit playbackChanged();
    pushMprisStatus();
    pushMprisMetadata();
}

bool Backend::currentTrackInLibrary() const {
    if (currentTrackId() <= 0)
        return false;
    bool found = false;
    m_database.trackById(currentTrackId(), &found);
    return found;
}

void Backend::toggleFavorite(qint64 trackId) {
    bool nowFav = false;
    QString err;
    if (!m_database.toggleFavorite(trackId, &nowFav, &err)) {
        setError(err);
        return;
    }
    if (nowFav)
        m_favoriteIds.insert(trackId);
    else
        m_favoriteIds.remove(trackId);

    // O(N) single-row notification instead of re-querying the whole library.
    m_tracksModel.updateFavorite(trackId, nowFav);
    m_detailTracksModel.updateFavorite(trackId, nowFav);
    m_playlistTracksModel.updateFavorite(trackId, nowFav);
    m_searchTracksModel.updateFavorite(trackId, nowFav);
    m_favoritesModel.setFavoriteIds(m_favoriteIds);
    m_favoritesModel.setTracks(m_database.favoriteTracks());
    if (trackId == currentTrackId())
        pushMprisMetadata();
    emit homeHistoryChanged();
}

void Backend::setTracksFavorite(const QVariantList &trackIds, bool favorite) {
    QVector<qint64> ids;
    ids.reserve(trackIds.size());
    for (const QVariant &v : trackIds) {
        const qint64 trackId = v.toLongLong();
        if (trackId > 0 && m_favoriteIds.contains(trackId) != favorite)
            ids.append(trackId);
    }
    if (ids.isEmpty())
        return;

    QString err;
    const int changed = m_database.setTracksFavorite(ids, favorite, &err);
    if (!err.isEmpty()) {
        setError(err);
        return;
    }
    if (changed > 0) {
        for (qint64 trackId : ids) {
            if (favorite)
                m_favoriteIds.insert(trackId);
            else
                m_favoriteIds.remove(trackId);
            m_tracksModel.updateFavorite(trackId, favorite);
            m_detailTracksModel.updateFavorite(trackId, favorite);
            m_playlistTracksModel.updateFavorite(trackId, favorite);
            m_searchTracksModel.updateFavorite(trackId, favorite);
        }
        m_favoritesModel.setFavoriteIds(m_favoriteIds, false);
        m_favoritesModel.setTracks(m_database.favoriteTracks());
        emit homeHistoryChanged();
    }
}

void Backend::selectPlaylist(qint64 playlistId) {
    m_selectedPlaylistId = playlistId;
    m_selectedPlaylistName.clear();
    m_selectedPlaylistCovers.clear();
    for (const Playlist &p : m_playlistsModel.playlists()) {
        if (p.id == playlistId) {
            m_selectedPlaylistName = p.name;
            for (const QString &cp : p.coverPaths)
                m_selectedPlaylistCovers << QUrl::fromLocalFile(cp).toString();
            break;
        }
    }
    m_playlistTracksModel.setTracks(playlistId > 0 ? m_database.playlistTracks(playlistId) : QVector<Track>{});
    emit playlistSelectionChanged();
}

qint64 Backend::createPlaylist(const QString &name) {
    QString err;
    const Playlist created = m_database.createPlaylist(name, &err);
    if (created.id <= 0) {
        setError(err);
        return 0;
    }
    clearError();
    reloadPlaylistsOnly();
    selectPlaylist(created.id);
    return created.id;
}

void Backend::renamePlaylist(qint64 playlistId, const QString &name) {
    QString err;
    if (!m_database.renamePlaylist(playlistId, name, &err)) {
        setError(err);
        return;
    }
    clearError();
    reloadPlaylistsOnly();
}

void Backend::deletePlaylist(qint64 playlistId) {
    QString err;
    if (!m_database.deletePlaylist(playlistId, &err)) {
        setError(err);
        return;
    }
    if (m_selectedPlaylistId == playlistId) {
        m_selectedPlaylistId = 0;
        m_selectedPlaylistName.clear();
        m_playlistTracksModel.setTracks({});
    }
    reloadPlaylistsOnly();
}

void Backend::addToPlaylist(qint64 playlistId, qint64 trackId) {
    QString err;
    if (!m_database.addToPlaylist(playlistId, trackId, &err)) {
        setError(err);
        return;
    }
    reloadPlaylistsOnly();
    setStatus(tr("Added track to playlist"));
}

void Backend::addTracksToPlaylist(qint64 playlistId, const QVariantList &trackIds) {
    if (playlistId <= 0 || trackIds.isEmpty())
        return;
    if (trackIds.size() == 1) {
        addToPlaylist(playlistId, trackIds.first().toLongLong());
        return;
    }
    QVector<qint64> ids;
    ids.reserve(trackIds.size());
    for (const QVariant &v : trackIds) {
        const qint64 trackId = v.toLongLong();
        if (trackId > 0)
            ids.append(trackId);
    }
    QString err;
    const int added = m_database.addTracksToPlaylist(playlistId, ids, &err);
    if (!err.isEmpty())
        setError(err);
    if (added > 0) {
        reloadPlaylistsOnly();
        setStatus(tr("Added %Ln tracks to playlist", "", added));
    }
}

void Backend::removeFromPlaylist(qint64 playlistId, qint64 trackId) {
    QString err;
    if (!m_database.removeFromPlaylist(playlistId, trackId, &err)) {
        setError(err);
        return;
    }
    reloadPlaylistsOnly();
}

void Backend::movePlaylistTrack(qint64 playlistId, qint64 trackId, int toIndex) {
    QString err;
    if (!m_database.movePlaylistTrack(playlistId, trackId, toIndex, &err)) {
        setError(err);
        return;
    }
    if (m_selectedPlaylistId == playlistId)
        m_playlistTracksModel.setTracks(m_database.playlistTracks(playlistId));
}

void Backend::chooseImportPlaylist() {
    clearError();
    m_picker->chooseOpenFile(QStringLiteral("import_m3u"), tr("Import M3U playlist"));
}

QString Backend::defaultMusicDirectory() const {
    const QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    return music.isEmpty() ? QDir::homePath() : music;
}

void Backend::chooseYoutubeDestination() {
    m_choosingYoutubeDestination = true;
    m_picker->chooseDirectory(tr("Choose download folder"));
}

QString Backend::youtubeImportProgress() const {
    if (m_youtubeItemIndex > 0 && m_youtubeItemTotal >= m_youtubeItemIndex)
        return tr("Item %1 of %2 — %3").arg(m_youtubeItemIndex).arg(m_youtubeItemTotal).arg(m_youtubeImportProgress);
    return m_youtubeImportProgress;
}

void Backend::readYoutubeErrors(bool flush) {
    const QByteArray data = m_youtubeProcess.readAllStandardError();
    m_youtubeError = (m_youtubeError + QString::fromUtf8(data)).right(4096);
    m_youtubeErrorBuffer.append(data);
    if (flush && !m_youtubeErrorBuffer.endsWith('\n'))
        m_youtubeErrorBuffer.append('\n');
    int newline;
    bool changed = false;
    while ((newline = m_youtubeErrorBuffer.indexOf('\n')) >= 0) {
        const QString line = QString::fromUtf8(m_youtubeErrorBuffer.left(newline)).trimmed();
        m_youtubeErrorBuffer.remove(0, newline + 1);
        if (line.contains(QStringLiteral("ERROR:"), Qt::CaseInsensitive) && m_youtubeFailures.size() < 200) {
            m_youtubeFailures.append(line.left(1000));
            changed = true;
        }
    }
    // Bound a malformed or unterminated downloader line.
    if (m_youtubeErrorBuffer.size() > 65536)
        m_youtubeErrorBuffer = m_youtubeErrorBuffer.right(65536);
    if (changed)
        emit youtubeImportChanged();
}

void Backend::readYoutubeOutput() {
    m_youtubeOutput += m_youtubeProcess.readAllStandardOutput();
    int newline;
    while ((newline = m_youtubeOutput.indexOf('\n')) >= 0) {
        const QByteArray line = m_youtubeOutput.left(newline).trimmed();
        m_youtubeOutput.remove(0, newline + 1);
        if (line.startsWith("OMED_ITEM:")) {
            const auto doc = QJsonDocument::fromJson("[" + line.mid(10) + "]");
            const auto values = doc.array();
            const int index = values.size() == 2 && values.at(0).isDouble() ? values.at(0).toInt() : 0;
            const int total = values.size() == 2 && values.at(1).isDouble() ? values.at(1).toInt() : 0;
            m_youtubeItemIndex = index > 0 && total >= index ? index : 0;
            m_youtubeItemTotal = m_youtubeItemIndex ? total : 0;
            m_youtubeImportProgress = tr("Starting download…");
            emit youtubeImportChanged();
        } else if (line.startsWith("OMED_PATH:")) {
            const auto doc = QJsonDocument::fromJson("[" + line.mid(10) + "]");
            if (doc.isArray() && doc.array().size() == 1 && doc.array().at(0).isString()) {
                const QFileInfo file(doc.array().at(0).toString());
                const QString canonical = file.canonicalFilePath();
                if (!canonical.isEmpty() && file.isFile()
                    && QFileInfo(canonical).absolutePath() == m_youtubeFolder
                    && LibraryScanner::isSupportedExtension(canonical))
                    m_youtubePaths.append(canonical);
            }
        } else if (!line.isEmpty()) {
            m_youtubeImportProgress = QString::fromUtf8(line).right(300);
            emit youtubeImportChanged();
        }
    }
    if (m_youtubeOutput.size() > 65536)
        m_youtubeOutput.clear();
}

void Backend::importYoutubePlaylist(const QString &url, const QString &name, const QString &directory,
                                    const QString &type) {
    if (m_youtubeImporting)
        return;
    const QUrl parsed(url.trimmed(), QUrl::StrictMode);
    const QString host = parsed.host().toLower();
    if (!parsed.isValid() || parsed.scheme() != QStringLiteral("https")
        || (host != QStringLiteral("youtube.com") && host != QStringLiteral("www.youtube.com")
            && host != QStringLiteral("music.youtube.com") && host != QStringLiteral("m.youtube.com")
            && host != QStringLiteral("youtu.be") && host != QStringLiteral("www.youtu.be"))
        || !parsed.userInfo().isEmpty() || parsed.port() != -1) {
        setError(tr("Enter an HTTPS YouTube video, album, or playlist URL."));
        return;
    }
    const QString trimmedName = name.trimmed();
    const QFileInfo parentInfo(directory.trimmed());
    if (type != QStringLiteral("songs") && type != QStringLiteral("playlist")) {
        setError(tr("Choose a valid import type."));
        return;
    }
    if (type == QStringLiteral("playlist")
        && QUrlQuery(parsed).queryItemValue(QStringLiteral("list")).isEmpty()) {
        setError(tr("Enter a YouTube URL containing a list ID to create a playlist."));
        return;
    }
    if (!parentInfo.isDir() || !parentInfo.isWritable()) {
        setError(tr("Choose an existing writable download folder."));
        return;
    }
    const QString executable = QStandardPaths::findExecutable(QStringLiteral("yt-dlp"));
    if (executable.isEmpty() || QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty()) {
        setError(tr("YouTube import requires yt-dlp and ffmpeg to be installed."));
        return;
    }
    const QString folder = parentInfo.canonicalFilePath();
    if (folder.isEmpty()) {
        setError(tr("Choose an existing writable download folder."));
        return;
    }
    clearError();
    m_youtubeFolder = folder;
    m_youtubeName = trimmedName.isEmpty() ? tr("Imported playlist") : trimmedName;
    m_youtubeType = type;
    m_youtubeCanceled = false;
    m_youtubeFailed = false;
    m_youtubePaths.clear();
    m_youtubeError.clear();
    m_youtubeErrorBuffer.clear();
    m_youtubeFailures.clear();
    m_youtubeOutput.clear();
    m_youtubeItemIndex = 0;
    m_youtubeItemTotal = 0;
    m_youtubeImporting = true;
    m_youtubeImportProgress = tr("Starting download…");
    emit youtubeImportChanged();
    m_youtubeProcess.start(executable, {
        QStringLiteral("--ignore-config"), QStringLiteral("--no-cache-dir"),
        QStringLiteral("--yes-playlist"), QStringLiteral("--ignore-errors"),
        QStringLiteral("--no-overwrites"), QStringLiteral("--newline"), QStringLiteral("--progress"),
        QStringLiteral("--extract-audio"), QStringLiteral("--audio-format"), QStringLiteral("mp3"),
        QStringLiteral("--embed-metadata"),
        QStringLiteral("--print"), QStringLiteral("before_dl:OMED_ITEM:%(playlist_index)j,%(playlist_count)j"),
        QStringLiteral("--print"), QStringLiteral("after_move:OMED_PATH:%(filepath)j"),
        QStringLiteral("-o"), QDir(folder).filePath(QStringLiteral("%(title).160B [%(id)s].%(ext)s")),
        QStringLiteral("--"), parsed.toString(QUrl::FullyEncoded)
    });
}

void Backend::cancelYoutubeImport() {
    if (m_youtubeImporting && m_youtubeProcess.state() != QProcess::NotRunning) {
        m_youtubeCanceled = true;
        m_youtubeItemIndex = 0;
        m_youtubeItemTotal = 0;
        m_youtubeImportProgress = tr("Stopping download…");
        emit youtubeImportChanged();
#ifdef Q_OS_UNIX
        const auto pid = m_youtubeProcess.processId();
        if (pid > 0)
            ::kill(-static_cast<pid_t>(pid), SIGKILL);
#endif
        m_youtubeProcess.kill();
    }
}

void Backend::finishYoutubeScan(const ScanOutcome &outcome, const QString &error) {
    m_youtubeImporting = false;
    m_youtubeImportProgress.clear();
    emit youtubeImportChanged();
    if (!error.isEmpty())
        return;
    QSet<QString> scanned;
    for (const Track &track : outcome.tracks)
        scanned.insert(track.path);
    QVector<qint64> ids;
    for (const QString &path : m_youtubePaths) {
        if (!scanned.contains(path))
            continue;
        bool found = false;
        const Track indexed = m_database.trackByPath(path, &found);
        if (found)
            ids.append(indexed.id);
    }
    if (ids.isEmpty()) {
        setError(tr("No downloaded tracks could be imported. Files are in %1").arg(m_youtubeFolder));
        return;
    }
    if (m_youtubeType != QStringLiteral("playlist")) {
        setStatus(tr("Imported %Ln tracks into your library", "", static_cast<int>(ids.size())));
        if (m_youtubeCanceled)
            setError(tr("Download canceled; completed tracks were imported. Files are in %1").arg(m_youtubeFolder));
        else if (m_youtubeFailed)
            setError(tr("Some downloads failed; completed tracks were imported. Files are in %1").arg(m_youtubeFolder));
        return;
    }
    QString err;
    Playlist playlist = m_database.createPlaylist(m_youtubeName, &err);
    for (int suffix = 2; playlist.id <= 0 && suffix <= 50; ++suffix) {
        err.clear();
        playlist = m_database.createPlaylist(QStringLiteral("%1 (%2)").arg(m_youtubeName).arg(suffix), &err);
    }
    if (playlist.id <= 0) {
        setError(tr("Tracks were indexed, but the playlist could not be created: %1").arg(err));
        return;
    }
    const int added = m_database.addTracksToPlaylist(playlist.id, ids, &err);
    if (added == 0) {
        m_database.deletePlaylist(playlist.id);
        setError(tr("Could not add downloaded tracks to the playlist: %1").arg(err));
        return;
    }
    reloadPlaylistsOnly();
    selectPlaylist(playlist.id);
    setStatus(tr("Imported %Ln tracks into playlist", "", added));
    if (!err.isEmpty())
        setError(tr("Could not add all tracks: %1").arg(err));
    else if (m_youtubeCanceled)
        setError(tr("Download canceled; completed tracks were imported. Files are in %1").arg(m_youtubeFolder));
    else if (m_youtubeFailed)
        setError(tr("Some downloads failed; completed tracks were imported. Files are in %1").arg(m_youtubeFolder));
}

void Backend::importPlaylistFile(const QString &filePath) {
    if (filePath.trimmed().isEmpty())
        return;
    const M3uImportReport report = PlaylistIO::importM3u8(filePath, m_database);
    if (!report.ok) {
        setError(report.error);
        return;
    }
    clearError();
    reloadPlaylistsOnly();
    selectPlaylist(report.playlistId);
    setStatus(tr("Imported %Ln tracks into playlist", "", report.imported));
    if (report.missing > 0)
        setError(tr("%Ln playlist entries were not found in your library", "", report.missing));
}

void Backend::chooseExportPlaylist(qint64 playlistId) {
    if (playlistId <= 0)
        return;
    clearError();
    m_pendingExportPlaylistId = playlistId;
    QString base = m_selectedPlaylistName.trimmed();
    QString sanitized;
    sanitized.reserve(base.size());
    for (const QChar c : base) {
        if (c.unicode() < 0x20 || c == QChar(0x7f))
            continue;
        if (c == QLatin1Char('/') || c == QLatin1Char('\\'))
            sanitized.append(QLatin1Char('_'));
        else
            sanitized.append(c);
    }
    while (sanitized.startsWith(QLatin1Char('.')))
        sanitized.remove(0, 1);
    if (sanitized.isEmpty())
        sanitized = QStringLiteral("playlist");
    m_picker->chooseSaveFile(QStringLiteral("export_m3u"), tr("Export M3U8 playlist"),
                             sanitized + QStringLiteral(".m3u8"));
}

void Backend::exportPlaylistFile(qint64 playlistId, const QString &filePath) {
    if (playlistId <= 0 || filePath.trimmed().isEmpty())
        return;
    const QVector<Track> tracks = m_database.playlistTracks(playlistId);
    QString err;
    if (!PlaylistIO::exportM3u8(filePath, tracks, &err)) {
        setError(err);
        return;
    }
    clearError();
    setStatus(tr("Exported playlist to %1").arg(QFileInfo(filePath).fileName()));
}

void Backend::persistSettings() {
    m_settingsSaveTimer.stop();
    m_database.saveSettings(m_settings);
}

void Backend::schedulePersistSettings() {
    m_settingsSaveTimer.start();
}

QNetworkAccessManager *Backend::sharedNetwork() {
    if (!m_sharedNetwork)
        m_sharedNetwork = std::make_unique<QNetworkAccessManager>();
    return m_sharedNetwork.get();
}

void Backend::setStatus(const QString &message) {
    m_statusMessage = message;
    emit messagesChanged();
}

void Backend::setError(const QString &message, bool homeOwned) {
    m_errorMessage = message;
    m_errorIsHomeOwned = homeOwned;
    m_errorIsGroupingOwned = false;
    emit messagesChanged();
}

void Backend::clearError() {
    m_errorIsHomeOwned = false;
    m_errorIsGroupingOwned = false;
    if (m_errorMessage.isEmpty())
        return;
    m_errorMessage.clear();
    emit messagesChanged();
}

void Backend::pushMprisStatus() {
    QString s = QStringLiteral("Stopped");
    if (m_audio.status() == AudioEngine::Status::Playing || m_audio.status() == AudioEngine::Status::Buffering)
        s = QStringLiteral("Playing");
    else if (m_audio.status() == AudioEngine::Status::Paused)
        s = QStringLiteral("Paused");
    m_mpris.notifyPropertiesChanged({{QStringLiteral("PlaybackStatus"), s}});
}

void Backend::pushMprisMetadata() {
    m_mpris.notifyPropertiesChanged({{QStringLiteral("Metadata"), mprisMetadata()}});
}

void Backend::pushMprisSettings() {
    QString loop = QStringLiteral("None");
    if (m_settings.repeatMode == QStringLiteral("one"))
        loop = QStringLiteral("Track");
    else if (m_settings.repeatMode == QStringLiteral("all"))
        loop = QStringLiteral("Playlist");

    m_mpris.notifyPropertiesChanged({
        {QStringLiteral("Volume"), m_settings.muted ? 0.0 : m_settings.volume},
        {QStringLiteral("Shuffle"), m_settings.shuffle},
        {QStringLiteral("LoopStatus"), loop},
    });
}
