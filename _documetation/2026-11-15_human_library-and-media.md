# Library and media, as of 2026-11-15

Human reference for the author. Sketch Tape now has two places to work: the Logic plug-in, and a standalone Library. Video is a third, optional helper launched from the plug-in. This note follows each one from the control you press into the code, and it keeps the original requests separate from what landed.

Source requests: `docs/library-request.md`, `docs/library-requirements.md`, `docs/image-attachments-request.md`. Implementation notes: `docs/library-implementation.md`, `docs/library-validation.md`, `docs/image-attachments.md`, `docs/capture-and-ideas.md`.

Status words: **implemented**, **automated**, **verified in Logic**, **still open**. “Verified in the Library app” is used when a logged-in app session was recorded and Logic was not involved. This documentation pass did not relaunch the apps.

## Two products, one tape folder

The plug-in records. The Library browses the same folders. You can record with the Library quit.

**Plug-in entry.** **Stored Recordings** opens a table of tapes in the selected library (`RecordingsTable` in `src/Editor.cpp`). It scans on a background thread. The project filter defaults to this instance’s logical project each time the table opens. Columns include title, favorite, project, track, date, duration, size, and encoding, with Tags available from the column menu. **Open Library** builds `sketchtape-library://open` with the library root, project UUID, and recording UUID, then asks macOS to open it. If the app has never been opened, the plug-in reports that the URL is not registered.

**Images entry.** The recordings panel has **Images…**. A marker menu has **Add Screenshot / View Images**. Both call `Editor::openImages()`, which uses the same URL and adds an image target: the marker, otherwise the recording, otherwise the project. Opening the URL does not take a screenshot. You capture from inside the Library.

**Library entry.** `library/main.swift` owns the window, the WebKit view, the folder chooser, playback, and the URL. The page is bundled HTML and JavaScript (`library/Web/`). The native side calls `sketch_library_request()` in `src/Library.mm`. The page cannot pass raw filesystem paths into import or repair. Those stay on the native side.

**Status.** The URL, the default project filter, and the extra columns are **implemented** and **automated** in `tests/Library.mm` and the processor test. Launching Library from an installed Audio Unit inside Logic is **still open**. A logged-in Library session indexed 47 existing tapes and displayed search and detail controls. That is a Library observation, not a Logic one.

## Catalog versus durable metadata

The tape folder is the recording. SQLite is an index that can be deleted and rebuilt.

| What | Where it lives | If it is lost |
|---|---|---|
| Audio, timing, markers, Ideas | Inside the tape folder | Rebuild cannot invent them |
| Titles, notes, tags, favorite, review status | `library-v1.json` in the tape | The catalog can be rebuilt from the sidecar |
| Project list | `projects-v1.json` at the library root, plus IDs stored on tapes | Tapes can recover an association if the registry file is gone |
| Collections | `collections-v1.json` at the library root | Independent of any one Logic project |
| Jobs and Music export history | `Jobs/` and `MusicExports/` | Interrupted Music imports without a saved Music ID are not retried blindly |
| Search index | `~/Library/Application Support/Sketch Tape/Catalogs/<hash of library path>.sqlite` | **Refresh** or **Rebuild** recreates it. A corrupt catalog is quarantined on explicit Rebuild |

A project is a UUID you create, join, or fork from the plug-in’s Project menu. It is not Logic’s file path, and Sketch Tape does not learn the path. Renaming the project does not rename old tapes by itself. A duplicated Logic project keeps the UUID until you fork it. Legacy tapes with no project stay unassigned and show up when the project filter is off. New recordings store the current UUID. Changing the association does not rewrite tapes already made.

Annotation saves carry a revision. A stale save fails and you reload. The sidecar is written with a temp file, fsync, and rename. The catalog is updated after that. If indexing fails, the sidecar still holds the text.

**Deviation from the library request.** The request described a fuller set of SQL tables for projects, tags, collections, jobs, and Music. Those objects live in the JSON files. The catalog’s recording search indexes titles, notes, project, track, tags, marker text, and Idea text. Collection names are not in that search index. The plug-in’s compact list still scans folders. It does not read this SQLite file.

**Status.** Revision checks, search, catalog rebuild, relocation, and duplicate-UUID detection are **automated**. Two real Logic projects, Save As, and several instances in one session are **still open**.

## Annotations and collections

In the Library, select a recording to edit title, notes, tags, favorite, and status (Unreviewed, Keep, Used, Archived). Edits autosave and flush before you switch recordings or quit. Markers and Ideas are listed from the tape’s existing edit sidecar. Jumping to one seeks playback. The Library does not move the marker.

The plug-in still creates markers. The older name Infinity Shelf does not appear in the current editor. Ideas remain in `edits-v1.json` and show in the Library. Creating an Idea from the current plug-in UI is not the path this note traces. The edit API and tests still cover Idea ranges and attachments (`tests/MarkerEdits.cpp`).

Collections are ordered lists of recording UUIDs. They can mix projects. Deleting a collection does not delete tapes. Missing members stay in the list. Artwork, genre, year, per-track titles, and collection duplication were requested and are not in the UI.

Bulk actions on selected rows: favorite, add tag, reassign project, add to a collection, WAV export, AAC at 256 kbps, and lossless archive. Each job is a file under `Jobs/` with a per-item result.

**Status.** Annotation and collection round-trips are **automated**. A full quit/reopen annotation pass on a disposable library in a user session was still listed as remaining after the first Library validation. The later image smoke test did quit and reopen for a caption. Broader annotation acceptance is **still open**.

## Image attachments

**UI.** In the Library, pick a project (a recording is optional), a recording, or **Images** beside a marker or Idea. Paste with Command-V, drop files, or use Add Image. PNG, JPEG, TIFF, and HEIC/HEIF that ImageIO accepts are stored. One successful import opens the viewer with the caption focused. Captions, titles, notes, and tags autosave with the same revision rule as recording notes.

The viewer can fit, show actual pixels, zoom, pan, step, open the original, reveal it, and copy it. **Add association** links the same file to another project, recording, marker, or Idea. **Remove association** drops that link and leaves the file. **Move Image to Trash** removes every link and trashes the image folder.

**Capture.** **Capture Screenshot** uses a one-shot screen capture on macOS 14. It lists windows, displays, and a region, and it leaves the Library’s own process out of a display capture. Escape cancels. Screen Recording permission is requested only from that button. Paste and file import work on macOS 13 without it. The Capture helper is not required for these stills.

A Library screenshot attached only to a recording does not invent an audio frame. The Library is another process and does not know the sample the plug-in is on. Marker links store the marker’s frame. Idea links store the Idea’s start frame. Older companion snapshots can still be imported and may carry a frame from the clock map.

**Files.** Project images live under `LibraryMetadata/Projects/<project UUID>/Images/<image UUID>/`. Images first attached to a recording, marker, or Idea live under that tape’s `Media/Attachments-v1/<image UUID>/`. Each folder has the original file, `image-v1.json`, and disposable thumbnails. The catalog schema is user version 2 and can be rebuilt from those folders.

**Status.** Import limits, associations, repair by hash, legacy snapshot migration, and an isolated pasteboard are **automated** (`tests/Images.mm`, `tests/Clipboard.swift`). A logged-in smoke test imported a file, showed the viewer, saved a caption, and found it after relaunch. Permission prompts, multiple displays, capturing a Logic window while audio continues, and opening Images from the installed plug-in are **still open**.

## Video

**UI.** In the plug-in, expand **Video & Capture**. **SNAPSHOT** asks the helper for a desktop, region, or window still and stores it on the tape. **Start Video** records desktop, camera, or both after audio is already running. **Stop Video** finalizes. Pausing audio with the Record button does not by itself end video. Starting a new tape or closing the project does. **Review Media** plays snapshots and muted video beside the audio preview. **Export Video** renders a 1080p MP4 of the selected audio plus the chosen layout.

**Code.** `src/CapturePanel.cpp` and `src/CaptureLaunch.mm` write JSON requests to `~/Library/Application Support/Sketch Tape/Capture-v1`. The helper is `companion/*.swift`. It owns permissions, the region outline, devices, and encoding. Audio for the exported movie comes from the tape. The picture keeps its own timestamps and is lined up with `clock.map`. Gaps in the picture are black. Review follows the audio cursor approximately.

**Status.** A synthetic export test with generated pictures and timestamps is recorded in `VALIDATION.md`. Live camera, real displays, and a long Logic session are **still open**. The library request told later work to leave video alone. The helper is still in the tree and still builds.

## Archive formats

Capture always starts as float32 CAF (`audio.caf`). **Archive** in the Library can replace that master with a WavPack file after a bit-exact check. `media-v1.json` then points at the `.wv` file. Timing, markers, and annotations stay. WAV exports already sitting in `Exports/` stay, so a Logic project that references them keeps those paths.

Older Sketch Tape versions read `audio.caf` only. After the CAF is removed, those versions cannot play the tape. The UI warns before replacement. Cancelling before publication leaves the CAF. AAC export writes a separate listening copy at 128, 192, or 256 kbps and checks the decoded length. It does not become the master. The request’s destructive AAC replacement is not available.

Standalone playback of a WavPack tape currently writes a cached `Preview-*.wav` under `Exports/`. Those caches are not removed automatically. Direct playback from WavPack was requested and is not what the player does today.

**Status.** Bit-exact WavPack, seek, refusal while a writer or reader holds the tape, and non-destructive AAC are **automated** (`tests/Media.cpp`). A long archive, killing the process mid-publish, and dragging a restored WAV in Logic are **still open**.

## Music export

From a collection, the Library can create or reuse a Music playlist, or fill a personal album’s track fields. It keeps AAC copies because Music may point at them, stores the playlist and track IDs, skips items already imported, and updates metadata on a repeat export. An import that was interrupted before an ID was saved is refused on retry so a second run does not create a blind duplicate.

This is local Music on this Mac. The app’s Apple Events description says it imports the recordings you select and creates the playlists you chose. Nothing in the tests establishes iCloud or an iPhone copy.

**Status.** A two-track automation double covers order, album fields, saved IDs, repeat export, and a denied-permission error (`tests/Music.mm`). A real Music library, artwork, and the permission prompt are **still open**.

## Conflict to remember

The original recorder brief had no library, no catalog, and no Music export. Those arrived in `docs/library-request.md` and were built as a development slice, not as every checkbox in `docs/library-requirements.md`. Treat the requirements file as the backlog. Treat this note and `docs/library-implementation.md` as what the tree does. Audio capture remains the path that must keep working when the Library is absent.
