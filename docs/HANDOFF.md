# Omelody desktop handoff

This is a stopping-point guide for the next contributor or agent, not a request
to begin a particular feature without the user's input. Start with the
[product vision](VISION.md) and [prioritized roadmap](../ROADMAP.md).

## Active work: Library Management complete (merged on `main`)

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
- **Optional reversible Desktop Trash with partial-failure handling**:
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

- `main` (schema 16) includes the user-approved desktop feedback fixes and the
  first reviewable album-grouping slice:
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

1. Finish the approved library-only hiding slice described above before
   proposing the next Library Management slice. Playback favorites and context
   actions have already been merged and installed.
2. Use the repository audit findings as a release backlog: review public
   screenshots for privacy and artwork/lyrics rights, verify provenance and
   required notices for visualizer ports/icons, and replace the PKGBUILD's
   `SKIP` checksum with a verified checksum when preparing a release. Do not
   remove site assets or `docs/CNAME` without user approval.
3. Profile the actual UX before optimizing.
   [Performance notes](discover/PERFORMANCE.md) records synthetic measurements
   and caveats; heavy rotation with long histories and large-library album
   search remain watchpoints. Full startup, cold-cache, and accessibility
   measurements remain outstanding.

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
