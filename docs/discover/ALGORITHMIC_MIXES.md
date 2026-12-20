# Local Algorithmic Home Mixes (Discover Mix, Replay Mix, Supermix)

This document specifies the next planned desktop feature slice: **100% local, offline, explainable algorithmic mixes** on the Home page, inspired by YouTube Music's **Supermix**, **Replay Mix**, and **Discover Mix**, with honest minimum-data eligibility gates and **skip-aware live genre steering**.

All rules align with [product vision](../VISION.md), [data limits](RECOMMENDATION_DATA.md), [playback outcomes](PLAYBACK_OUTCOMES.md), and [measured listening time](LISTENING_TIME.md).

---

## 1. Product Contract & Guardrails

- **100% offline & private:** Uses only local SQLite library metadata (`tracks`, `favorites`, `play_history`, `library_exclusions`). No network calls, accounts, telemetry, or AI downloads.
- **Honest eligibility:** Mixes require minimum track counts and minimum listening history/time before unlocking. Never fabricate personalized mixes when data is too thin; show a clear, honest progress hint instead.
- **Explainable:** Every mix displays a short, truthful reason (e.g., *"Built from your recent completions and favorites"* or *"Shifted away from Country after recent skips"*).
- **Queue & file safety:** Browsing or refreshing Home **never** modifies the active queue or current playback. Clicking **Play** on a mix intentionally starts that mix; audio files and listening metrics are never modified or reset.
- **Exclusions & unknown data:** Always exclude `library_exclusions` before scoring and limits. Unknown (`NULL`) outcomes are **not** skips; unknown legacy `listened_ms` is **not** zero; empty `genre` tags are never guessed from titles or filenames.

---

## 2. Mix Definitions & Eligibility Gates

Default target size: **25 tracks** per mix (clamped to available eligible tracks, minimum 10 to render a playable mix).

### A. Supermix
A balanced daily/session blend of reliable favorites, current momentum, and fresh picks.
- **Eligibility gate:**
  - `>= 15` non-excluded tracks in library, **AND**
  - (`>= 5` distinct played tracks **OR** `>= 15` minutes of measured listening time `SUM(listened_ms) >= 900,000`).
- **Track blend (target 25):**
  - **~40% Core / Comfort:** Favorites and high-completion tracks (`outcome = 'completed'`, low recent skip ratio).
  - **~35% Current Momentum:** Tracks played in the last 30 days (recency-weighted) plus unplayed/other tracks by artists or exact genres completed recently.
  - **~25% Discovery / Rediscovery:** Underplayed (`play_count <= 2`) or forgotten favorites (`last_played_at < now - 30d`) matching positive-affinity artists/genres.
- **Diversity:** Max 2 tracks per artist; never two consecutive tracks by the same artist.

### B. Replay Mix
Heavy rotation and dependable repeat listens.
- **Eligibility gate:**
  - `>= 10` distinct played tracks, **AND**
  - (`>= 30` minutes of measured listening time `SUM(listened_ms) >= 1,800,000` **OR** `>= 15` total recorded plays in `play_history` so legacy pre-duration history still qualifies).
- **Ranking:**
  - Recency-weighted play score: plays in last 30d (`×3.0`), 31–90d (`×1.5`), >90d (`×0.5`).
  - Multipliers/adjustments: `+1.5` per `completed` event, `+2.0` if favorited, `-1.25` per `skipped` event in last 30d.
- **Diversity:** Max 3 tracks per artist; no back-to-back same-artist tracks.

### C. Discover Mix
Underplayed and long-unheard tracks tailored to the user's listening taste.
- **Eligibility gate:**
  - `>= 25` non-excluded tracks in library, **AND**
  - `>= 10` underplayed tracks (`play_count <= 2`), **AND**
  - (`>= 10` minutes of measured listening time **OR** `>= 5` completed/favorited tracks to establish a taste profile).
- **Candidate pool:** Non-excluded tracks with `play_count <= 2` or `last_played_at < now - 90d`.
- **Ranking:**
  - ~80% taste-affinity candidates scored by affinity to the user's top completed/favorited **exact genres** and **artists** (down-ranking high-skip genres/artists).
  - ~20% exploration wildcards (seeded per day / refresh) to surface neglected corners of the collection.
- **Diversity:** Max 2 tracks per artist; prefer distinct genres/artists across the first 10 tracks.

---

## 3. Skip-Aware Adaptive Genre Steering

Two-layer design — strictly read-only against historical tables, with live in-memory session adaptation while a mix is playing:

### Layer 1: Historical Affinity (90-Day Rolling Window)
Computed in C++ from `play_history` joined to `tracks` (non-excluded):
- Per exact stored `genre` (when non-empty) and per `artist`:
  - `completed` outcome: `+1.0`
  - `skipped` outcome: `-0.75`
  - `NULL` (unclassified/legacy) outcome: `0.0` (never treated as a skip)
  - Favorite track baseline: `+0.5`
- Apply conservative smoothing (`score / (events + 3.0)`) so a single accidental skip never permanently banishes a genre or artist.

### Layer 2: Live Session Skip Adaptation (`MixSessionContext` on `Backend`)
Active only when playback was started from an algorithmic mix (`Backend::playMix(mixId)`), and cleared when the user plays a different album/playlist/search or clears the queue:
- Tracks in memory:
  - `activeMixId` (`"supermix" | "replay" | "discover"`)
  - `sessionGenreSkips`: `QHash<QString, int>` (exact stored genre -> skip count this session)
  - `sessionArtistSkips`: `QHash<QString, int>`
  - `skippedTrackIds`: `QSet<qint64>`
- **Trigger:** When `Backend` classifies a play as `skipped` (using existing `PLAYBACK_OUTCOMES.md` rules: manual Next / track switch, **not** stop, quit, seek, or natural EOS):
  1. Increment `sessionGenreSkips[track.genre]` (if `track.genre` is non-empty) and `sessionArtistSkips[track.artist]`.
  2. When a genre reaches **`>= 2` skips** in the current mix session (or an artist reaches `>= 2` skips when genre is empty):
     - Re-score and replace **only the unplayed tail** of the active queue (`index > m_currentIndex`, preserving the currently playing track and already-played items).
     - Filter out remaining unplayed tracks in the skipped genre(s) (or skipped artist if genre-less) and substitute top-scoring non-excluded candidates from the user's preferred genres (positive historical affinity, zero session skips, not already in queue).
     - Preserve queue persistence (`replaceQueue` / `insertQueueItems` or targeted tail update) and `syncGaplessNextTrack()`.
     - Surface a brief, transparent adaptation notice (e.g., *"Adjusted mix: fewer Country tracks, more Rock"*) and expose the active adaptation reason to the UI.
  3. **Fallback for untagged libraries:** If tracks lack `genre` tags, steer on `artist` and `year`/decade proximity rather than fabricating genres.

---

## 4. Phased Implementation Plan

### Slice 1 — Pure Mix Engine & Benchmarks (`src/mixengine.{h,cpp}`)
- Pure C++17 module taking a caller-owned read-only `sqlite3 *` snapshot, `nowSeconds`, `seed`, and optional `MixSessionFeedback` (zero QML/GUI dependencies).
- Implement `evaluateEligibility()`, `generateMix(MixKind, ...)`, and `adaptQueueTail(...)`.
- Add comprehensive unit tests + 10k-track / 200k-play benchmark in `tests/home_recommendations_tests.cpp` (or dedicated `mix_engine_tests`):
  - Minimum track & listen-time eligibility gates (including legacy play-count fallback).
  - `library_exclusions` filtering before scoring/limits.
  - Unknown (`NULL`) outcomes never treated as skips.
  - Skip-aware steering: skipping 2 Country tracks shifts remaining tail toward preferred genres; untagged fallback steers by artist.
  - Artist diversity caps & no consecutive same-artist tracks.
  - Performance target: `< 30 ms` median per mix at 10k tracks / 200k plays on `openReadOnly()`.

### Slice 2 — Backend Integration & Live Session Steering (`src/backend.{h,cpp}`)
- Compute mix summaries & track lists on `Backend`'s existing background Home worker (`openReadOnly()`, only when the Home Mixes section is visible).
- Expose `homeMixes` (`QVariantList` with `id`, `title`, `subtitle`, `reason`, `eligible`, `unlockHint`, `coverUrls`, `tracks`), `playMix(mixId)`, `refreshMix(mixId)`, and `saveMixAsPlaylist(mixId, name)`.
- Hook `MixSessionContext` into `Backend`'s skip-classification path (`finishListening` / `nextTrack` / `playQueueItem`) so skipping tracks inside an active mix dynamically adapts the unplayed tail and emits a subtle status notice.
- Add backend integration tests verifying queue preservation on Home browse, live tail adaptation on skips, gapless sync, and exclusion/busy-guard safety.

### Slice 3 — Home UI, Preview Drawer & EN/DA Localization (`src/HomeView.qml`, `src/i18n/{en,da}.json`)
- Add a **"Made for you"** mixes shelf to `HomeView.qml` (registered in `home_preferences` so users can show/hide, pin, and reorder it like any other Home section).
- Design crisp mix cards using `PlaylistCollage` (4-cover mosaic) + title + concise explanation + direct Play button + Preview modal/sheet (inspect track list, see why it was built, refresh, or save as a standard playlist).
- Show clean locked/progress cards when a mix hasn't met its minimum track or listen-time threshold yet.
- Ensure keyboard navigation (`Tab`/`Enter`/`Space`), WCAG AA contrast across `desktop`/`dark`/`amoled`/`light`/custom accents, reduced-motion compliance, zero QML warnings, synchronized EN/DA translations, and offscreen UI tests.
