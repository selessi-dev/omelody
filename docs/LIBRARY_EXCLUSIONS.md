# Reversible library exclusions

This document describes Omelody's reversible library exclusions, duplicate
review, and optional Desktop Trash behavior (shipped on `main`, SQLite schema 17).

## User-facing contract

- A user can hide an individual track from normal library browsing, search,
  Home recommendations and newly generated collections after confirmation.
  Hiding does not modify or move its audio file.
- A dedicated Hidden tracks view lists exclusions and permits restoration.
  It must distinguish an available track from a missing file or a track with no
  remaining source, and must not claim that an unavailable track is playable.
- Existing queue entries and current playback are unchanged. Existing playlist
  and Favorites entries remain visible and playable when their files are
  available, with a clear indication that the track is hidden from the library.
- Favorites, playlists, queue entries, track IDs, listening events and track
  metrics are retained. Listening to a hidden queued track is still recorded.
- Hide and restore wait until imports and scans, including pending scans, have
  finished; they never cancel an import.

## Identity and lifecycle

The scanner uses canonical paths. An exclusion applies to that path across
overlapping sources, not to a title, artist, recording or presumed duplicate.
It survives a rescan, restart and temporary disappearance of the file or
source. Renaming or moving a file may cause it to appear as a new track;
replacing a file at the same path may leave the replacement hidden. Explain
these limits in the interface.

Do not delete the track row when hiding. Favorites, playlists, queue entries and
history currently reference it with cascading foreign keys. Both orphan cleanup
paths in `Database::reconcileSource` and `Database::removeSource` must retain
excluded rows even when no source membership remains. The exclusion must not
depend on a source membership that a rescan clears and rebuilds.

Restoration must not expose a stale row as an available track when its file or
source is absent. The implementation should explicitly model the unavailable
case and test subsequent scans and source removal; avoid deleting retained
history as a side effect of restoration.

## Read boundaries

Library-facing queries must consistently exclude hidden tracks, including
counts, smart filters, duplicate candidates, album and artist aggregation,
search, grouping suggestions, Home shelves and recommendation selection.
Filter candidate sets before grouping or limiting, not only after fetching
results. Keep history-based aggregate listening metrics intact.

Direct track lookup, existing queue loading, playlist and Favorites reads, and
listening-history writes must retain access to hidden rows. The in-memory queue
and its current item must not be rebuilt as a side effect of hiding. Collection
views need a reliable hidden-state indicator, not an inference from absence in
the current library model. Audit asynchronous Home refreshes and background
scans so an older result cannot silently make a hidden track reappear.

## Verification

Use isolated temporary databases and files, never personal listening data.
Cover schema migration, rollback and restart; path exclusions across overlapping
sources and rescans; missing files, source removal and later restoration; and
queue, playlist, favorite, track identity and history preservation. Exercise
normal browsing, search, grouped views and every Home candidate path, including
limit and grouping boundaries. Test scan/import busy guards, asynchronous
refreshes, and dialog and collection indicators. Check keyboard access, theme
contrast and English/Danish strings.

Run `./bin/build` and `./bin/test` before considering the slice ready for
in-app testing. Only install the tested build when ready and without
interrupting an active import.

## Duplicate review & optional Desktop Trash (shipped)

- **Duplicate review (`e814a6a`, `c479fe4`)**: Presents metadata matches as
  candidates with differentiating metadata and transparent keep suggestions.
  Opt-in, cancellable, off-UI-thread SHA-256 verification distinguishes
  byte-identical files from metadata-only matches.
- **Optional Desktop Trash (`a08cd95`)**: Available via an opt-in checkbox
  (unchecked by default) in single/multi-track hide and duplicate review flows.
  Uses `QFile::moveToTrash()` (never permanent deletion), refuses symlinks,
  missing files, and path-change races, never silently hides a track whose
  requested Trash move failed, and surfaces per-track partial failures clearly.
