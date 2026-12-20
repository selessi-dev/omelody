# Desktop feedback work plan

This plan records user feedback and proposed slices, not permission to delete
files, reset metrics, or infer missing metadata. The user wants tested changes
installed automatically, without interrupting active imports. Review each slice
with the user.

## 1. Desktop feedback fixes (merged on `main`)

The user approved and merged the desktop feedback fixes onto `main` (`29920b4`):

- Home refresh stability (keeps existing shelves visible while refreshing)
- Faster discrete mouse-wheel scrolling, themed overflow scrollbars on track
  lists and album/artist grids, and browsing-position preservation during
  library refreshes
- Collapsible icon-only sidebar with centered collapsed branding
- YouTube playlist import item progress and in-memory downloader error report
- Readable track context-menu labels with pointer cursor and hover feedback
- Paused player-bar spectrum settling to a static baseline

**Remaining checks:**

- Visually confirm the paused player-bar ribbon in the actual desktop theme.
- Revisit real-device mouse-wheel speed if scrolling still feels slow.
- Do not merge preserved experiments accidentally (see [handoff](HANDOFF.md)).

## 2. Album and artist grouping (first slice merged on `main`)

**Problem:** Missing album-artist tags can split one album into separate cards
for each track artist or featured collaboration. Artist spelling, variants,
featured performers, and special editions can also clutter browsing.

- **Merged on `main` (schema 16; `main` is now at schema 17):** library-only album-artist overrides for
  selected tracks with preview and restore, plus conservative on-demand
  **Find split albums** suggestions with streamlined explicit review and
  approval. Audio files, original track credits, active queue, playlists,
  favorites, and listening history are preserved. See
  [album grouping](ALBUM_GROUPING.md).
- **Remaining follow-up (separate design slices):**
  - Artist-alias deduplication and reliable edition identities (matching album
    titles and artist strings are not proof of identical editions or artists).
  - Broader split-album patterns beyond `Main artist, Guest`, if warranted after
    real-library review, while avoiding silent string stripping or automatic
    merges.
  - Ensure any future identity model includes migration, rescan, ambiguity,
    large-library, and interaction tests across album/artist views, search,
    queue creation, and Home.

## 3. Safe track removal (merged on `main`: `662a051`, `c479fe4`, `a08cd95`)

Shipped on `main` (schema 17 `library_exclusions`, `HideTrackDialog.qml`, `HiddenTracksDialog.qml`, and optional Desktop Trash):

- Confirmation dialog with **Also move the audio file to Trash** unchecked by default for single and multi-track selections.
- Durable path-based `library_exclusions` so rescans do not re-add hidden tracks, with restoration and availability states (`available`, `missing_file`, `no_source`).
- Preserves queue entries, playback, playlists, Favorites, and listening history; refuses symlinks and path-change races; never silently hides a track whose Trash move failed. See [reversible library exclusions](LIBRARY_EXCLUSIONS.md).

## 4. Trustworthy listening signals and metadata

- Review and test observed time, starts, skips, seeks, pause/resume, buffering,
  gapless, crossfade, restart and failure paths with isolated fixtures.
- Preserve historical data and unknown legacy durations; test migrations.
  The user permits discussion of resetting their own metrics for testing, but
  requires explicit confirmation and this must never be shipped to end users.
- Assess real-library metadata coverage with consent and without publishing
  private track lists. Document missing/ambiguous signals and conservative
  fallbacks. See [recommendation data](discover/RECOMMENDATION_DATA.md).

## 5. Local algorithmic playlists and Home (next planned slice)

- **Spec & phased plan:** See [Local Algorithmic Home Mixes](discover/ALGORITHMIC_MIXES.md) for the full design of **Supermix**, **Replay Mix**, and **Discover Mix** with minimum track/listen-time eligibility gates and **skip-aware live genre steering** (shifting the unplayed queue tail away from skipped genres toward preferred genres, with artist fallback for untagged tracks).
- Keep every mix 100% offline, explainable, non-destructive (browsing Home never modifies the queue), and profiled on 10k-track / 200k-play histories before shipping.
- Explore an inviting Home hero combining Continue Listening, artwork and a
  mini-player or subtle visualizer; ensure clear play/pause, keyboard access,
  reduced motion, responsive layouts, and no surprise playback.

## 6. Import reporting follow-up

The current report shows up to 200 downloader error lines in memory, until the
next import or app exit. Errors may contain IDs or private links; some failures
may have no useful title. If the user wants persistent history, design retention,
privacy, clear/delete controls and failure limits explicitly before storing it.

## 7. Playback favorites and context actions (merged on `main`: `83cc7a6`)

Shipped on `main`: direct favorite/unfavorite toggle and consistent right-click context actions on the bottom player bar and Now Playing pane, synchronized across playback, library, and Home with keyboard access and safe handling of missing/hidden tracks.

## 8. Library management and duplicate review (merged on `main`: `e814a6a`, `c479fe4`, `a08cd95`)

Shipped on `main`: grouped duplicate review with differentiating metadata, transparent keep suggestions, opt-in cancellable off-UI-thread SHA-256 verification, atomic bulk library-only hide, optional reversible Desktop Trash (off by default), and a unified Library Management area bringing together Split albums, Duplicate review, and Hidden tracks.
