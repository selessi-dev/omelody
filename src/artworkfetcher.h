#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVector>

#include <functional>
#include <memory>

#include "models.h"
#include "scanner.h"

class Database;
class QNetworkAccessManager;
class QNetworkReply;

// Explicit, user-triggered concurrent artwork lookup across iTunes Album Search,
// Deezer Public API, and iTunes Song Search (for singles). Normal scans, watches,
// and playback stay 100% offline.
class ArtworkFetcher : public QObject {
    Q_OBJECT

public:
    explicit ArtworkFetcher(Database &database, ArtworkCache &cache, QObject *parent = nullptr);
    ~ArtworkFetcher() override;

    void setNetworkProvider(std::function<QNetworkAccessManager *()> provider);

    bool running() const { return m_running; }
    int progressCurrent() const { return m_progressCurrent; }
    int progressTotal() const { return m_progressTotal; }
    void start();
    void cancel();

    static QString normalizedKey(const QString &value);
    static QString primaryArtist(const QString &artist);
    static QString cleanAlbumTitle(const QString &title);
    static double matchScore(const QString &wantedTitle, const QString &wantedArtist,
                             const QString &candTitle, const QString &candArtist);

signals:
    void progressChanged();
    void finished(const ArtworkFetchReport &report, bool canceled);

private:
    QNetworkAccessManager &network();
    void pumpQueue();
    void lookupAlbum(const Album &album);
    void queryItunesAlbum(const Album &album);
    void queryDeezerAlbum(const Album &album);
    void queryItunesSong(const Album &album);
    void downloadCover(const Album &album, const QUrl &imageUrl, int fallbackStage);
    void completeOne();
    void finishRun(bool wasCanceled);

    static constexpr int kMaxLookupsPerRun = 500;
    static constexpr int kConcurrency = 6;

    Database &m_database;
    ArtworkCache &m_cache;
    std::function<QNetworkAccessManager *()> m_networkProvider;
    std::unique_ptr<QNetworkAccessManager> m_ownedNetwork;
    QSet<QNetworkReply *> m_activeReplies;
    QSet<QFutureWatcher<ArtworkResult> *> m_activeWatchers;
    QVector<Album> m_pending;
    int m_nextIndex = 0;
    int m_inFlight = 0;
    int m_progressCurrent = 0;
    int m_progressTotal = 0;
    bool m_running = false;
    bool m_cancelRequested = false;
    ArtworkFetchReport m_report;
};
