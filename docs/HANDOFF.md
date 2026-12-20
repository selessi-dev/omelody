# Omelody desktop handoff

This is a stopping-point guide for the next contributor or agent, not a request
to begin a particular feature without the user's input. Start with the
[product vision](VISION.md) and [prioritized roadmap](../ROADMAP.md).

## Active work: duplicate review & sidebar hover fix (ready for in-app testing)

`feat/library-track-exclusions` (`662a051`) has been merged and pushed to
`origin/main`. Current work is on `feat/library-duplicate-review` (branched
from `662a051`), tested and installed to `~/.local` for in-app review.
**Do not merge or push `feat/library-duplicate-review` without user
authorization.**

### What is implemented on `feat/library-duplicate-review`

- **Collapsed/narrow sidebar hover overflow fix (`src/Main.qml`)**:
  - Set `clip: true` and bound `Layout.minimumWidth`/`Layout.maximumWidth` to
    `Layout.preferredWidth` on `librarySidebar`.
  - Added `Layout.minimumWidth: 0` on `sidebarHeader`, `navItem`, the footer
    `GridLayout`, and `addFolderSidebarBtn` so narrow window widths cannot force
    `ColumnLayout` wider than the sidebar pane and overflow hover backgrounds
    into the main content area.
  - Centered collapsed nav icons and aligned collapsed footer buttons cleanly.
- **Grouped duplicate review, opt-in SHA-256 verification & bulk library-only hide (`src/database.h`, `src/database.cpp`, `src/backend.h`, `src/backend.cpp`, `src/DuplicateReviewDialog.qml`, `src/Main.qml`, `src/i18n/en.json`, `src/i18n/da.json`)**:
  - Off-UI-thread `loadDuplicateReview()` groups candidate duplicates by
    case-insensitive `(title, artist)`, surfaces differentiating metadata
    (album, duration, codec, bitrate, sample rate, file size, play count,
    Favorites, playlist membership, canonical path), and proposes a transparent
    keep suggestion (`lossless`, `bitrate`, `sample_rate`, `file_size`, `plays`,
    or `earliest`) that the user can override per group.
  - Opt-in, local, cancellable off-UI-thread verification (`verifyDuplicateGroup`,
    `verifyAllDuplicates`, `cancelDuplicateVerification`) fast-rejects different
    file sizes with zero disk reads and stream-hashes same-size files with
    SHA-256, clearly distinguishing byte-identical copies from metadata-only
    matches and missing files.
  - Atomic bulk library-only hide (`Database::excludeTracks`,
    `Backend::hideTracksFromLibrary`) with explicit confirmation, busy guards
    (never interrupting scans/imports), preserved queue/playback/history, and
    full restoration via **Hidden tracks**.
  - Full EN/DA strings and automated tests for sidebar geometry at narrow and
    collapsed widths, byte-identical vs metadata-only verification, atomic bulk
    hide, and the full QML review dialog flow.

### Previously merged on `main` (`662a051`)

The reversible single-track library-hiding slice is merged on `main`
(`662a051`). Read [library exclusions](LIBRARY_EXCLUSIONS.md) for the contract.

### Verification and CI status

- `./bin/build` and `./bin/test` pass 100% (`omelody_tests` + `home_recommendations_tests`)
  with zero QML warnings.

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
