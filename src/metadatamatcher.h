#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QSet>
#include <QString>
#include <QUrl>
#include <QVector>

#include <functional>
#include <memory>

#include "database.h"
#include "models.h"
#include "scanner.h"

class QNetworkAccessManager;
class QNetworkReply;

struct TrackMatchHint {
    QString artist;
    QString title;
};

struct TrackMetadataCandidate {
    QString title;
    QString artist;
    QString albumArtist;
    QString album;
    int year = 0;
    int trackNumber = 0;
    int durationSeconds = -1;
    QString artworkUrl;
};

struct MetadataMatchReport {
    int considered = 0;
    int matched = 0;
    int unavailable = 0;
    int failed = 0;
};

// Links untagged / "Unknown album" tracks to their real album, album artist,
// year, track number, and high-res cover art using Deezer Track + iTunes Song
// search with strict duration verification. Never modifies source audio files.
class MetadataMatcher : public QObject {
    Q_OBJECT

public:
    MetadataMatcher(Database &database, ArtworkCache &cache, QObject *parent = nullptr);
    ~MetadataMatcher() override;

    void setNetworkProvider(std::function<QNetworkAccessManager *()> provider);

    bool running() const { return m_running; }
    int progressCurrent() const { return m_progressCurrent; }
    int progressTotal() const { return m_progressTotal; }

    void startBatch(bool unattendedBackground = false);
    void matchSingleTrack(const Track &track);
    void cancel();

    // Testable pure helpers
    static TrackMatchHint extractSearchHint(const Track &track);
    static double scoreCandidate(const Track &wanted, const TrackMatchHint &hint,
                                 const TrackMetadataCandidate &cand);

signals:
    void progressChanged();
    void finished(const MetadataMatchReport &report, bool canceled);

private:
    QNetworkAccessManager &network();
    void startTracks(QVector<Track> tracks);
    void pumpQueue();
    void completeOne();
    void finishRun(bool wasCanceled);

    void queryDeezerTrack(const Track &track, const TrackMatchHint &hint);
    void queryItunesTrack(const Track &track, const TrackMatchHint &hint);
    void applyCandidate(const Track &track, const TrackMetadataCandidate &cand);

    Database &m_database;
    ArtworkCache &m_cache;
    std::function<QNetworkAccessManager *()> m_networkProvider;
    std::unique_ptr<QNetworkAccessManager> m_ownedNetwork;

    bool m_running = false;
    bool m_cancelRequested = false;
    QVector<Track> m_pending;
    int m_nextIndex = 0;
    int m_inFlight = 0;
    int m_progressCurrent = 0;
    int m_progressTotal = 0;
    MetadataMatchReport m_report;
    QSet<QNetworkReply *> m_activeReplies;
    QSet<QFutureWatcher<ArtworkResult> *> m_activeWatchers;
};
