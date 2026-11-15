# Sketch Tape Library development implementation

This document describes the implemented development build, not a completed release of every item in the supplied specification. The full request is retained in `library-request.md`. Existing uncommitted Recording/Playback work was preserved; video code was not edited by this implementation.

## Build and launch

Run `./scripts/build.sh`. This builds the existing AU, recorder tests, optional video helper, and the new `library_app` target. Launch `build/Sketch Tape Library.app` from Finder. No server, Node runtime, account, or Logic process is needed. Ordinary builds do not install either the AU or Library.

To install the Library separately, run `./scripts/install-library.sh`, optionally passing an installation directory. It refuses to overwrite an existing installation. Open the application once to register `sketchtape-library://open`. The plugin's Stored Recordings > Open Library command sends the selected library root, project UUID, and recording UUID through that URL. If the app is absent, the plugin reports the launch failure. AU bundle ID, manufacturer, and subtype are unchanged.

The Library uses the selected filesystem library and a local catalog under `~/Library/Application Support/Sketch Tape/Catalogs/<SHA256 of standardized root path>.sqlite`. This keeps SQLite WAL off an external/network recording volume. A relocated library gets a new rebuildable catalog. It does not move, duplicate, or rewrite the source audio during indexing.

## What works

- New recordings capture a logical project UUID separately from session and plugin instance UUIDs. Plugin state preserves project association. Project names are never used as identity.
- Stored Recordings defaults to “Show only this project's files” on every opening, scans on a background thread, shows title/favorite, project, track, date, duration, size, and encoding, and offers optional Tags through its column menu.
- The Project menu can fork/create an association, select a project represented by a tape, copy its UUID, or join an ID copied from another instance. Project association changes affect new recordings. A copied Logic project deliberately retains the UUID until the user forks it. Legacy tapes remain unassigned and appear with the filter unchecked.
- The standalone app browses/searches a paginated SQLite FTS5 index, displays waveform overviews, plays/pauses/stops/seeks independently of Logic, navigates markers/Ideas, and edits titles, notes, tags, favorites, and review status. Observed/retained/fallback musical context is labeled. Annotation edits autosave and are flushed before switching records or quitting.
- Bulk favorite/unfavorite, add-tag, project reassignment, add-to-collection, WAV export, AAC 256 kbps export, and verified lossless archiving are available for selected records. Each conversion/export job is persisted with per-item results. Archive cancellation is checked between encoding/verification blocks; other exports cancel between files.
- Collections persist independently of SQLite, contain ordered unique recording UUIDs from any project, support title/artist/description edits, reorder/removal, and deletion without deleting recordings. Missing member references remain intact.
- WavPack 5.8.1 preserves the IEEE float32 bit patterns. The recorder still captures native float32 CAF without resampling. A shared reader handles legacy CAF and archived WavPack in preview, frame reads, fine-resolution peaks, and WAV/RF64 export.
- AAC export is a separate lossy listening copy, never a replacement for the original. The encoder decodes the entire result and checks its sample rate, channel count, and decoded frame count before publishing it. WAV retains float32 samples and the existing BWF behavior.
- Music collection export prepares retained AAC copies, creates a playlist or uses an existing one, sets track/artist/album/album-artist/order metadata, stores persistent Music identifiers, avoids reimporting tracked items, and verifies playlist membership/order. Re-export updates metadata on previously imported tracks. Export files are retained because Music may reference them. This is local Music integration, not public distribution or verified cloud/iPhone sync.
- The plugin reports accepted payload estimate, committed payload, tape/project/library totals, and free space on the actual destination volume. Filesystem measurement runs on a detached worker with shared lifetime state. Storage settings persist warning/critical/hard-reserve thresholds in plugin state. The existing writer reserve contract remains in effect, with changes applied at the next recording.

## Architecture and realtime isolation

`recorder` remains the capture/storage library. `Media.h/.mm` adds the frame reader, verified WavPack archive conversion, and non-destructive AAC export. WavPack is statically linked from the unmodified vendored portable source; provenance and SHA-256 are in `third_party/wavpack/ORIGIN.md`, license in `COPYING`.

`sketch_library` (`Library.h/.mm`) supplies durable annotations, catalog operations, collections, job records, storage accounting, and Music scripting. Its JSON bridge is version 1, with named operations and stable recording IDs. There is no arbitrary SQL, shell, or destination-path operation exposed to the web UI. Record IDs are resolved within the explicitly selected library, verified against the tape manifest, and symlink escapes are refused.

`library/main.swift` owns the AppKit window, WKWebView, native folder chooser, AVAudioPlayer, URL activation, and bridge. Only the bundled main document can call the bridge; navigation outside it is blocked, and CSP denies external resources. The web resources use HTML, vanilla JavaScript, and a small local stylesheet matching the plugin colors. **Deviation:** Bootstrap was not added; the interface has no third-party web dependency.

Library queries, conversion jobs, and status/cancellation use separate native queues. Conversion and Music calls do not block WebKit's main thread. No database, filesystem scan, WebKit, AppleScript, or conversion work was added to `processBlock` or the recorder packet queue. Playback readers perform decoding on their existing reader thread.

## Durable formats

The original `recording.json` v1 contract remains intact. New checkpoints add `projectId`, `sampleFormat`, `sourceApplication`, `updatedUTC`, `finalizedUTC`, and `originalMediaPath`. Existing timing, markers, Ideas, waveform caches, exports and video sidecars retain their formats.

### Per tape

- `library-v1.json`: `version:1`, `recordingId`, monotonic `revision`, `updatedUTC`, and optional title/notes/tags/favorite/status/projectId/projectName/artist. Unknown existing fields are preserved. Each update requires the caller's expected revision; stale saves fail instead of silently overwriting newer text. A separate `.library.lock` serializes updates. `.edits.lock` and `edits-v1.json` remain exclusively owned by existing marker/Idea code.
- `media-v1.json`: `version:1`, recording UUID, relative immutable `.wv` filename, codec `wavpack`, `verification:bit-exact`, original physical byte count, original frames/rate/channels. Its presence selects the current master; absence means legacy `audio.caf`. It must match the recording UUID and cannot escape the tape directory.
- `Exports/`: unique WAV/AAC files. Music exports are retained permanently until explicit user cleanup. Standalone WavPack preview materializes a cached `Preview-<asset>.wav` here. These caches currently require manual cleanup and consume space; preview is not streamed directly from WavPack into AVAudioPlayer.

### Library root

- `projects-v1.json`: versioned project registry; UUID, name, creation/update timestamps. Tape-embedded project IDs/names recover associations if the registry is absent. Instances are represented in tape/checkpoint metadata, not a separate complete instance registry.
- `collections-v1.json`: version 1, revision, array of collections with ID/title/artist/description/ordered recording IDs/update timestamp. One root lock serializes updates; revisions detect stale collection changes.
- `Jobs/<UUID>.json`: version 1, operation/status/timestamps/progress, ordered per-recording status/error/export-path results. A job lease prevents concurrent execution. `.cancel` requests cancellation. Queued jobs may be resumed. Running jobs whose lease vanished are reported as interrupted; they are not silently retried.
- `MusicExports/<collection UUID>.json`: version 1, playlist ID, per-recording track ID, durable export path, original asset identity, import status and errors. An interrupted import without a persisted Music ID is refused on retry to avoid blind duplicate imports. Such ambiguity requires checking Music manually.

Metadata writes use unique temporary files, file fsync, rename, then parent-directory fsync. Sidecars remain authoritative if indexing subsequently fails. A retry with a stale revision fails visibly; reloading retrieves the durable edit.

## Catalog v1

SQLite `user_version=1`; table `recordings` is keyed by UUID with unique current path, project/date/title/bytes/duration/favorite/JSON/missing fields. `recording_project` indexes project/date. FTS5 `search` indexes titles, notes, project/track context, tags, marker text, and Idea text. Queries use bound parameters, whitelisted sort orders, and at most 500 rows (UI pages: 200). WAL and a 3-second busy timeout support independent readers/writers.

**Deviation:** the proposed normalized projects/assets/tags/collections/jobs/music tables have not all been added. Their authoritative data lives in portable JSON. Collections and job lists are not SQL-indexed. The plugin's compact browser still scans tape summaries asynchronously rather than using this catalog. Marker/Idea search updates on refresh.

Refresh is idempotent, detects moved folders by UUID, rejects ambiguous duplicate UUIDs, preserves missing records, and never treats a missing volume as deletion. Refresh takes tape/annotation leases while reading and indexing, so a stale scan cannot overwrite a newer sidecar revision. Rebuild recreates a missing catalog. On explicit Rebuild, a corrupt catalog is quarantined with its WAL/SHM files, then recreated. A separate catalog lease excludes concurrent catalog replacement. Future schema versions are refused.

## Lock ordering and archive transaction

1. Catalog coordination lease (shared for ordinary requests, exclusive for explicit rebuild).
2. Optional job or Music export lease.
3. Tape directory lease: shared for readers/annotation work; exclusive for replacement.
4. `active-v1.lock`: exclusive nonblocking for replacement, refusing both recording and paused live writers.
5. Annotation lock when changing or indexing annotations.
6. Short SQLite transaction after source inspection.

The archive obtains the exclusive tape and writer leases and requires a finalized complete checkpoint. A conservative temporary budget includes source size plus 25% and the 512 MiB conversion reserve. It writes a unique `.part` WavPack, flushes it, decodes the whole stream and compares IEEE bit patterns, validates sample count/rate/channels and decoder checksums, publishes the new immutable media file, fsyncs the directory, publishes/fsyncs `media-v1.json`, and only then optionally unlinks the original CAF and fsyncs again. UUID, timing maps, marker coordinates and all annotations are preserved.

Before publication, cancellation/failure preserves CAF. After durable publication, WavPack is independently playable whether or not CAF deletion finished. A crash can leave a harmless orphan `.part` or unpublished archive; no automatic orphan deletion is implemented. A later catalog refresh recognizes the published current master. The plugin's reader and the standalone player's directory leases prevent archive replacement during audition.

**Compatibility:** older installed plugins that only know `audio.caf` cannot play a tape after its CAF is removed. Keep an original backup or retain CAF when using the lower-level archive service. The UI warns before replacement. Materialized WAV exports are not deleted or relocated, preserving external Logic file references.

## Current limits and remaining acceptance work

The implementation is substantial but the supplied specification is **not fully complete**. The following are not claimed as finished:

- Destructive AAC master replacement, AAC current-master decoding in the plugin, and its archive transaction/seek-delay guarantees. AAC is export-only; original samples are preserved.
- ALAC exports, user-selectable PCM export formats, naming templates, per-item title/disc overrides, artwork/genre/year, collection duplication and a complete album metadata editor.
- Full relational catalog schema/migrations beyond v1; collection-name FTS; advanced date/tag/duration/status filter controls; all-filtered selection across pages; Shift/Command selection; plugin-side annotation/bulk controls; configurable columns in the standalone table.
- Detailed normalized project descriptions/locations and instance registry; automatic Logic project-path identification; automatic detection of Save As. Explicit joining/forking is provided instead.
- Automatic low-space suspension of every background job, configurable conversion reserve, combined concurrent-writer remaining-time estimates, and a dedicated storage dashboard/cache cleanup tool. Each conversion checks available space, but unrelated concurrent writers can consume it afterward; IO failures preserve masters.
- Direct streaming WavPack playback in the standalone app; automatic waveform rebuilding for missing caches; live standalone audition of unfinished tapes.
- Music artwork/file tagging before import, persistent Music jobs/progress/cancellation, per-export destination history beyond one playlist per collection, changed-source replacement confirmation, and automatic resolution of interrupted imports. Real Music behavior and permissions still need a logged-in user-session acceptance test. No cloud/iPhone availability is inferred.
- Full process-kill fault injection at every publication step, many-hour archive performance, thousands-of-recordings benchmarks, physical low-space/external-volume tests, multi-Logic-instance host tests, AU validation and real Logic drag/restore tests for this build.

The code explicitly withholds unsupported destructive conversion rather than presenting a nonfunctional UI as completed work.
