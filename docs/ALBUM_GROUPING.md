# Album grouping corrections

## How automatic grouping works

Omelody normally groups albums by their title and effective album artist: the
library-only override when set, otherwise the embedded album artist when
present, otherwise the track artist. When an album has no album-artist tags,
collaborations can therefore appear as separate albums. Matching titles do not
prove that two recordings are the same release.

## Manual album-artist overrides

In a track list, select one or more tracks (`Ctrl`-click or `Shift`-click for
multiple tracks), right-click the selection, and choose **Group album
artist…**. Review the original tags and existing overrides, enter the desired
grouping artist, and choose **Apply grouping**. Choose **Restore automatic
grouping** for selected tracks to clear their overrides. Each operation accepts
up to 500 tracks and is all-or-nothing if a selected track no longer exists.

The grouping correction workflow is an explicit library-only override (schema
16, `tracks.album_artist_override`) for the selected tracks. It does not change
audio files or their original artist and album-artist tags, and it does not
guess which artists are featured performers. Users should review the selected
tracks, their original metadata, and current overrides before choosing an album
artist. Tracks with the same album title and effective album artist are grouped
together: choosing a value already in use may also group the selected tracks
with existing tracks. Different editions with the same title and artist cannot
be reliably distinguished by this model.

## Find split albums

In the Albums view or the **Library management** workspace, **Find split albums** checks the local library on a
background worker and proposes likely splits for explicit review. The first
version looks for the same exact, known album title with a plain main-artist
track and other tracks credited as `Main artist, Guest`. It skips ambiguous
names, explicit album-artist conflicts, and tracks with existing overrides.
This intentionally misses other formats, aliases, and many valid matches; a
comma can also be part of an artist name. A suggestion is not evidence that
tracks belong to the same edition.

Review shows both the proposed tracks and all tracks already in the destination,
including original credits, disc/track numbers, year, and file path when known.
Nothing is changed until **Apply grouping**. The app rechecks the full album
snapshot inside the write transaction and rejects a stale suggestion. No tags
are written. Discovery returns at most 100 suggestions, and skips candidate or
destination groups over 500 tracks, or a title with over 5,000 tracks, rather
than applying a partial group. Approval runs in the background. An active
library scan or import must finish before approval. **Back to suggestions**
returns without changes; after an approval the list refreshes so the remaining
suggestions can be reviewed.

## Persistence, side effects, and limits

- **Restoring & rescans:** Restoring automatic grouping removes the selected
  tracks' overrides rather than trying to reconstruct their original tags. The
  override survives normal rescans of tracks that remain in the library. If a
  track is removed from all sources and later reimported, its track identity
  and override are not retained; moving a file can likewise create a new
  identity. Newly imported tracks do not automatically inherit a correction.
- **Playback, playlists & history:** The workflow does not change the active
  queue, playlists, favorites, or listening history. Grouping a track
  differently can change which album or artist receives its existing plays in
  aggregate views; the underlying play records are not reset. Album and artist
  statistics use exact grouping keys, so capitalization and whitespace variants
  that were previously combined can appear as distinct groups.
- **Artwork & concurrent jobs:** Grouping changes are blocked while artwork
  fetching, metadata matching, or a cover picker is in progress. Cover changes
  made after grouping are not reverted when an override is removed.
- **Artist aliases:** Artist-alias grouping is a separate problem: album-artist
  corrections group album views using the chosen value, but do not claim that a
  featured artist is an alias of the main artist. Do not use punctuation or
  featured-artist parsing as proof that two artists or editions are the same.

## Search and performance notes

Album and artist search aggregates complete groups before selecting matches, so
a featured-artist match does not report only the matching tracks' counts. This
requires grouping the library during search. The existing 10,000-track test
passed; one in-memory synthetic SQLite album-search query over 100,000 tracks
took about 51 ms on the development machine. This is not an end-to-end or
cold-cache measurement, and larger libraries and slower machines remain a
performance watchpoint.
