#include "artworkfetcher.h"

#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>
#include <QUrlQuery>
#include <QtConcurrent>

#include "database.h"
#include "netguard.h"
#include "scanner.h"

namespace {

QStringList significantWords(const QString &text) {
    static const QSet<QString> kStop = {
        QStringLiteral("the"), QStringLiteral("a"), QStringLiteral("an"), QStringLiteral("of"),
    };
    static const QRegularExpression nonWord(QStringLiteral(R"([^\p{L}\p{N}]+)"));
    const QStringList raw = text.toLower().split(nonWord, Qt::SkipEmptyParts);
    QStringList out;
    for (const QString &w : raw) {
        if (!kStop.contains(w) || raw.size() <= 2)
            out << w;
    }
    return out;
}

double wordOverlap(const QString &a, const QString &b) {
    const QStringList wa = significantWords(a);
    const QStringList wb = significantWords(b);
    if (wa.isEmpty() || wb.isEmpty())
        return 0.0;
    const QSet<QString> setA(wa.begin(), wa.end());
    const QSet<QString> setB(wb.begin(), wb.end());
    int shared = 0;
    for (const QString &w : setA) {
        if (setB.contains(w))
            ++shared;
    }
    const int minLen = qMin(setA.size(), setB.size());
    const int maxLen = qMax(setA.size(), setB.size());
    if (minLen == 0)
        return 0.0;
    // Blend containment and Jaccard so "Chronicle: 20 Greatest Hits" matches "Chronicle: The 20 Greatest Hits".
    return 0.65 * (static_cast<double>(shared) / minLen) + 0.35 * (static_cast<double>(shared) / maxLen);
}

} // namespace

ArtworkFetcher::ArtworkFetcher(Database &database, ArtworkCache &cache, QObject *parent)
    : QObject(parent), m_database(database), m_cache(cache) {}

ArtworkFetcher::~ArtworkFetcher() {
    m_cancelRequested = true;
    const auto watchers = m_activeWatchers;
    m_activeWatchers.clear();
    for (auto *watcher : watchers) {
        if (!watcher)
            continue;
        watcher->disconnect(this);
        if (watcher->isRunning())
            watcher->waitForFinished();
    }
}

void ArtworkFetcher::setNetworkProvider(std::function<QNetworkAccessManager *()> provider) {
    m_networkProvider = std::move(provider);
}

QNetworkAccessManager &ArtworkFetcher::network() {
    if (m_networkProvider) {
        if (QNetworkAccessManager *shared = m_networkProvider())
            return *shared;
    }
    if (!m_ownedNetwork)
        m_ownedNetwork = std::make_unique<QNetworkAccessManager>();
    return *m_ownedNetwork;
}

QString ArtworkFetcher::normalizedKey(const QString &value) {
    QString out;
    out.reserve(value.size());
    for (const QChar c : value) {
        if (c.isLetterOrNumber())
            out.append(c.toLower());
    }
    // Preserve punctuation-only titles like "?" by returning trimmed lowercase.
    if (out.isEmpty())
        return value.trimmed().toLower();
    return out;
}

QString ArtworkFetcher::primaryArtist(const QString &artist) {
    QString s = artist.trimmed();
    if (s.isEmpty())
        return s;

    // Split on comma/semicolon lists first (e.g. "XXXTENTACION, Trippie Redd" -> "XXXTENTACION").
    static const QRegularExpression listSep(QStringLiteral(R"(\s*[,;/]\s*)"));
    const int commaIdx = s.indexOf(listSep);
    if (commaIdx > 0)
        s = s.left(commaIdx).trimmed();

    // Strip featured credits ("feat.", "ft.", "featuring", "with").
    static const QRegularExpression featSep(QStringLiteral(R"(\s+(?:feat\.?|ft\.?|featuring)\s+.*$)"),
                                            QRegularExpression::CaseInsensitiveOption);
    s.remove(featSep);
    return s.trimmed();
}

QString ArtworkFetcher::cleanAlbumTitle(const QString &title) {
    QString s = title.trimmed();
    // Strip trailing parenthetical/bracket edition or feature tags.
    static const QRegularExpression trailingMeta(
        QStringLiteral(R"(\s*[\(\[]\s*(?:feat\.?|ft\.?|deluxe|super deluxe|expanded|remaster|explicit|clean|bonus|anniversary|edition|single|ep|version)[^\)\]]*[\)\]]\s*$)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression trailingSuffix(QStringLiteral(R"(\s*-\s*(?:single|ep)\s*$)"),
                                                   QRegularExpression::CaseInsensitiveOption);
    for (int i = 0; i < 4; ++i) {
        const QString before = s;
        s.remove(trailingSuffix);
        s.remove(trailingMeta);
        s = s.trimmed();
        if (s == before)
            break;
    }
    return s.trimmed();
}

double ArtworkFetcher::matchScore(const QString &wantedTitle, const QString &wantedArtist,
                                  const QString &candTitle, const QString &candArtist) {
    const QString wArtistFull = normalizedKey(wantedArtist);
    const QString wArtistPrim = normalizedKey(primaryArtist(wantedArtist));
    const QString cArtistFull = normalizedKey(candArtist);
    const QString cArtistPrim = normalizedKey(primaryArtist(candArtist));

    double artistScore = 0.0;
    if (cArtistFull == wArtistFull || cArtistFull == wArtistPrim || cArtistPrim == wArtistPrim) {
        artistScore = 1.0;
    } else if (!wArtistPrim.isEmpty() && !cArtistPrim.isEmpty()
               && (cArtistFull.contains(wArtistPrim) || wArtistFull.contains(cArtistPrim))) {
        artistScore = 0.85;
    } else if (wordOverlap(primaryArtist(wantedArtist), primaryArtist(candArtist)) >= 0.75) {
        artistScore = 0.78;
    }
    if (artistScore < 0.70)
        return 0.0;

    const QString wTitleRaw = normalizedKey(wantedTitle);
    const QString wTitleClean = normalizedKey(cleanAlbumTitle(wantedTitle));
    const QString cTitleRaw = normalizedKey(candTitle);
    const QString cTitleClean = normalizedKey(cleanAlbumTitle(candTitle));

    double titleScore = 0.0;
    if (cTitleRaw == wTitleRaw) {
        titleScore = 1.0;
    } else if (!wTitleClean.isEmpty() && (cTitleClean == wTitleClean || cTitleRaw == wTitleClean)) {
        titleScore = 0.94;
    } else if (wTitleClean.size() >= 3 && cTitleClean.size() >= 3
               && (cTitleClean.contains(wTitleClean) || wTitleClean.contains(cTitleClean))) {
        const double lenRatio = static_cast<double>(qMin(wTitleClean.size(), cTitleClean.size()))
                                / static_cast<double>(qMax(wTitleClean.size(), cTitleClean.size()));
        if (lenRatio >= 0.55)
            titleScore = 0.80 + 0.12 * lenRatio;
    } else {
        const double overlap = wordOverlap(cleanAlbumTitle(wantedTitle), cleanAlbumTitle(candTitle));
        if (overlap >= 0.72)
            titleScore = overlap * 0.90;
    }

    if (titleScore < 0.65)
        return 0.0;
    return artistScore * 0.45 + titleScore * 0.55;
}

void ArtworkFetcher::start() {
    if (m_running)
        return;

    const QVector<Album> missing = m_database.albumsMissingArtwork();
    m_report = ArtworkFetchReport{};
    m_report.limited = missing.size() > kMaxLookupsPerRun;

    m_pending.clear();
    const int count = qMin(static_cast<int>(missing.size()), kMaxLookupsPerRun);
    m_pending.reserve(count);
    for (int i = 0; i < count; ++i)
        m_pending.append(missing[i]);

    m_nextIndex = 0;
    m_inFlight = 0;
    m_progressCurrent = 0;
    m_progressTotal = static_cast<int>(m_pending.size());
    m_cancelRequested = false;
    m_running = true;
    emit progressChanged();
    pumpQueue();
}

void ArtworkFetcher::cancel() {
    if (!m_running)
        return;
    m_cancelRequested = true;
    const QList<QNetworkReply *> replies = m_activeReplies.values();
    for (QNetworkReply *reply : replies)
        reply->abort();
    if (m_inFlight == 0)
        finishRun(true);
}

void ArtworkFetcher::finishRun(bool wasCanceled) {
    if (!m_running)
        return;
    m_running = false;
    m_cancelRequested = false;
    m_activeReplies.clear();
    m_inFlight = 0;
    emit progressChanged();
    emit finished(m_report, wasCanceled);
}

void ArtworkFetcher::completeOne() {
    --m_inFlight;
    ++m_progressCurrent;
    emit progressChanged();
    if (m_cancelRequested) {
        if (m_inFlight <= 0)
            finishRun(true);
        return;
    }
    pumpQueue();
}

void ArtworkFetcher::pumpQueue() {
    if (m_cancelRequested) {
        if (m_inFlight <= 0)
            finishRun(true);
        return;
    }

    while (m_inFlight < kConcurrency && m_nextIndex < m_pending.size()) {
        const Album album = m_pending[m_nextIndex++];
        if (album.title == QStringLiteral("Unknown album") || album.artist == QStringLiteral("Unknown artist")) {
            ++m_report.unavailable;
            ++m_progressCurrent;
            continue;
        }
        ++m_report.considered;
        ++m_inFlight;
        lookupAlbum(album);
    }

    emit progressChanged();
    if (m_inFlight == 0 && m_nextIndex >= m_pending.size())
        finishRun(false);
}

void ArtworkFetcher::lookupAlbum(const Album &album) {
    queryDeezerAlbum(album);
}

void ArtworkFetcher::queryItunesAlbum(const Album &album) {
    const QString artist = primaryArtist(album.artist);
    const QString title = cleanAlbumTitle(album.title);
    const QString searchTerm = artist + QLatin1Char(' ') + (title.isEmpty() ? album.title : title);

    QUrl url(QStringLiteral("https://itunes.apple.com/search"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("term"), searchTerm);
    query.addQueryItem(QStringLiteral("entity"), QStringLiteral("album"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("15"));
    url.setQuery(query);

    QNetworkRequest req = NetGuard::prepareRequest(url, 9000);

    QNetworkReply *reply = network().get(req);
    NetGuard::enforceRedirectPolicy(reply, [](const QUrl &u) {
        return NetGuard::isAllowedApiUrl(u, {QStringLiteral("itunes.apple.com")});
    });
    NetGuard::enforceResponseSizeCap(reply, NetGuard::kMaxJsonResponseBytes);
    m_activeReplies.insert(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, album] {
        m_activeReplies.remove(reply);
        reply->deleteLater();
        if (m_cancelRequested) {
            completeOne();
            return;
        }

        QString bestUrl;
        double bestScore = 0.0;
        if (reply->error() == QNetworkReply::NoError) {
            bool overflow = false;
            const QByteArray payload = NetGuard::readBounded(reply, NetGuard::kMaxJsonResponseBytes, &overflow);
            const QJsonArray results =
                overflow ? QJsonArray{}
                         : QJsonDocument::fromJson(payload).object().value(QStringLiteral("results")).toArray();
            for (const QJsonValue &val : results) {
                const QJsonObject item = val.toObject();
                const QString candTitle = item.value(QStringLiteral("collectionName")).toString();
                const QString candArtist = item.value(QStringLiteral("artistName")).toString();
                const QString artUrl = item.value(QStringLiteral("artworkUrl100")).toString();
                if (artUrl.isEmpty())
                    continue;
                const double score = matchScore(album.title, album.artist, candTitle, candArtist);
                if (score > bestScore) {
                    bestScore = score;
                    bestUrl = artUrl;
                }
            }
        }

        if (!bestUrl.isEmpty()) {
            bestUrl.replace(QStringLiteral("100x100bb"), QStringLiteral("600x600bb"));
            downloadCover(album, QUrl(bestUrl), 2 /* fallback to iTunes song */);
        } else {
            queryItunesSong(album);
        }
    });
}

void ArtworkFetcher::queryDeezerAlbum(const Album &album) {
    if (m_cancelRequested) {
        completeOne();
        return;
    }

    const QString artist = primaryArtist(album.artist);
    const QString title = cleanAlbumTitle(album.title);
    const QString term = artist + QLatin1Char(' ') + (title.isEmpty() ? album.title : title);

    QUrl url(QStringLiteral("https://api.deezer.com/search/album"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), term);
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("12"));
    url.setQuery(query);

    QNetworkRequest req = NetGuard::prepareRequest(url, 9000);

    QNetworkReply *reply = network().get(req);
    NetGuard::enforceRedirectPolicy(reply, [](const QUrl &u) {
        return NetGuard::isAllowedApiUrl(u, {QStringLiteral("api.deezer.com")});
    });
    NetGuard::enforceResponseSizeCap(reply, NetGuard::kMaxJsonResponseBytes);
    m_activeReplies.insert(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, album] {
        m_activeReplies.remove(reply);
        reply->deleteLater();
        if (m_cancelRequested) {
            completeOne();
            return;
        }

        QString bestUrl;
        double bestScore = 0.0;
        if (reply->error() == QNetworkReply::NoError) {
            bool overflow = false;
            const QByteArray payload = NetGuard::readBounded(reply, NetGuard::kMaxJsonResponseBytes, &overflow);
            const QJsonArray data =
                overflow ? QJsonArray{}
                         : QJsonDocument::fromJson(payload).object().value(QStringLiteral("data")).toArray();
            for (const QJsonValue &val : data) {
                const QJsonObject item = val.toObject();
                const QString candTitle = item.value(QStringLiteral("title")).toString();
                const QString candArtist =
                    item.value(QStringLiteral("artist")).toObject().value(QStringLiteral("name")).toString();
                QString artUrl = item.value(QStringLiteral("cover_xl")).toString();
                if (artUrl.isEmpty())
                    artUrl = item.value(QStringLiteral("cover_big")).toString();
                if (artUrl.isEmpty())
                    continue;
                const double score = matchScore(album.title, album.artist, candTitle, candArtist);
                if (score > bestScore) {
                    bestScore = score;
                    bestUrl = artUrl;
                }
            }
        }

        if (!bestUrl.isEmpty()) {
            downloadCover(album, QUrl(bestUrl), 1 /* fallback to iTunes album */);
        } else {
            queryItunesAlbum(album);
        }
    });
}

void ArtworkFetcher::queryItunesSong(const Album &album) {
    if (m_cancelRequested) {
        completeOne();
        return;
    }

    const QString artist = primaryArtist(album.artist);
    const QString title = cleanAlbumTitle(album.title);
    const QString searchTerm = artist + QLatin1Char(' ') + (title.isEmpty() ? album.title : title);

    QUrl url(QStringLiteral("https://itunes.apple.com/search"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("term"), searchTerm);
    query.addQueryItem(QStringLiteral("entity"), QStringLiteral("song"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("15"));
    url.setQuery(query);

    QNetworkRequest req = NetGuard::prepareRequest(url, 9000);

    QNetworkReply *reply = network().get(req);
    NetGuard::enforceRedirectPolicy(reply, [](const QUrl &u) {
        return NetGuard::isAllowedApiUrl(u, {QStringLiteral("itunes.apple.com")});
    });
    NetGuard::enforceResponseSizeCap(reply, NetGuard::kMaxJsonResponseBytes);
    m_activeReplies.insert(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, album] {
        m_activeReplies.remove(reply);
        reply->deleteLater();
        if (m_cancelRequested) {
            completeOne();
            return;
        }

        QString bestUrl;
        double bestScore = 0.0;
        if (reply->error() == QNetworkReply::NoError) {
            bool overflow = false;
            const QByteArray payload = NetGuard::readBounded(reply, NetGuard::kMaxJsonResponseBytes, &overflow);
            const QJsonArray results =
                overflow ? QJsonArray{}
                         : QJsonDocument::fromJson(payload).object().value(QStringLiteral("results")).toArray();
            for (const QJsonValue &val : results) {
                const QJsonObject item = val.toObject();
                const QString candAlbum = item.value(QStringLiteral("collectionName")).toString();
                const QString candTrack = item.value(QStringLiteral("trackName")).toString();
                const QString candArtist = item.value(QStringLiteral("artistName")).toString();
                const QString artUrl = item.value(QStringLiteral("artworkUrl100")).toString();
                if (artUrl.isEmpty())
                    continue;
                const double s1 = matchScore(album.title, album.artist, candAlbum, candArtist);
                const double s2 = matchScore(album.title, album.artist, candTrack, candArtist);
                const double score = qMax(s1, s2);
                if (score > bestScore) {
                    bestScore = score;
                    bestUrl = artUrl;
                }
            }
        }

        if (!bestUrl.isEmpty()) {
            bestUrl.replace(QStringLiteral("100x100bb"), QStringLiteral("600x600bb"));
            downloadCover(album, QUrl(bestUrl), 0);
        } else {
            ++m_report.unavailable;
            completeOne();
        }
    });
}

void ArtworkFetcher::downloadCover(const Album &album, const QUrl &imageUrl, int fallbackStage) {
    if (m_cancelRequested) {
        completeOne();
        return;
    }

    if (!NetGuard::isSafeArtworkUrl(imageUrl)) {
        if (fallbackStage == 1) {
            queryItunesAlbum(album);
            return;
        }
        if (fallbackStage == 2) {
            queryItunesSong(album);
            return;
        }
        ++m_report.failed;
        completeOne();
        return;
    }

    QNetworkRequest req = NetGuard::prepareRequest(imageUrl, 10000);

    QNetworkReply *reply = network().get(req);
    NetGuard::enforceRedirectPolicy(reply, [](const QUrl &u) { return NetGuard::isSafeArtworkUrl(u); });
    NetGuard::enforceResponseSizeCap(reply, NetGuard::kMaxArtworkResponseBytes);
    m_activeReplies.insert(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, album, fallbackStage] {
        m_activeReplies.remove(reply);
        reply->deleteLater();
        if (m_cancelRequested) {
            completeOne();
            return;
        }

        if (reply->error() != QNetworkReply::NoError) {
            if (fallbackStage == 1) {
                queryItunesAlbum(album);
                return;
            }
            if (fallbackStage == 2) {
                queryItunesSong(album);
                return;
            }
            ++m_report.failed;
            completeOne();
            return;
        }

        const QString contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString();
        bool overflow = false;
        const QByteArray rawBytes = NetGuard::readBounded(reply, NetGuard::kMaxArtworkResponseBytes, &overflow);
        if (overflow || rawBytes.isEmpty()) {
            if (fallbackStage == 1) {
                queryItunesAlbum(album);
                return;
            }
            if (fallbackStage == 2) {
                queryItunesSong(album);
                return;
            }
            ++m_report.failed;
            completeOne();
            return;
        }

        // Decode, downscale, compute accent, and save JPEG off the GUI thread.
        auto *watcher = new QFutureWatcher<ArtworkResult>(this);
        m_activeWatchers.insert(watcher);
        connect(watcher, &QFutureWatcher<ArtworkResult>::finished, this, [this, watcher, album, fallbackStage] {
            m_activeWatchers.remove(watcher);
            const ArtworkResult art = watcher->result();
            watcher->deleteLater();
            if (m_cancelRequested || !m_running) {
                completeOne();
                return;
            }
            if (art.path.isEmpty()) {
                if (fallbackStage == 1) {
                    queryItunesAlbum(album);
                    return;
                }
                if (fallbackStage == 2) {
                    queryItunesSong(album);
                    return;
                }
                ++m_report.failed;
            } else if (m_database.setAlbumArtwork(album.title, album.artist, art.path, art.accent)) {
                ++m_report.downloaded;
            } else {
                ++m_report.failed;
            }
            completeOne();
        });
        watcher->setFuture(QtConcurrent::run([cache = &m_cache, rawBytes, contentType]() {
            return cache->storeRemote(rawBytes, contentType);
        }));
    });
}
