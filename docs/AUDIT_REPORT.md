# Omelody Comprehensive Audit Report

**Baseline audited:** `main` at `a08cd95` (SQLite schema 17, version `1.0.1`)
**Host environment:** Arch/Omarchy Linux, 12th Gen Intel Core i7-12700K (20 CPUs), Qt 6.12.1 (GCC 16.2.1), SQLite 3.54.1
**Baseline test suite:** `./bin/build` + `./bin/test` — 2/2 CTest suites passed (`omelody_tests` 58.60s, `home_recommendations_tests` 5.13s, 0 QML warnings).

---

## 1. Security & Data-Safety Audit

Overall, Omelody is well-hardened: 100% of SQLite queries use bound parameters, `yt-dlp` avoids shell execution and uses `--ignore-config` + `--` + `setsid()`, `QImageReader` validates formats and dimensions before decoding, SQLite DB permissions are `0600` in a `0700` directory, and Desktop Trash explicitly guards symlinks and canonical paths.

### Findings

| Sev | ID | Location | Summary & Risk | Action |
| :--- | :--- | :--- | :--- | :--- |
| **High** | SEC-1 | `src/netguard.h:48-55`, `artworkfetcher.cpp`, `metadatamatcher.cpp`, `lyricsfetcher.cpp` | `NetGuard::prepareRequest()` uses `QNetworkRequest::NoLessSafeRedirectPolicy`, which follows HTTPS→HTTPS redirects to arbitrary hosts/ports/IPs, bypassing `isSafeArtworkUrl()` and API host allowlists. | **Fix in this cycle**: Switch to `UserVerifiedRedirectPolicy` + `NetGuard::enforceRedirectPolicy()`. |
| **High** | SEC-2 | `src/backend.cpp:659-666` | `Backend::~Backend()` calls `::kill(-pid, SIGKILL)` without guarding `pid > 0`. If `m_youtubeProcess` is in `Starting`, `pid == 0` sends `SIGKILL` to Omelody's own process group. | **Fix in this cycle**: Guard `if (pid > 0)`. |
| **Med** | SEC-3 | `src/lyrics.cpp:19-59`, `src/scanner.cpp:288-307, 367-381` | Sidecar `.lrc` lyrics, sidecar artwork (`cover.jpg`), and folder scanning follow symlinks without `QDir::NoSymLinks` or canonical containment checks, allowing an untrusted folder to disclose local UTF-8 files (≤512 KiB) or index external files. | **Fix in this cycle**: Reject symlinks and verify canonical parent/root containment for sidecars and scanned audio files. |
| **Med** | SEC-4 | `src/database.cpp:1893, 2225, 2840, 2989, 3025, 3047, 3073` | 7 transaction methods return `exec("COMMIT;", error)` without `ROLLBACK` on failure, risking a permanently wedged SQLite connection (`cannot start a transaction within a transaction`). | **Fix in this cycle**: Add `exec("ROLLBACK;");` on failed `COMMIT`. |
| **Med** | SEC-5 | `src/database.cpp:251-261` | `Database::open()` returns `false` on PRAGMA/migration failure without closing `m_db` or resetting `m_db = nullptr`. | **Fix in this cycle**: Close and null `m_db` on failure. |
| **Med** | SEC-6 | `src/backend.cpp:3976-4021` | `importYoutubePlaylist()` does not check `!folder.isEmpty()` after `canonicalFilePath()`, risking fallback to CWD on TOCTOU unmount/deletion. | **Fix in this cycle**: Reject empty canonical folder. |
| **Med** | SEC-7 | `src/backend.cpp:825-867` | `openExternalPath()` checks symlink's suffix and scans symlink's parent directory instead of the canonical target's suffix/directory (e.g. `/tmp/link.mp3` scans `/tmp`). | **Fix in this cycle**: Use `QFileInfo(canonical)` after resolving canonical path. |
| **Med** | SEC-8 | `src/artworkfetcher.cpp:60, 509-536`, `src/metadatamatcher.cpp:57, 430-451` | Async `QtConcurrent::run` decode/cache jobs capture `&m_cache` without waiting in destructors — use-after-free hazard on shutdown. | **Fix in this cycle**: Track active `QFuture`s and `waitForFinished()` in destructors. |
| **Low** | SEC-9 | `src/backend.cpp:1387-1393` | If `QFile::moveToTrash()` succeeds for N tracks but `excludeTracks()` fails, `report["succeededCount"]` stayed `0`. | **Fix in this cycle**: Report `trashedCount` accurately on partial DB error. |
| **Low** | SEC-10 | `src/scanner.cpp:474-526` | `writeTrackTags()` checks leaf `!isSymLink()` but not `canonical == filePath`. | **Fix in this cycle**: Require `canonical == filePath` and stat `canonical` after save. |
| **Low** | SEC-11 | `src/scanner.cpp:193-206` | `ArtworkCache::storeBytes()` trusts `extensionHint` without allowlisting `{jpg, png, gif, webp}`. | **Fix in this cycle**: Allowlist `extensionHint` inside `storeBytes()`. |
| **Low** | SEC-12 | `src/playlistio.cpp:52-95` | `importM3u8()` lacks symlink check and per-line length cap (`readLine()`). | **Fix in this cycle**: Reject symlinks, bound `readLine(4096)`, track cumulative bytes. |
| **Low** | SEC-13 | `src/backend.cpp:4119-4124` | `chooseExportPlaylist()` only strips `/` from suggested filename (not control chars or leading dots). | **Fix in this cycle**: Sanitize control chars, `/`, `\\`, and leading dots. |
| **Low** | SEC-14 | `src/backend.cpp:2154-2162` | `revealTrackInFolder()` does not verify `QFileInfo(dir).isDir()` before `QDesktopServices::openUrl()`. | **Fix in this cycle**: Verify `isDir()`. |
| **Low** | SEC-15 | `src/backend.cpp:1611-1636` | `startDuplicateVerification()` does not reject symlinks or canonical path mismatches before hashing. | **Fix in this cycle**: Add `!fi.isSymLink() && fi.canonicalFilePath() == path`. |

---

## 2. Bug, Concurrency & i18n Audit

### Functional & Concurrency Findings

| Sev | ID | Location | Root Cause | Action |
| :--- | :--- | :--- | :--- | :--- |
| **High** | BUG-1 | `src/audioengine.cpp:109-146, 823-847, 913-927` | Queued GStreamer bus callbacks (`EOS`, `ERROR`, `ASYNC_DONE`, `BUFFERING`, `STREAM_START`) lack a playback generation guard; stale events from Track A can skip or abort Track B. | **Fix in this cycle**: Add `std::atomic<quint64> m_playbackGeneration` checked on every queued callback. |
| **High** | BUG-2 | `src/backend.cpp:1862-1880` | `removeSource()` clamps `m_currentIndex` by index instead of preserving `currentQueueItemId()`, and does not stop playback or update MPRIS/gapless if the playing track was removed. | **Fix in this cycle**: Re-resolve `m_currentIndex` by queue item ID, stop audio if removed, sync gapless/MPRIS/settings. |
| **Med** | BUG-3 | `src/backend.cpp:3654-3659` | Removing the current queue item while `Paused` advances UI to Track B without stopping `m_audio`; pressing Play resumes Track A's audio. | **Fix in this cycle**: Stop `m_audio`, reset resume position, reload lyrics, and push MPRIS metadata. |
| **Med** | BUG-4 | `src/Main.qml:6813-6863`, `src/mpris.cpp:80-88, 202-210` | Closing `miniWindow` via WM leaves Omelody headless (`win.visible === false`); MPRIS `Raise()` raises `win` behind `miniWindow` inconsistently. | **Fix in this cycle**: Intercept `miniWindow.onClosing` to call `win.exitMiniPlayer()`, and guard `mpris.cpp` `Raise()` when mini-player is active. |
| **Med** | BUG-5 | `src/audioengine.cpp:929-940` | `onBusBuffering(100)` transitions `Stopped`/`Paused` back to `Playing`. | **Fix in this cycle**: Return early when `Stopped` or `Paused`. |
| **Med** | BUG-6 | `src/audioengine.cpp:775-806` | `setOutputDevice()` leaves `m_status` and `m_positionTimer` active on a `NULL` pipeline if sink creation fails. | **Fix in this cycle**: Stop timers and reset `m_status = Stopped` on failure. |
| **Med** | BUG-7 | `src/Main.qml:288-293, 358-363, 393-395` | `helpPopup` omitted from `win.typing`; `Ctrl+Left`/`Ctrl+Right`/`Ctrl+F` only check 6 of 14 modals (hijacking word-cursor movement in text dialogs). | **Fix in this cycle**: Centralize `readonly property bool anyModalOpen` covering all modals and gate all shortcuts consistently. |
| **Med** | BUG-8 | `src/Main.qml:5858-5866` | Failed `createPlaylist()` still checks stale `backend.selectedPlaylistId > 0` and appends pending tracks to the previously selected playlist. | **Fix in this cycle**: Return `qint64` new playlist ID (0 on failure) from `createPlaylist()` and check `createdId > 0`. |
| **Med** | BUG-9 | `src/backend.cpp:2606-2633` | Unbounded recursion in `startCurrentTrack()` → `advanceTrack()` on consecutive missing files (stack-overflow & sync-SQLite-per-frame freeze risk on unmounted drives). | **Fix in this cycle**: Convert consecutive missing-file skipping to an iterative loop. |
| **Low** | BUG-10 | `src/audioengine.cpp:627-648` | `seek()` does not clear `m_pendingSeekSeconds` or `m_gaplessQueued`. | **Fix in this cycle**: Clear both on seek. |
| **Low** | BUG-11 | `src/backend.cpp:604-635, 676-677` | Ad-hoc `.accents_v2` `QFutureWatcher` not waited in `~Backend()`; `m_scanWatcher` not disconnected before wait. | **Fix in this cycle**: Track watcher and disconnect+wait in `~Backend()`. |
| **Low** | BUG-12 | `src/backend.cpp:3700-3712` | `clearQueue()` leaves stale `m_listeningHistoryId`, gapless next file, and lyrics. | **Fix in this cycle**: Reset them on `clearQueue()`. |
| **Low** | BUG-13 | `src/mpris.cpp:197` | `OpenUri()` is a no-op despite advertising `SupportedUriSchemes: ["file"]`. | **Fix in this cycle**: Route local `file://` URIs to `m_backend->openExternalPath()`. |

### i18n Parity (`src/i18n/en.json` vs `src/i18n/da.json`)
- **Baseline:** `en.json` has **589** keys (0 unused); `da.json` had **557** keys (**32 missing keys** covering the entire YouTube import flow, 0 extra keys, 0 placeholder mismatches).
- **Action:** Add all 32 missing Danish translations (plus any new keys for the Library Management sidebar tab) and add an automated EN/DA key & placeholder parity test to `tests/omelody_tests.cpp`.

---

## 3. Performance Audit (Measured Baseline)

### Baseline Measurements
**10k-track integrated CTest benchmark (`omelody_tests`):**
- `reconcile = 87 ms`, `allTracks = 8 ms`, `search = 11 ms`, `stats = 0 ms`
- `both Home album shelves = 13 ms`
- `Backend cold load (10k tracks / 500 albums / 100 artists) = 17 ms`

**Isolated SQLite hot-path benchmark (read-only connection, matching `openReadOnly()`):**

| Query | 10k tracks / 200k plays (median / p95) | 50k tracks / 500k plays (median / p95) | Bottleneck |
| :--- | ---: | ---: | :--- |
| `heavy_rotation` (join-first, baseline) | 37.18 ms / 38.12 ms | 137.25 ms / 138.91 ms | Joins all window plays to `tracks` + `library_exclusions` before `GROUP BY` |
| `heavy_rotation` (pre-aggregated) | **21.62 ms / 22.15 ms** | **76.07 ms / 77.70 ms** | **-42% to -45%** with zero schema/disk overhead |
| `on_this_day` (100-year unbounded loop) | 2.61 ms (avg) | 9.02 ms (avg) | Executes 100 queries even for 3-year history |
| `search_albums` (full `GROUP BY` + `HAVING`) | 5.08 ms / 5.20 ms | 29.59 ms / 30.32 ms | Groups entire library before filtering |
| `duplicate_tracks` (double scan + `IN`) | 5.57 ms / 5.61 ms | 31.91 ms / 35.36 ms | Double full scan of `tracks` |
| `album_tracks` (expression filter) | 0.38 ms / 0.38 ms | 2.50 ms / 3.10 ms | Full scan (unindexed `COALESCE`) |
| `all_tracks` pre-count (`NOT EXISTS`) | 0.81 ms / 0.84 ms | 4.23 ms / 4.48 ms | Redundant full scan purely for `out.reserve()` |
| `all_tracks` ordered select | 6.08 ms / 6.73 ms | 38.44 ms / 40.69 ms | Synchronous on UI thread during startup |

### Key Bottlenecks & Fixes
1. **P0 — Full Visualizer burns 60 FPS CPU/GPU when paused/stopped (`src/Main.qml:3358`)**: `VisualizerView.active` did not gate on `backend.playing` (unlike `miniBarVisualizer` and `MiniPlayerView`). **Fix:** Gate on `backend.playing` (with short settle or static paused state).
2. **P0 — O(K × N) bulk favorite toggle (`src/backend.cpp:3762-3771`, `src/models.cpp:129-138`)**: Calling `updateFavorite()` in a loop across 4 models did O(N) scan per track. **Fix:** Maintain `QHash<qint64, int> m_rowById` in `TrackListModel` for O(1) `indexOfTrackId`/`updateFavorite`/`updateHidden`, plus O(1) JS lookup map in `TrackListView.qml` for selection checks and Shift-range select.
3. **P1 — `Database::openReadOnly()` missing perf pragmas (`src/database.cpp:263-279`)**: Lacked `temp_store = MEMORY`, `cache_size = -16000`, `mmap_size = 67108864` used by `Database::open()`. **Fix:** Apply identical read-only perf pragmas.
4. **P1 — Heavy Rotation & OnThisDay (`src/homerecommendations.cpp:38-83, 272-277`)**: Pre-aggregate `play_history` before joining `tracks` (-42–45% latency with zero extra disk cost) and bound `onThisDayIds()` loop by `MIN(played_at)` (eliminates ~95 empty queries).
5. **P1 — `allTracks()` double scan (`src/database.cpp:1206-1216`)**: Replace `SELECT COUNT(*) ... WHERE NOT EXISTS (...)` with lightweight `SELECT COUNT(*) FROM tracks` upper bound for `reserve()`.
6. **P1 — `TrackListView` / `albumGrid` / `artistGrid` recycling (`src/TrackListView.qml`, `src/Main.qml`)**: Add explicit `cacheBuffer` and cache `displayedSections` in `HomeView.qml`.
7. **P2 — `VisualizerItem::samplePalette()` (`src/visualizeritem.cpp:269-300`)**: Skip `computeTenBands()` when mode doesn't use 10-band levels, and cache palette LUT to avoid ~1,280 QString/HSL ops/frame in Bricks mode.
8. **Future watchpoints (deferred to avoid risky schema/startup rewrites now)**: Async cold-startup library hydration, off-UI-thread FTS5 trigram search, and expression indexes (schema 18) if 100k+ real-library testing warrants the storage overhead.

*(Before/after measurements will be appended in Section 7 after implementation.)*

---

## 4. Git, Packaging, CI & Release Readiness Audit

### Branches & Worktrees (Read-Only Inventory — Untouched)
- **Active:** `main` at `a08cd95`, synced with `origin/main`, clean tree.
- **Tags:** `v1.0.0` (`1a73941`), `v1.0.1` (`f30c71c`, **58 commits behind `main`**).
- **Prunable worktree:** `/home/dante/Work/omelody-youtube-playlist-import` (`feat/youtube-playlist-import`, `bdd47f5`) — directory missing on disk.
- **Merged local branches (0 commits ahead of `main`):** `feat/library-safe-trash`, `feat/library-management-hub`, `feat/library-duplicate-review`, `feat/library-track-exclusions`, `feat/playback-favorites-context` (also on `origin`), `feat/youtube-playlist-import`.
- **Preserved historical/experimental refs:**
  - `archive/tauri-prototype` (`b9a71d4`) — intentional historical archive.
  - `feat/session-snapshot-foundation` (`45fd297`, local only) — unreviewed experiment with explicit do-not-merge warning (`EXPERIMENTAL_SESSION_CHECKPOINT.md`).
  - `packaging/omarchy-readiness` (`a6f0cc8`, local only) — useful PKGBUILD/CI hardening (`options=('!debug')`, `dbus-run-session` in `check()`, `desktop-file-validate`, version consistency check), but predates `yt-dlp`/`ffmpeg` `optdepends` and must be cherry-picked/reconciled rather than merged raw.

### Recommendations (Require User Approval Before Executing)
1. Run `git worktree prune` and delete the 6 already-merged feature branches (`feat/library-*`, `feat/playback-favorites-context` local+remote, `feat/youtube-playlist-import`). Keep `archive/tauri-prototype` and `feat/session-snapshot-foundation`.
2. Before cutting the next release (`v1.1.0`), reconcile `packaging/omarchy-readiness` into `packaging/PKGBUILD` and `.github/workflows/test.yml` (preserving `yt-dlp`/`ffmpeg` `optdepends`), bump version consistently across `CMakeLists.txt:2`, `src/main.cpp:22`, `src/netguard.h:13`, `packaging/PKGBUILD:3`, and replace `sha256sums=('SKIP')` (`packaging/PKGBUILD:34`) with the verified release tarball checksum.
3. **GitHub Free-Plan Guardrail:** `.github/workflows/test.yml` (public repo, `ubuntu-latest` + `archlinux:latest` container, `contents: read`, no caches/artifacts/matrix) and static GitHub Pages (`docs/CNAME` = `omelody.devdante.com`) are fully free-plan compliant. Do not alter runner type, retention, or visibility.

---

## 5. Project Structure & Maintainability Audit

### Overgrown Files
- `src/Main.qml` (**6,864 lines**): mixes chrome, 37 shortcuts, sidebar, 7 pages, Visualizer Stage (~895 lines), Settings Sheet (~1,180 lines), Queue Drawer (~265 lines), Player Bar (~495 lines), 11 inline dialogs (~1,320 lines), and `miniWindow`.
- `src/backend.cpp` (**4,201 lines**): mixes playback/queue, scanner/exclusions, Home recommendations, duplicate review, album grouping, YouTube `yt-dlp` controller, playlists, and 30+ settings accessors.
- `src/database.cpp` (**3,074 lines**): mixes migrations 1–17, library CRUD/search, album grouping, exclusions, playlists, stats, Home queries, and queue/settings.

### Duplication & Dead Code
- Dialog background/border/RTL boilerplate is repeated 12 times across `Main.qml` and `TrackInfoDialog.qml`.
- Modal open guards were copy-pasted across shortcuts in `Main.qml` (directly causing BUG-7).
- `Database::discoveryTracks()` (`src/database.cpp:2492`) and `Database::playlistCoverPaths()` (`src/database.cpp:2024`) are completely unused dead code.

### Recommended Incremental Refactoring (No Risky Rewrites)
1. Extract `LibraryManagementView.qml` as a dedicated page (implemented in this cycle).
2. Next clean increments: extract lazy `SettingsSheet.qml` (~1,180 lines), `VisualizerStage.qml` (~895 lines), and `QueueDrawer.qml` (~265 lines) from `Main.qml` (~45% size reduction with zero behavioral risk).
3. Split `src/backend.cpp` into cohesive translation units (`YoutubeImporter`, `backend_library_tools.cpp`) in future slices.

---

## 6. Styling, Visual Craft & Library Management UX Audit

### Key Visual & Accessibility Issues (Targeted in This Cycle)
1. **WCAG contrast math (`src/Main.qml:42-46, 74-80`)**: `appAccentForeground` used gamma sRGB luma instead of linearized WCAG relative luminance; `mutedColor` in `desktop` mode fell back to `#5c5c66` on `#0e0e10` (2.98:1 — fails WCAG AA 4.5:1).
2. **Raw `theme.*` leakage**: `CoverArt.qml:8,18`, `SleekSlider.qml:8-9,44`, `Main.qml:1555-1562` (genre pill), `HideTrackDialog.qml:126` & `DuplicateReviewDialog.qml:252` (error text using `accent` instead of semantic red).
3. **Card `implicitHeight` clipping (2–4px cramping)**: `LibraryManagementDialog.qml`, `DuplicateReviewDialog.qml`, `HiddenTracksDialog.qml`, `HideTrackDialog.qml`, `OnboardingSheet.qml` had `implicitHeight: col.implicitHeight + N` where `N < 2 * anchors.margins`.
4. **Narrow-width overflow**: All Songs toolbar crowded by 3 Library Management pills (resolved by moving Library Management to a dedicated sidebar tab); `TrackListView.qml:660-767` floating `bulkBar` lacked clipping/compact behavior at narrow widths; `TrackInfoDialog.qml:70` fixed `implicitWidth: 500` not clamped to parent width.
5. **Keyboard focus & reduced motion**: `SleekButton.qml` and `SleekIconButton.qml` lacked visible `activeFocus` focus rings; `SleekSlider.qml` hid its handle on `activeFocus`; `EqualizerPanel.qml` sliders/switches used `Qt.NoFocus`; album card hover play button (`Main.qml:1841-1842`) ignored `backend.reducedMotion`.
6. **Library Management Sidebar Tab**: Replace the 3 All Songs toolbar pills (`Manage library`, `Review duplicates`, `Hidden tracks`) with a dedicated sidebar tab (`currentView = 6`, `effectivePage = 8`) backed by a cohesive `LibraryManagementView.qml` workspace hosting **Split Albums**, **Duplicate Review** (with opt-in SHA-256 verification and Trash safety), and **Hidden Tracks** cleanly in both expanded and collapsed icon-rail sidebar modes.

---

## 7. Post-Fix Validation & Before/After Benchmarks

All audit fixes, performance optimizations, the dedicated Library Management sidebar tab, and visual craft/accessibility polish were implemented and validated on branch `feat/audit-hardening-and-library-tab` (off `main` @ `a08cd95`).

### Before / After Summary

| Metric / Area | Before (`main` @ `a08cd95`) | After (`feat/audit-hardening-and-library-tab`) |
| :--- | :--- | :--- |
| **Heavy rotation SQL (10k tracks / 200k plays)** | 37.18 ms median (p95: 38.12 ms) | **21.62 ms median (p95: 22.15 ms)** — **-42%**, zero extra indexes/storage |
| **Heavy rotation SQL (50k tracks / 500k plays)** | 137.25 ms median (p95: 138.91 ms) | **76.07 ms median (p95: 77.70 ms)** — **-45%**, zero extra indexes/storage |
| **On This Day query count (3-yr history)** | 100 SQL queries/refresh (2.61–9.02 ms) | Bounded by `MIN(played_at)` (~3 queries) |
| **Read-only worker SQLite pragmas** | Default 2 MB cache, disk temp, no mmap | `temp_store=MEMORY`, 16 MB cache, 64 MB mmap |
| **`allTracks()` pre-count** | Full `NOT EXISTS` subquery scan | Lightweight `SELECT COUNT(*) FROM tracks` |
| **Full visualizer when paused/stopped** | 60 FPS continuous CPU/GPU ticks | Gated on `backend.playing` (0 idle ticks) |
| **TrackListModel lookup & bulk favorite** | O(N) scan per track (O(K×N) bulk) | O(1) `QHash<qint64, int>` row map + O(1) JS selection map |
| **EN / DA translation parity** | 589 EN / 557 DA (**32 missing DA keys**) | **589 EN / 589 DA (0 missing, 0 extra)** + automated CTest guard |
| **Security hardening** | Redirect SSRF bypass, `kill(0, SIGKILL)` hazard, symlink sidecar/scan escape, 7 missing COMMIT rollbacks, shutdown UAF | All 15 security findings remediated + regression tests |
| **QML warnings & offscreen visual audit** | Raw `theme.*` leakage, 2–4px card clipping, gamma luma contrast, cluttered All Songs toolbar | **0 QML warnings**, WCAG 2.1 AA contrast, dedicated **Manage library** sidebar tab, visually inspected at 1200×760 & 840×640 |

### Verification
- `./bin/build` and `./bin/test` pass **100%** (`omelody_tests` 78/78 + `home_recommendations_tests`), with **0 QML warnings** and synchronized EN/DA catalogs.
- No personal listening data or `~/.local` installation was modified; existing branches and worktrees were left untouched for user review.
