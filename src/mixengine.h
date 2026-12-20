#pragma once

#include <QHash>
#include <QSet>
#include <QString>
#include <QVector>
#include <QtGlobal>

struct sqlite3;

namespace MixEngine {

enum class MixKind {
    Supermix,
    Replay,
    Discover
};

struct MixEligibility {
    MixKind kind = MixKind::Supermix;
    bool eligible = false;
    int currentTracks = 0;
    int requiredTracks = 0;
    int currentSecondary = 0;
    int requiredSecondary = 0;
    qint64 currentListenedMs = 0;
    qint64 requiredListenedMs = 0;
    int currentPlays = 0;
    int requiredPlays = 0;
    QString unlockHintKey;
};

struct SessionFeedback {
    // Exact stored genre string (non-empty) -> skip count in current session.
    QHash<QString, int> genreSkips;
    // Trimmed, case-folded artist key (non-empty) -> skip count in current session.
    QHash<QString, int> artistSkips;
    QSet<qint64> skippedTrackIds;
};

struct MixResult {
    MixKind kind = MixKind::Supermix;
    bool eligible = false;
    MixEligibility eligibility;
    QVector<qint64> trackIds;
    QString reasonKey;
    QString primaryTopic;
    QString avoidedTopic;
    QString preferredTopic;
};

struct TailAdaptationResult {
    QVector<qint64> newTailTrackIds;
    bool adapted = false;
    QString avoidedTopic;
    QString preferredTopic;
    bool steeredByArtist = false;
};

constexpr int kDefaultMixTargetSize = 25;
constexpr int kMinPlayableMixSize = 10;
constexpr int kSessionSkipThreshold = 2;

QString mixKindId(MixKind kind);
bool parseMixKind(const QString &id, MixKind *out);
QString normalizeArtistKey(const QString &artist);

// Evaluates eligibility for all mixes (Supermix, Replay, Discover) on a caller-owned sqlite3*.
QVector<MixEligibility> evaluateEligibility(sqlite3 *db, qint64 nowSeconds, QString *error = nullptr);
MixEligibility evaluateMixEligibility(sqlite3 *db, MixKind kind, qint64 nowSeconds, QString *error = nullptr);

// Generates a single mix (up to targetSize tracks, default 25).
MixResult generateMix(sqlite3 *db, MixKind kind, qint64 nowSeconds, quint64 seed,
                      const SessionFeedback &feedback = {}, int targetSize = kDefaultMixTargetSize,
                      QString *error = nullptr);

// Generates all three mixes (Supermix, Replay, Discover) from a single read pass over db.
QVector<MixResult> generateAllMixes(sqlite3 *db, qint64 nowSeconds, quint64 seed,
                                    const SessionFeedback &feedback = {},
                                    int targetSize = kDefaultMixTargetSize,
                                    QString *error = nullptr);

// Re-scores and replaces only the unplayed tail of an active mix queue when session skips
// trigger adaptive steering (>= 2 skips for a genre, or >= 2 skips for an artist when genre is empty).
TailAdaptationResult adaptQueueTail(sqlite3 *db, MixKind kind, qint64 nowSeconds, quint64 seed,
                                    const QVector<qint64> &keptTrackIds,
                                    const QVector<qint64> &currentTailTrackIds,
                                    const SessionFeedback &feedback,
                                    QString *error = nullptr);

} // namespace MixEngine
