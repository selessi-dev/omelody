# Omelody desktop handoff

This is a stopping-point guide for the next contributor or agent, not a request
to begin a particular feature without the user's input. Start with the
[product vision](VISION.md) and [prioritized roadmap](../ROADMAP.md).

## Active work: `feat/algorithmic-home-mixes` — Local Algorithmic Home Mixes complete & tested

All 3 planned slices of **Local Algorithmic Home Mixes** (Supermix, Replay Mix, Discover Mix + skip-aware live genre/artist steering) are implemented, tested, and committed on branch `feat/algorithmic-home-mixes` (branched off `main` at `d34e869`):

- **Slice 1 — Pure Mix Engine & Benchmarks (`7feeb8d`)**:
  - Added pure C++17 `MixEngine` (`src/mixengine.{h,cpp}`) operating on caller-owned read-only `sqlite3 *` snapshots with zero QML/GUI dependencies.
  - Implemented honest minimum-track and listen-time eligibility gates (with legacy play-count fallback), `library_exclusions` pre-filtering, Layer 1 90-day smoothed affinity (`completed` +1.0, `skipped` -0.75, `NULL` 0.0, favorite +0.5), artist diversity caps (max 2 for Supermix/Discover, max 3 for Replay, zero consecutive same-artist), and Layer 2 `adaptQueueTail()` skip-aware genre steering (with artist + decade fallback for untagged libraries).
  - Added standalone `mix_engine_tests` CTest executable (`tests/mix_engine_tests.cpp`) including a 10,000-track / 200,000-play `openReadOnly()` benchmark (**10.62 ms/mix** median in batch, 30.57 ms single cold pass).
- **Slice 2 — Backend Integration & Live Session Steering (`b0bd9e9`)**:
  - Registered `"mixes"` in `home_preferences` (default-visible, customizable/pinnable/reorderable, backward-compatible migration) and added `Database::homeMixes`, `homeMix`, `adaptMixQueueTail`, `tracksByIds`, and atomic `replaceQueueTail`.
  - Computed mixes on `Backend`'s background read-only Home worker only when `"mixes"` is visible, exposing `homeMixes`, `activeMixId`, `activeMixAdaptation`, `playMix()`, `refreshMix()`, and `saveMixAsPlaylist()`.
  - Hooked `MixSessionContext` into `Backend`'s skip-classification path (`finishListening` / `nextTrack` / `previousTrack` / `playQueueItem`) to live-adapt only the unplayed queue tail (`index > m_currentIndex`), sync gapless playback, and surface transparent adaptation notices.
  - Added `algorithmicHomeMixesAndLiveSkipSteering` Backend integration test.
- **Slice 3 — Home UI, Preview Sheet & EN/DA Localization (`7dad0ce`)**:
  - Added **"Made for you"** mixes shelf to `src/HomeView.qml` using `PlaylistCollage` (4-cover mosaic), truthful explainable reasons, locked progress cards when below threshold, active playing/adaptation indicators, keyboard focus rings, and a modal Mix Preview sheet (inspect tracks, refresh without mutating queue, save as playlist, or play) wired into `Main.qml`'s `anyModalOpen`.
  - Synchronized all new EN/DA strings in `src/i18n/{en,da}.json` (629/629 parity) and added offscreen UI test `homeMixesUiCardsAndPreviewSheet` with zero QML warnings.
- **Verification:** `./bin/test` passes 100% (`omelody_tests` 80/80, `home_recommendations_tests`, `mix_engine_tests`).

See the full specification:
- [Local Algorithmic Home Mixes spec](discover/ALGORITHMIC_MIXES.md)
- [Playback outcomes](discover/PLAYBACK_OUTCOMES.md) (schema 13 `completed`/`skipped` semantics)
- [Data available for local mixes](discover/RECOMMENDATION_DATA.md)
- [Local Home recommendations](discover/HOME_RECOMMENDATIONS.md)

## Recently shipped on `main` (`d3ab35a`, schema 17)

- **Comprehensive Audit Report & Docs Reconciliation (`505545c`, `b95cb7e`)**:
  - Added [AUDIT_REPORT.md](AUDIT_REPORT.md) with Security, Bugs/Concurrency/i18n, Performance (10k/50k measured baselines), Git/Packaging/CI, Maintainability, and Styling/UX findings + before/after validation.
  - Reconciled `DESKTOP_WORK_PLAN.md`, `LIBRARY_EXCLUSIONS.md`, `ALBUM_GROUPING.md`, `README.md`, and `HANDOFF.md`.
- **Security, Concurrency, Modal Shortcuts & DA i18n Hardening (`99c7d76`)**:
  - `NetGuard` `UserVerifiedRedirectPolicy` + `enforceRedirectPolicy()`, `Backend::~Backend()` `pid > 0` guard, async `QFutureWatcher` destructor cleanup, sidecar/scanner/M3U symlink & canonical containment, `ROLLBACK` on failed `COMMIT`, and `Database::open()` cleanup.
  - `AudioEngine` `m_playbackGeneration` guard on queued GStreamer bus messages, `removeSource()` / paused `removeQueueItem()` / `clearQueue()` / `miniWindow.onClosing` / `Mpris::Raise()` & `OpenUri()` / iterative missing-file skipping / `createPlaylist()` return ID / centralized `anyModalOpen`.
  - Synchronized all 32 missing Danish YouTube import strings (`da.json` 589/589 parity) + automated `i18nCatalogParityAndSecurityGuards` CTest.
- **Measured Performance Optimizations (`4352247`)**:
  - Pre-aggregated `play_history` in heavy rotation (**-42% to -45%** latency at 10k/50k tracks), bounded `onThisDayIds()` by `MIN(played_at)`, added perf pragmas to `Database::openReadOnly()`, removed `NOT EXISTS` pre-count in `allTracks()`, gated full `VisualizerView` on `backend.playing`, added O(1) `m_rowById` in `TrackListModel` and O(1) JS selection lookup + `cacheBuffer: 640`.
- **Dedicated Library Management Sidebar Tab (`11cfdb2`)**:
  - Moved Split albums, Duplicate review (with opt-in SHA-256 verification and Trash safety), and Hidden tracks into [LibraryManagementView.qml](../src/LibraryManagementView.qml) (`currentView = 6`, shortcut `6`, expanded + collapsed 64px icon-rail support, hidden count badge) and removed the 3 cluttered pills from the All Songs toolbar.
- **Styling, WCAG Contrast, CoverArt Clip Fix & Refreshed Screenshots (`a509969`, `d3ab35a`)**:
  - Fixed WCAG 2.1 luminance for `appAccentForeground` and AA-verified `mutedColor`, added keyboard focus rings (`SleekButton`, `SleekIconButton`, `SleekSlider`, `EqualizerPanel`), fixed dialog card clipping and semantic red error colors, fixed `CoverArt.qml` / `playerBar` offscreen icon bleed, and refreshed all 4 README/site screenshots (`docs/{library,albums,lyrics,stats}.png`).

## Previously completed on `main` (`a08cd95`, schema 17)

All planned slices of **Library Management & Safe Track Removal** are
implemented, tested, merged on `main`, and pushed to `origin/main`:

- **Reversible library exclusions & Hidden tracks (`662a051`)**:
  - Schema 17 `library_exclusions` table, full read-path exclusion audit across
    library views, search, genres, recent/most-played/added, and all Home
    shelves (filtered before grouping and limits) while preserving aggregate
    listening metrics, queue, playback, playlists, and Favorites.
  - Dedicated `HideTrackDialog.qml` and `HiddenTracksDialog.qml` with explicit
    availability states (`available`, `missing_file`, `no_source`), unambiguous
    `Hidden from library` badge in playlist/Favorites rows, and scan/import
    busy guards.
  - Fixed `windowLoadsScansPlaysAndAnswersTheKeyboard` intermittent EOS flake
    by extending its WAV fixture from 1.0s to 15.0s.
- **Grouped duplicate review, opt-in SHA-256 verification & sidebar hover fix (`e814a6a`)**:
  - Fixed narrow/collapsed sidebar hover background overflow into the main
    content pane (`clip: true`, width bounds, `Layout.minimumWidth: 0`).
  - Off-UI-thread `loadDuplicateReview()` with differentiating metadata,
    transparent keep suggestions, opt-in cancellable SHA-256 verification
    (size fast-path before reading), and atomic bulk library-only hide.
- **Library Management hub & multi-track hide (`c479fe4`)**:
  - Dedicated `LibraryManagementDialog.qml` hub bringing together Split albums,
    Duplicate review, and Hidden tracks without crowding normal listening, plus
    multi-track hide from `TrackContextMenu.qml`.
- **Optional reversible Desktop Trash with partial-failure handling (`a08cd95`)**:
  - Opt-in `Also move the audio file to Trash` checkbox (always unchecked by
    default) in `HideTrackDialog.qml` and `DuplicateReviewDialog.qml`.
  - Uses `QFile::moveToTrash` (never permanent deletion), refuses symlinks,
    missing files, and path-change races, never silently hides a track whose
    Trash move failed, preserves listening history/Favorites/playlists, and
    surfaces per-track partial failures clearly.

### Verification and CI status

- `./bin/build` and `./bin/test` pass 100% (`omelody_tests` +
  `home_recommendations_tests`) with zero QML warnings, including isolated
  `XDG_DATA_HOME` Trash tests.

### GitHub cost guardrail

The user checked GitHub billing and confirmed the current usage is covered by
the free plan. Keep it that way: Omelody is public and its test workflow uses
a standard GitHub-hosted runner. Before changing repository visibility,
workflows, runner types, artifact/cache retention or other metered GitHub
services, assess the current billing rules and potential account-wide cost,
and ask the user before any change that could incur charges. Do not assume
public-repository status makes every service or storage free. Keep the
existing Pages site in mind; do not disable or remove CI or Pages merely as a
precaution without discussing the consequences.

## Direction

Focus exclusively on the native Linux / Omarchy desktop music player: make the
existing product feel reliable, fast, private and pleasant to use. Mobile apps,
streaming servers, pairing and device synchronization are not active plans.
Don't introduce synchronization infrastructure as a requirement for desktop
features. Offline operation, user-owned files, opt-in online lookups and
backward-compatible migrations remain important.

## Current state

- `main` (schema 17, `a08cd95`) includes the desktop feedback fixes, album-grouping corrections (schema 16), playback favorites & context actions (`83cc7a6`), and Library Management (schema 17 `library_exclusions`, grouped duplicate review with opt-in SHA-256 verification, and optional reversible Desktop Trash):
  - Desktop feedback fixes: Home refresh stability, faster discrete mouse-wheel
    scrolling, themed overflow scrollbars on track lists and album/artist grids,
    preserved track-list position during refreshes, YouTube playlist import
    progress and in-memory failure report, readable context menus with
    hover/pointer feedback, a collapsible icon-rail sidebar, and a paused
    player-bar spectrum ribbon that settles to a static baseline (do not
    interrupt active imports).
  - Album grouping corrections: schema-16 library-only per-track album-artist
    overrides, on-demand **Find split albums** suggestions, and a streamlined
    review flow that preserve source tags, queue, playlists, favorites, and
    listening history; see [album grouping](ALBUM_GROUPING.md). Artist aliases
    and reliable edition identities remain separate work.
- The user explicitly requires preserving end-user listening metrics. Do not
  reset their personal history without confirmation; prefer isolated fixtures.
  See [recommendation data](discover/RECOMMENDATION_DATA.md) for data limits.
- The source version is `1.0.1`; this is not a claim that all current commits
  are in the `v1.0.1` release.
- Home provides current-queue resume, recent plays and date-filtered additions,
  a daily local selection, Rediscover, and optional favorites, heavy rotation,
  On This Day, listening milestones, exact-tag genres, and album-group shelves.
  Sections can be customized. See
  [Home recommendations](discover/HOME_RECOMMENDATIONS.md) and
  [Home album suggestions](home-album-suggestions.md).
- Queue resume is for the current active queue and position, **not** separate
  saved album or playlist sessions. Album grouping uses title and effective
  album artist; it does not reliably distinguish editions. Legacy import dates
  and legacy listening durations are unknown, not invented.
- The local `feat/session-snapshot-foundation` branch, commit `45fd297`, is a
  **preserved, unreviewed experiment: do not merge or install it**. Its own
  warning file describes unresolved identity and playback-transition risks.
  It is local only, not on the remote. The user chose to preserve it for
  reference while returning to the desktop product; do not resume or discard
  it without discussing the approach.

## Recommended next work

The current user-feedback priorities and planned slices are tracked in
[desktop work plan](DESKTOP_WORK_PLAN.md).

1. Review and merge `feat/algorithmic-home-mixes` into `main`, then install (`cmake --install build --prefix ~/.local`) when the user is ready.
2. Prepare the next release (`v1.1.0`): reconcile `packaging/omarchy-readiness` into `packaging/PKGBUILD` and `.github/workflows/test.yml` (keeping `yt-dlp`/`ffmpeg` in `optdepends`), replace the PKGBUILD's `SKIP` checksum with a verified release checksum, and verify visualizer/icon provenance. Do not remove site assets or `docs/CNAME` without user approval.
3. Continue profiling real-library UX (cold startup, 100k-track search, and long histories) per [Performance notes](discover/PERFORMANCE.md) before adding heavier indexes or async startup complexity.

## Build, tests and Git

Repository: `/home/dante/Work/omelody`. Check `git status --short --branch`
before changes; don't reset or discard unfamiliar work. Use focused branches,
review diffs, test, and merge only when appropriate. Separate unmerged/archived
refs exist (`feat/session-snapshot-foundation`, `packaging/omarchy-readiness`,
`archive/tauri-prototype`, and the `feat/youtube-playlist-import` worktree) and
should not be removed without asking.

```sh
./bin/build
./bin/test
cmake --install build --prefix ~/.local
```

`bin/test` builds and runs both CTest executables, including the offscreen Qt
tests and 10,000-track benchmark. The installed binary can lag behind the
checkout; rebuild and install only when the user wants to use that version,
then restart any running Omelody instance. `build/` is ignored.

The product page is under `docs/` and published with GitHub Pages. Keep
`docs/CNAME` for the configured custom domain. See [website guide](WEBSITE.md).
