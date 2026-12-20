# Omelody

**Your music. Your library. Your way.**

Omelody is a native, offline-first music player for Linux / Omarchy built with C++17, Qt 6 / Qt Quick, GStreamer, TagLib, and SQLite. The current source version is `1.1.0`; changes on `main` may be newer than the corresponding release. Optional online lookups are opt-in, with no accounts or API keys required.

![Omelody Library](docs/library.png)

## Screenshots

| Albums Grid | Karaoke Lyrics Stage |
| :---: | :---: |
| ![Albums Grid](docs/albums.png) | ![Karaoke Lyrics](docs/lyrics.png) |

| Private Local Listening Stats | Live Home Hero, Visualizer & Synced Lyrics |
| :---: | :---: |
| ![Listening Stats](docs/stats.png) | ![Live Visualizer & Lyrics Demo](docs/demo.gif) |

## Highlights

- **Home Player Hero & Local Algorithmic Mixes:** Docked 2-tier responsive **Home Player Hero** (with live **Artwork | Visualizer** toggle and smooth scroll handoff to the bottom player bar), **Made for you** offline mixes (**Endless Supermix** with automatic low-water continuation replenishment, **Replay Mix**, and **Discover Mix**) with honest track/listening-time eligibility gates, a Mix Preview sheet, playlist export, and **bidirectional live session steering** (skips and completions dynamically adapt the unplayed tail away from skipped genres/artists toward preferred listening), plus recent plays, date-filtered additions, Daily Mix, Rediscover, and customizable section visibility, ordering, pinning, and density. Optional sections include favorites, heavy rotation, On This Day, listening milestones, exact-tag genres, and album-group suggestions. Navigating or refreshing Home never replaces the current queue.
- **100% Offline-First & Privacy-Respecting:** Read-only TagLib indexing, local SQLite library (`0600` permissions inside `0700` data dir), and a 3-step first-run walkthrough where optional online lookups (keyless HTTPS Deezer/iTunes artwork & metadata, LRCLIB synced lyrics) are strictly opt-in.
- **Audiophile Playback Engine:** GStreamer `playbin` with gapless transitions, optional crossfade, 10-band graphic equalizer with presets, ReplayGain (`rgvolume` + `rglimiter`), PipeWire/PulseAudio live output device switching, lossless audio quality badges (`FLAC · 44.1 kHz`, `OPUS · 160 kbps`), and clean resume-position seeking.
- **Modern Desktop Library UX:** Smooth Wayland/X11 inertial wheel and touchpad scrolling, collapsible icon-rail sidebar, themed overflow scrollbars, responsive Albums & Artists grids, reviewable album-grouping corrections and split-album suggestions, dedicated **Library management** tools (Split albums, grouped Duplicate review with opt-in SHA-256 verification, reversible Hidden tracks, and optional Desktop Trash), playback bar / Now Playing favorite & context actions, multi-select (`Ctrl`/`Shift`-click) with floating bulk bar, right-click context menus, drag-tracks-to-sidebar-playlists, drag-to-reorder queue & playlists, smart views (Recently Played, Most Played, Recently Added, Duplicates), Track Info & opt-in Tag Editor, and M3U/M3U8 import/export.
- **Optional YouTube Import:** Install `yt-dlp` and `ffmpeg`, then choose **Import** in the library toolbar. Audio is downloaded as MP3 into the chosen folder and indexed locally, with optional playlist creation, per-item playlist progress, and an in-memory **Import report** when downloader errors occur. Canceling keeps and imports completed tracks. Download only content you have permission to use.
- **Unified Now Playing, Karaoke Lyrics & Visualizer Studio (11 Modes):** Expandable Now Playing sheet (`N`) rising smoothly from the player bar with hero artwork, in-pane live **Artwork | Visualizer** toggle (`V`), **Up next** queue, and **Synced Karaoke Lyrics** (`L` — click-to-seek, auto-centering active line), plus a 60 FPS precomputed-FFT spectrum + zero-crossing oscilloscope powering Hybrid, Spectrum, Scope, Bloom, GPU GLSL Shaders (Nebula & Tunnel), Bricks, Nova, TubeAmp, Nightrider, and LED Burst, Fullscreen Visualizer (`F`), and a sticky Hyprland-friendly Mini-Player (`M`). When playback is paused, the player-bar spectrum settles to a static baseline and releases its audio analysis until playback resumes.
- **Private Local Listening Stats ("Your Wrapped, Anytime"):** Press `S` anytime for 100% offline measured listening time, daily activity charts, listening streaks, and clickable Top Tracks, Artists, and Albums across This Week, This Month, and All Time.
- **Single-Instance CLI & Native Omarchy Shell Bar Plugin:** Fast headless D-Bus CLI control plus a reactive Quickshell bar widget (`plugin/selessi.omelody`) that appears automatically only when Omelody is running, with favorite, shuffle, repeat, and transport controls.

## Library, Home & Playback Behavior

### Home shelves, genres & milestones

- **Explore your genres:** Home shows up to 12 genre tag groups from local metadata, ranked by track count. Tags are shown and matched exactly as stored (including combined tags, with no assumed delimiter). Selecting one filters All songs without changing playback or the queue; clear the genre pill, choose **Browse all songs**, or run global search to search all genres. Existing Home layouts keep the genres section hidden until enabled.
- **Listening milestones:** Home shows private progress based on retained local play starts and measured listening time. Removing a library source can prune unexcluded tracks and reduce these totals, while hiding or trashing tracks via Library management preserves their listening history. Starts do not mean a track was completed; older listening history has no measured duration and is never estimated (time only accumulates since duration tracking was introduced). Milestones can be hidden, pinned, or reordered in Home customization.
- See [Home recommendation behavior](docs/discover/HOME_RECOMMENDATIONS.md) and [Home album suggestions](docs/home-album-suggestions.md) for full shelf semantics.

### Library import dates

“Recently Added” uses the first import into the current library, preserved across
rescans and overlapping source folders. Libraries upgraded from schema versions
before 11 have unknown import dates for existing tracks, because earlier versions
stored the latest scan time instead. Those tracks remain in the library but are
excluded from Recently Added and sort last when sorting by date added.
Removing a track from all library sources and importing it again starts a new
import date.

Home's Recently added filter is view-only and resets to All recent additions when
Home is recreated. Today starts at local midnight, This week on Monday at local
midnight, and This month on the first at local midnight; each ends at the
snapshot time. All recent additions has no date cutoff. Unknown dates are
excluded from every filter. Home displays up to six tracks after deduplication.

### Measured listening time

Listening statistics count observed playback progress, excluding pauses,
buffering, and skipped seek distances. Time is checkpointed every five seconds
and on playback changes or normal shutdown. Older play history retains its play
counts, but its listening time is unknown and excluded from time totals.
See [measurement semantics](docs/discover/LISTENING_TIME.md) and
[playback outcomes](docs/discover/PLAYBACK_OUTCOMES.md) for details.

### Album grouping & desktop navigation

- **Album grouping:** Right-click selected tracks to apply or restore library-only album-artist overrides without modifying audio files. In Albums, **Find split albums** suggests likely collaboration-credit splits for explicit review; nothing is regrouped until you approve. See [album grouping corrections](docs/ALBUM_GROUPING.md) for matching limits.
- **Sidebar & scrolling:** Use the chevron at the top of the sidebar to collapse it to icons for the current session (hover or focus an icon for its label; expand for folder and playlist shortcuts). Discrete mouse-wheel scrolling travels 50% farther than the original default while precision touchpad scrolling is unchanged. Track lists preserve the currently visible track during library refreshes and keep a draggable scrollbar visible on overflow; album and artist grids show a themed scrollbar only when they overflow.

### YouTube import progress & error report

During a playlist import, status displays the current item and playlist total
when the downloader provides both. This reflects item position rather than a
count of successful downloads (skipped or failed items can leave fewer imported
tracks), and the activity indicator does not imply a percentage. After an import
with downloader errors, **Import report** shows up to 200 error lines (up to
1,000 characters each). Lines may include video IDs or private links, and the
report stays in memory only until the next import or application exit.

## CLI Control

```bash
omelody                     # Launch Omelody (or raise existing window)
omelody open <file|folder>  # Play an audio file, import a playlist, or scan a folder
omelody play | pause | toggle | stop
omelody next | prev | favorite
omelody status [--json]     # Print current playback status or compact JSON
```

## Keyboard Shortcuts

| Key | Action |
| :--- | :--- |
| `Space` | Play or pause |
| `←` / `→` | Seek backward or forward 5 seconds |
| `Ctrl+←` / `Ctrl+→` | Previous or next track |
| `Ctrl+M` | Mute or unmute |
| `Ctrl+F` | Focus library search |
| `0` – `6` | Switch library views (Home, All songs, Albums, Artists, Favorites, Playlists, Library management) |
| `V` / `F` | Toggle Visualizer (in-pane inside Now Playing, or standalone stage) / Fullscreen visualizer (`C` for Studio drawer, `[` / `]` to switch mode) |
| `L` | Open or close Synced Karaoke Lyrics inside Now Playing |
| `N` / `U` | Toggle expandable Now Playing sheet / Up Next queue |
| `M` | Toggle compact pop-out Mini-Player |
| `E` / `I` | Toggle 10-band Equalizer / Track Info & Tag Editor |
| `S` | Open private Listening Stats |
| `Ctrl+,` | Open Settings modal |
| `Escape` | Close overlay, exit fullscreen, clear search, or go back |
| `?` / `Q` | Show shortcuts / Quit |

## Native Omarchy Shell Bar Plugin

Install the bundled reactive MPRIS bar widget (remains hidden when Omelody is closed and appears automatically on launch):

```bash
cp -r plugin/selessi.omelody ~/.config/omarchy/plugins/
omarchy plugin validate ~/.config/omarchy/plugins/selessi.omelody
omarchy bar put selessi.omelody --section centerBegin
omarchy-shell shell reloadPlugins
```

## Build, Test & Install

Clone the repository:

```bash
git clone https://github.com/selessi-dev/omelody.git
cd omelody
```

Install dependencies on **Arch Linux** (or **Omarchy**):

```bash
# Arch Linux
sudo pacman -S --needed base-devel cmake pkgconf qt6-base qt6-declarative qt6-shadertools \
  qt6-svg qt6-wayland gstreamer gst-plugins-base gst-plugins-good gst-libav taglib sqlite

# Or on Omarchy
omarchy-pkg-add base-devel cmake pkgconf qt6-base qt6-declarative qt6-shadertools \
  qt6-svg qt6-wayland gstreamer gst-plugins-base gst-plugins-good gst-libav taglib sqlite
```

Build, run the test suite (including the 10,000-track stress benchmark), and install locally:

```bash
./bin/build
./bin/test -V
cmake --install build --prefix ~/.local
```

An Arch Linux packaging recipe is also included in [packaging/PKGBUILD](packaging/PKGBUILD).

## Project documentation

### Direction & planning
- [Product vision](docs/VISION.md) and [desktop roadmap](ROADMAP.md)
- [Desktop feedback work plan](docs/DESKTOP_WORK_PLAN.md)
- [Project handoff](docs/HANDOFF.md)
- [Historical project milestones](docs/PROJECT_HISTORY.md)
- [Discover status and historical audit](docs/discover/ROADMAP.md)

### Features, data & engineering
- [Local algorithmic Home mixes](docs/discover/ALGORITHMIC_MIXES.md) and [Home recommendation behavior](docs/discover/HOME_RECOMMENDATIONS.md)
- [Home album suggestions](docs/home-album-suggestions.md)
- [Album grouping corrections](docs/ALBUM_GROUPING.md) and [reversible library exclusions](docs/LIBRARY_EXCLUSIONS.md)
- [Comprehensive audit report](docs/AUDIT_REPORT.md)
- [Measured listening time](docs/discover/LISTENING_TIME.md) and [playback outcomes](docs/discover/PLAYBACK_OUTCOMES.md)
- [Data available for local mixes](docs/discover/RECOMMENDATION_DATA.md) and [smart-playlist design](docs/discover/RECOMMENDATION_ENGINE.md)
- [Design-system audit](docs/discover/DESIGN_SYSTEM.md) and [performance notes](docs/discover/PERFORMANCE.md)
- [Website and GitHub Pages](docs/WEBSITE.md)
