I reviewed the technical handoff for Sketch Tape 0.4.0 and incorporated the features we've discussed into an implementation specification. The document below is written as instructions to a coding model, with enough architectural detail to work against the existing repository rather than redesigning the plugin from scratch.&#x20;

Pasted text(2).txt



Three findings from the source significantly affect the implementation:

- The recorder uses 32-bit floating-point CAF files, not WAV as we'd previously assumed. Archival compression therefore requires changes to the storage and reading layers.
- Sketch Tape already has a sophisticated recording engine, including crash recovery, timing maps, markers, Ideas, waveform indexes, and export functionality. Those should be retained.
- There is no central database yet. The existing tape folders need to remain portable and independently recoverable even after SQLite is introduced.

I've also included the Music integration, collections, storage protection, lossless and lossy compression, a standalone macOS library, project filtering, bulk operations, migration requirements, and acceptance tests.

# Implementation instructions for Sketch Tape

# Sketch Tape — Audio Library, Project Management, Archiving, and Apple Music Integration

## Comprehensive implementation specification for the existing application

**Target:** Sketch Tape 0.4.0 and subsequent development\
**Platform:** macOS, Apple Silicon, Logic Pro, Audio Unit v2\
**Organization:** MKP Works\
**Implementation priority:** Preserve the working audio recorder while adding comprehensive recording management.

---

# 1. YOUR ASSIGNMENT

You are working with an existing, functioning audio plugin named **Sketch Tape**.

You have been provided with a source-level technical handoff describing its architecture, existing functionality, storage format, lifecycle, build system, and tests.

Your assignment is to implement a major expansion of Sketch Tape's **audio recording library and management functionality**.

This is an implementation task, not merely a request for architectural suggestions or mockups.

Inspect the actual repository, reconcile this specification with the current source, implement the requested functionality incrementally, run tests, and report exactly what was completed.

Do not rebuild Sketch Tape from scratch.

Do not introduce unrelated audio-processing features.

Do not work on video recording, screenshot recording, ScreenCaptureKit, or the existing video companion functionality during this assignment.

Existing video-related code may remain in the repository and build system. Do not remove or destabilize it merely because the current development focus is audio.

## Primary objective

Transform Sketch Tape from a continuously recording audio scratchpad into an integrated system for:

1. Recording audio within the current Logic project.
2. Automatically retaining technical, musical, and project metadata.
3. Finding recordings quickly, especially recordings belonging to the current project.
4. Organizing recordings with titles, notes, tags, favorites, and markers.
5. Managing disk usage and compressing archived recordings.
6. Maintaining collections of complete recordings, independent of individual Logic projects.
7. Exporting selected recordings or complete collections to the macOS Music application as playlists or private albums.
8. Accessing the same library from Logic and from a standalone macOS application.

The result should feel like one coherent product.

## The most important product principle

**Recording must remain simple, reliable, transparent, and compatible with Logic.**

Library management is secondary to audio capture and must never degrade the recording engine.

All expensive indexing, database updates, conversion, file management, and Apple Music operations must occur outside the real-time audio callback.

---

# 2. EXISTING APPLICATION — PRESERVE THIS BASELINE

The current technical handoff describes Sketch Tape 0.4.0, based on commit `66e0af8` plus uncommitted Recording/Playback interface changes.

Inspect the actual working tree before making modifications.

The current architecture includes:

- JUCE 9.0.5.
- C++20 and Objective-C++.
- AUv2 insert effect.
- macOS 13+ support for the plugin.
- Apple Silicon builds.
- `Tape` and `Tape_AU` CMake targets.
- A JUCE-independent `recorder` static library.
- Native storage, timing, waveform, marker, preview, and export subsystems.

Important existing files include:

| File                                      | Responsibility                                              |
| ----------------------------------------- | ----------------------------------------------------------- |
| `src/Plugin.h`, `src/Plugin.cpp`          | Audio Unit processor, host state, tape selection, timing    |
| `src/Recorder.h`, `src/Recorder.cpp`      | Real-time capture and writer thread                         |
| `src/Storage.h`, `src/Storage.mm`         | CAF storage, checkpoints, indexes, exports, file operations |
| `src/Timeline.mm`                         | Mapping tape positions to project positions                 |
| `src/MusicalMap.h`, `src/MusicalMap.mm`   | Tempo and time-signature observations                       |
| `src/MarkerEdits.h`, `src/MarkerEdits.mm` | Markers, Ideas, metadata overlay and edit history           |
| `src/Preview.h`                           | Audition engine                                             |
| `src/Editor.cpp`                          | Existing JUCE interface and Stored Recordings table         |
| `src/TransportControls.h`                 | Transport presentation                                      |
| `src/RecordingState.h`                    | Recording state presentation                                |

### Important existing behavior

The recorder currently writes:

- `audio.caf`: little-endian interleaved 32-bit floating-point PCM.
- `recording.json`: recording checkpoint and metadata.
- `timing.jsonl`: timing observations.
- `passes.idx`: capture passages.
- `flags.idx` and `flags.jsonl`: legacy flags.
- `waveform.N`: waveform caches.
- `music.map`: tempo and meter observations.
- `clock.map`: host-time mapping.
- `edits-v1.json`: markers, Ideas, and editing history.

Other files and directories include `Exports/`, `Media/`, and locking files.

These are established storage contracts.

**Do not replace or invalidate these files without a thoroughly tested migration and compatibility strategy.**

### Preserve existing functionality

Maintain:

- Follow Transport and Free Record.
- Continuous capture.
- Pause and resume.
- New Recording.
- Existing Recording/Playback modes.
- All marker behavior.
- Pending and shifted marks.
- Idea ranges.
- The Infinity Shelf.
- Waveform rendering.
- Current audition and navigation.
- WAV/RF64 export.
- Existing drag-to-Logic behavior.
- BWF time-reference behavior where available.
- Undo/redo of supported metadata edits.
- Crash recovery and checkpointing.
- Tape-folder portability.
- Safe deletion and macOS Trash integration.

Existing capture must remain functional even when the new standalone Library application is not running.

---

# 3. PRODUCT STRUCTURE

Use three conceptual screens:

## A. Record

The existing recording-oriented interface inside the Logic plugin.

Primary responsibilities:

- Capture audio.
- Display recording state.
- Display current recording duration.
- Display current recording storage size.
- Display disk-space status.
- Set markers.
- Preserve waveform and transport behavior.
- Provide access to the current project's recordings.

The existing Recording/Playback distinction should remain functional.

Do not undertake an unnecessary redesign of the entire transport interface.

## B. Browse

A lightweight library browser, accessible inside Logic and in the standalone application.

Primary responsibilities:

- List stored recordings.
- Default to the current project.
- Search and sort.
- Preview audio.
- Display waveform information.
- Inspect markers and Ideas.
- Add titles, comments, tags, and favorites.
- Select recordings for bulk operations.
- Open recordings for more detailed management.

Browse should remain responsive even with thousands of recordings.

## C. Manage

A more comprehensive library-management interface, primarily in the standalone macOS application.

Primary responsibilities:

- Detailed metadata inspection.
- Bulk metadata editing.
- Storage reporting.
- Lossless archival compression.
- Lossy space-saving compression.
- Export to standard audio formats.
- Export to Music.
- Create and manage Collections.
- Build personal playlists and albums.
- Inspect completed and failed operations.
- Locate missing files and repair library references.

**Manage is not an audio editor.**

Do not implement cutting, trimming, crossfading, arranging, mixing, effects processing, or destructive waveform editing.

Playing audio, navigating markers, selecting complete recordings, and updating annotations are allowed.

---

# 4. STANDALONE MACOS APPLICATION

Create a new application:

**Sketch Tape Library.app**

This is separate from the existing Sketch Tape Capture video helper.

The standalone Library should open normally from Finder, Spotlight, or the Dock, even if Logic Pro is not running.

## Preferred architecture

Use:

- Swift for the application shell.
- SwiftUI or AppKit for the main application window, menus, and native integration.
- `WKWebView` for the primary library interface.
- HTML5 for layout.
- Bootstrap for styling.
- Plain vanilla JavaScript for interaction.
- Native Swift/C++ services for filesystem, audio, SQLite, and Music operations.

Reuse the application's existing C++ storage and data model wherever reasonable.

Avoid duplicating critical audio parsing or conversion logic in JavaScript.

### Why this architecture

The user prefers web-style application development.

The interface should be maintainable primarily through HTML, CSS, and JavaScript.

However, the result should behave as a normal native Mac application.

No HTTP server is required for normal operation.

Bundle the web resources within the application, and expose a carefully defined native interface to JavaScript.

### Native bridge

Implement an asynchronous, typed, versioned bridge between the HTML interface and native services.

Suggested operations include:

- `listProjects`
- `listRecordings`
- `getRecording`
- `updateRecordingMetadata`
- `getMarkers`
- `getStorageStatistics`
- `listCollections`
- `createCollection`
- `updateCollection`
- `createArchiveJob`
- `createExportJob`
- `exportCollectionToMusic`
- `getJobStatus`
- `cancelJob`
- `revealInFinder`

These are conceptual API names; adapt them to the existing code architecture.

Do not allow arbitrary SQL execution, unrestricted filesystem paths, shell commands, or unvalidated native operations through JavaScript.

Use structured requests, stable identifiers, explicit error responses, and input validation.

### Browser compatibility

Structure the HTML/JavaScript code so that it could later be hosted through a localhost server.

However:

**Do not implement a local web server in this phase unless necessary for a specific technical requirement.**

The initial supported standalone interface is a native macOS application using embedded WebKit.

### Opening the application from Logic

Provide an **Open Library** action.

When invoked from the plugin:

1. Launch or activate Sketch Tape Library.app.
2. Pass the current project identifier.
3. Optionally pass a selected recording identifier.
4. Open the Library to the appropriate project or recording.

Use an appropriate macOS application activation or IPC mechanism.

Do not assume that merely opening a second process grants it access to the plugin's memory.

Keep the bridge secure and resilient to the companion application being absent.

---

# 5. PROJECT IDENTITY AND PROJECT-SCOPED RECORDINGS

This is a high-priority requirement.

## Default behavior

The Stored Recordings interface must contain the checkbox:

**[x] Show only this project's files**

It must default to checked whenever the plugin interface opens.

When checked, display only recordings assigned to the current logical project.

When unchecked, display recordings from every project in the selected library.

This setting should affect the visible list and search scope, not the underlying recordings.

### Critical identity requirement

Never identify a Logic project solely by its title.

Different projects may have the same name, and project names can change.

Introduce a persistent logical project identifier, such as a UUID.

Before doing so, inspect existing `session`, `sessionLabel`, `instance`, and serialized processor-state semantics.

Reuse existing identifiers only if their behavior actually meets the requirements.

Do not assume the existing per-plugin session identifier is automatically a reliable project-wide identifier.

### Project associations

Model:

- Logical project UUID.
- Display name.
- Optional project description.
- Creation and update timestamps.
- Host application.
- Optional known project location, when explicitly provided or reliably available.
- Association with one or more plugin instances.
- Association with recordings.

All recordings made while a project is active should automatically inherit that project UUID.

### Multiple plugin instances

A project may contain several Sketch Tape instances on different tracks or buses.

Their recordings must be groupable under one logical project.

Because AUv2 does not guarantee exposure of the Logic project name or file path, provide an explicit, convenient project association workflow when automatic identification is unavailable.

For example:

- Create a new logical project.
- Select an existing logical project.
- Assign another Sketch Tape instance to that project.

After association, persist the logical project ID in plugin state.

Avoid forcing the user to re-enter the association each time the project opens.

### Project copies and Save As

Handle project duplication carefully.

A copied Logic project may contain the same serialized project UUID.

Provide a mechanism for the user to distinguish:

- A reopened project.
- A deliberately renamed project.
- A copied project that should become a separate logical project.

Do not silently generate a different UUID on every restore.

Do not silently merge genuinely distinct projects merely because their names or serialized states match.

When reliable automatic differentiation is unavailable, present a clear association or fork option.

### Existing recordings

Legacy recordings without a trustworthy project UUID must remain visible.

Do not automatically combine every recording named `Untitled Project`.

Provide a simple bulk reassignment feature.

Preserve the original recording identity and creation information.

---

# 6. AUTOMATIC RECORDING METADATA

Every new recording must automatically capture all reliably available metadata.

Avoid requiring the user to fill out technical information manually.

Organize metadata into the following groups.

## 6.1 Recording identity

- Recording UUID.
- Project UUID.
- Plugin instance UUID where applicable.
- Session identifier.
- Track or bus label.
- Recording creation timestamp in UTC.
- Local timezone information.
- Last modification timestamp.
- Finalization timestamp.
- Original file location.
- Current archive location.
- Storage format.
- Recording state.
- Source application.

## 6.2 Audio properties

Store:

- Sample rate.
- Number of channels.
- Sample representation.
- Bit depth or equivalent representation.
- Total frames.
- Committed frames.
- Actual decoded duration.
- Exact duration in frame units.
- Duration in seconds.
- Current storage size in bytes.
- Original storage size in bytes.
- Compressed size in bytes, if applicable.
- Compression codec.
- Compression mode.
- Archive verification status.
- Source and current media checksums where useful.

Do not store only a formatted duration string.

Duration should be derived from frame count and sample rate, with exact frame information preserved.

Use appropriate 64-bit values for frame counts and sizes.

## 6.3 Musical context

Capture when available:

- Tempo.
- Time signature.
- Host sample position.
- PPQ position.
- Cycle state.
- Transport state.
- Relevant position or timecode origin.
- First and last recorded musical positions where meaningful.
- Existing timing and passage references.

The current timing journals already contain substantial musical information.

Reuse them.

Do not duplicate the entire timing history unnecessarily in SQLite.

Store indexed summaries in the catalog and preserve the detailed source maps in the tape folder.

### Dynamic timing

Tempo and meter can change during a recording.

Do not misrepresent a dynamically changing recording as if it necessarily had one fixed tempo.

Provide:

- Initial observed tempo.
- Initial observed meter.
- An indicator that tempo or meter changed.
- Access to the existing musical map when detailed timing is needed.

Retain the existing distinctions between host-observed, retained, and fallback timing information.

### Unknown values

Distinguish between:

- Observed from host.
- Manually entered.
- Derived.
- Estimated.
- Unavailable.

Never present fallback information as definitively reported by Logic.

## 6.4 File and storage metadata

Include:

- Relative media path.
- Actual physical size.
- Audio payload size when available.
- Sidecar and metadata overhead.
- Export-file sizes.
- Cache sizes.
- Archive size.
- Missing-file status.
- Integrity-check status.

Separate original capture metadata from current archived-media metadata.

These may differ after compression.

## 6.5 User metadata

Support:

- Editable display title.
- Notes or comments.
- Tags.
- Favorite state.
- Optional status: Unreviewed, Keep, Used, Archived.
- Existing markers.
- Existing Ideas.
- Collection associations.
- Optional musical persona/artist.

Keep annotations editable without modifying recorded audio.

---

# 7. AUDIO FORMAT AND PROJECT COMPATIBILITY

Recording compatibility is a non-negotiable requirement.

Sketch Tape is used to capture sound inside Logic and return that sound to the Logic project.

Therefore, the recording pipeline must not silently resample or downgrade audio to make archival storage easier.

## Source capture format

The existing engine captures 32-bit floating-point samples and stores them in CAF.

Preserve this behavior unless repository inspection reveals a concrete reason to change it.

Use the actual host audio sample rate and channel configuration.

Do not assume the plugin can obtain every Logic project recording or bounce preference.

The Audio Unit's 32-bit float stream is not necessarily identical to Logic's configured recording-file bit depth.

The primary requirement is:

**Capture the audio samples supplied to the plugin without avoidable quality loss or sample-rate conversion.**

## Existing drag and export behavior

Preserve the existing WAV/RF64 materialization and drag-to-Logic workflow.

When a user requests audio for use in a project:

- Produce an appropriate compatible audio file.
- Preserve duration and channels.
- Preserve exact samples when the recording remains lossless.
- Preserve source-timing information when available.
- Do not claim automatic placement at the original Logic position unless that behavior is actually implemented and verified.

The existing drag operation prepares WAV files under `Exports/`.

Extend this process when necessary to support archived recordings.

A recording's identity must not change because it was exported.

---

# 8. CENTRAL SQLITE CATALOG

Introduce SQLite as the searchable index for the audio library.

This is a major architectural change, so implement it carefully.

## Role of SQLite

SQLite should support:

- Fast searches.
- Filtering.
- Sorting.
- Project association.
- Collection management.
- Tags.
- Storage statistics.
- Job tracking.
- Music export tracking.
- Efficient access to recording metadata.

The database must not become a single point of failure for existing audio recordings.

### Fundamental rule

**The tape folders and durable sidecar metadata remain recoverable independently of SQLite.**

If the database is deleted or damaged, the application must be able to rebuild its catalog from the tape folders and portable metadata.

User-entered information must not exist exclusively in a disposable search index.

## Suggested schema

Adapt naming to the current codebase.

### `projects`

- `id`
- `name`
- `description`
- `host_application`
- `project_location`
- `created_at`
- `updated_at`

### `project_instances`

- `id`
- `project_id`
- `instance_id`
- `session_id`
- `track_label`
- `last_seen_at`

### `recordings`

- `id`
- `project_id`
- `instance_id`
- `session_id`
- `track_label`
- `title`
- `created_at`
- `finalized_at`
- `sample_rate`
- `channels`
- `sample_format`
- `total_frames`
- `committed_frames`
- `duration_seconds`
- `status`
- `favorite`
- `notes`
- `metadata_revision`

### `recording_assets`

- `id`
- `recording_id`
- `role`
- `relative_path`
- `codec`
- `sample_format`
- `sample_rate`
- `channels`
- `decoded_frames`
- `size_bytes`
- `checksum`
- `verification_status`
- `created_at`

Suggested asset roles include:

- Original master.
- Current master.
- Archived master.
- Export.
- Temporary materialization.

Use constraints so each recording has one clearly identified current master.

### `tags`

- `id`
- `name`
- `normalized_name`

### `recording_tags`

- `recording_id`
- `tag_id`

### `collections`

- `id`
- `title`
- `description`
- `artist`
- `album_artist`
- `artwork_path`
- `created_at`
- `updated_at`

### `collection_items`

- `id`
- `collection_id`
- `recording_id`
- `display_title`
- `ordinal`
- `disc_number`
- `notes`

Collection membership is independent of project membership.

### `jobs`

- `id`
- `operation`
- `status`
- `created_at`
- `started_at`
- `finished_at`
- `progress`
- `error_message`

### `job_items`

- `job_id`
- `recording_id`
- `status`
- `input_asset_id`
- `output_asset_id`
- `error_message`

### `music_exports`

- `id`
- `collection_id`
- `music_playlist_identifier`
- `music_playlist_name`
- `export_mode`
- `created_at`
- `last_verified_at`
- `status`

### `music_export_items`

- `music_export_id`
- `collection_item_id`
- `recording_id`
- `source_asset_id`
- `music_track_identifier`
- `export_file_path`
- `status`

Maintain clear foreign keys and appropriate uniqueness constraints.

## Full-text search

Use SQLite FTS5 for:

- Recording titles.
- Notes.
- Project names.
- Track labels.
- Tags.
- Collection names.
- Descriptions.

Do not repeatedly scan and concatenate every recording's metadata for each keystroke.

Keep the search index synchronized with durable metadata.

## Database concurrency

Use WAL mode where appropriate for local shared access.

Handle:

- Multiple plugin instances.
- The standalone Library application.
- Concurrent searches.
- Background indexing.
- Metadata changes.
- Compression and export jobs.

Keep transactions short.

Use a busy timeout and deterministic retry behavior.

Do not open the SQLite database from the audio callback.

A library's files may live on another volume, but SQLite WAL should remain on a suitable local filesystem rather than being placed on a network share.

## Persistent metadata

Determine which fields belong in existing `edits-v1.json` and which require additive sidecars.

Avoid rewriting or casually changing the existing marker and Idea schema.

A possible design is:

- Existing `recording.json` remains the recording checkpoint.
- Existing `edits-v1.json` remains the established marker/Idea edit overlay.
- New versioned sidecar metadata stores recording-level titles, notes, tags, project associations, and archive state.
- Portable collection definitions live at the library level.

The specific representation may differ, but it must support rebuilding SQLite.

## Reconciliation

Design an idempotent indexer that can:

- Discover old tapes.
- Recognize new tapes.
- Detect renamed folders.
- Update changed metadata.
- Recognize missing media.
- Reconcile completed compression jobs.
- Retain stable UUIDs.
- Avoid duplicate records after repeated scans.

Use version/revision tracking and deterministic conflict handling.

Never silently overwrite a newer user edit with stale database information.

---

# 9. USER INTERFACE — RECORD VIEW

Retain the existing native JUCE recording interface.

Add a compact, real-time-safe presentation of storage information.

## Required indicators

Display:

1. Current recording elapsed time.
2. Current recording size.
3. Current project's total storage usage.
4. Total library storage usage.
5. Available storage on the actual recording volume.

Suggested compact presentation:

`REC 00:14:22 | 397 MB | Project 8.4 GB | Library 64.2 GB | Free 218 GB`

The exact visual design should follow the current Sketch Tape theme.

Avoid overwhelming the recording interface with too many controls.

## Live size accounting

The current recorder distinguishes:

- Accepted frames.
- Committed frames.
- Physically available audio.

Preserve this distinction.

For active recording, distinguish an estimated size based on accepted frames from the physically committed file size.

Use the actual channel count and current sample representation.

For 32-bit float:

`estimatedAudioBytes = acceptedFrames × channels × 4`

Account separately for CAF headers, journals, and other files.

The UI should not imply that every accepted frame is already safely committed to disk.

## Update frequency

Refresh displayed statistics periodically from UI/control or worker state.

Do not enumerate directories, query disk capacity, or execute SQL within the render callback.

The interface should update even when no new audio buffers arrive, so Waiting and Paused states are represented accurately.

---

# 10. STORAGE MONITORING AND LOW-SPACE PROTECTION

An always-on recorder can consume substantial storage.

This must be handled proactively.

## Required storage statistics

Provide:

- Current recording's size.
- Current project's total size.
- Total Sketch Tape library size.
- Audio master storage.
- Exports storage.
- Temporary conversion storage.
- Index/cache storage.
- Available storage on the relevant volume.
- Optionally, estimated time until the configured reserve is reached.

Distinguish library data size from the actual installed application bundle size.

## Existing reserve

The recorder currently has a default free-space reserve of approximately 512 MiB.

Preserve the existing behavior until replacement protection is implemented and verified.

Add user-configurable thresholds rather than silently changing the existing policy.

Suggested defaults:

- Low-space warning: 20 GiB remaining.
- Critical warning: 5 GiB remaining.
- Hard safety reserve: configurable, with a safe default.
- Automatic compression: optional.

These values should be settings, not hard-coded assumptions.

## Monitoring behavior

Use native macOS volume-capacity APIs.

Check the volume containing the actual recording destination.

Do not assume that the home directory, library root, temporary directory, and export destination all use the same volume.

Where relevant, calculate space separately for each volume.

## Low-space actions

When the warning threshold is reached:

- Display a prominent but nonmodal warning.
- Show remaining capacity.
- Identify the affected volume.
- Offer to open Manage.
- Offer safe cleanup or archival actions.

At the critical threshold:

- Escalate the warning.
- Suspend nonessential background operations that consume more space.
- Prevent new large conversion jobs when there is insufficient capacity.

At the hard reserve:

- Safely stop further recording writes according to the recorder's established error behavior.
- Preserve the contiguous committed prefix.
- Attempt a valid final checkpoint.
- Report the precise failure.

Do not silently discard recordings.

## Multiple plugin instances

Account for concurrent writers.

A remaining-time estimate must consider the current combined write rate where practical.

It should be labeled as an estimate because available disk capacity can also change due to unrelated applications.

## No automatic age-based deletion

Do not delete recordings simply because they are old.

The entire product is designed around retaining potentially useful ideas.

Manual cleanup, bulk archiving, and explicit deletion are appropriate.

---

# 11. QUICK BROWSE INTERFACE

Extend the current Stored Recordings list.

## Required table fields

Support columns or equivalent display for:

- Recording title.
- Project.
- Track/bus.
- Date.
- Duration.
- Size.
- Audio format.
- Tags.
- Favorite state.
- Archive status.

Users should be able to choose which columns are visible.

Provide sorting by:

- Date.
- Name.
- Project.
- Track.
- Duration.
- Size.
- Archive status.

## Project filter

Place this above the recording table:

**[x] Show only this project's files**

Default checked inside Logic.

When unchecked, search and browse the entire selected library.

In the standalone app, opening from Logic should inherit the specified project scope. Opening the app independently may restore the last selected library scope, with a visible All Projects choice.

## Selection

Support:

- Single selection.
- Command-click multiple selection.
- Shift-click range selection.
- Select all filtered recordings.
- Clear selection.

Selection should work with bulk operations.

## Quick actions

Provide:

- Play or preview.
- Locate in Finder.
- Add/edit title.
- Add/edit notes.
- Add/remove tags.
- Toggle favorite.
- Open Manage.
- Add to Collection.
- Export.

Do not allow destructive compression of an active recording.

## Performance

Use:

- Indexed queries.
- Paginated or virtualized rows if needed.
- Cached waveform overviews.
- Asynchronous file inspection.

Avoid blocking the interface while scanning a large archive.

---

# 12. DETAILED MANAGE VIEW

The standalone application should provide a richer interface.

Suggested layout:

- Left sidebar: Projects, Collections, Favorites, Recent, All Recordings.
- Main pane: Searchable recording table.
- Details pane: Metadata, tags, notes, waveform, markers, storage, export history.
- Top toolbar: Search, filters, bulk actions.
- Bottom or secondary panel: Job queue and progress.

## Required details

For a selected recording, expose:

### Recording

- Title.
- Project.
- Track.
- Date.
- Duration.
- Exact frame count.
- Format.
- Sample rate.
- Channels.

### Storage

- Current master file.
- Current size.
- Original size.
- Archive format.
- Compression ratio.
- Space saved.
- File location.
- Verification status.

### Context

- Host application.
- Observed tempo/meter summary.
- Transport and timing information when available.
- Existing markers.
- Existing Ideas.

### Annotations

- Notes.
- Tags.
- Favorite.
- Status.
- Collection memberships.

### Actions

- Preview.
- Reveal in Finder.
- Export.
- Archive losslessly.
- Replace with space-saving audio.
- Add to Music.
- Add to Collection.

Use clear action names and explicit confirmation for irreversible operations.

---

# 13. AUDIO PREVIEW WITHOUT LOGIC

The standalone Library must play stored audio while Logic is closed.

The existing `Preview` implementation mixes into an AU host output and depends on host callbacks.

Therefore, the standalone application needs an independent audio-output path.

Investigate reusing its reader, buffering, and positioning logic while providing output through an appropriate native macOS audio engine.

Requirements:

- Play and pause.
- Stop.
- Seek.
- Display playback position.
- Display waveform.
- Inspect and navigate markers.
- Play mono and stereo correctly.
- Respect output-device sample-rate differences.
- Avoid glitchy blocking reads.
- Support finalized recordings.
- Optionally preview the committed prefix of active recordings safely.

Do not introduce audio editing.

For compressed recordings, use a decoder abstraction capable of providing frame-oriented audio to preview, waveform, and export operations.

Maintain accurate navigation after compression, especially near recording boundaries and markers.

---

# 14. AUDIO ARCHIVING AND COMPRESSION

This is a major feature.

There must be a clear distinction between:

1. Lossless archive compression.
2. Destructive, lossy space-saving compression.
3. Non-destructive export.

These are different operations.

## 14.1 General compression policy

Do not compress inside the real-time audio callback.

Do not require compression to occur while recording.

The capture engine should continue writing native 32-bit floating-point CAF.

Compression should operate on finalized recordings through an asynchronous worker or companion process.

### Never compress an engaged recording

Detect and refuse archival replacement of:

- An actively recording tape.
- A paused tape whose writer remains alive.
- Any tape with a conflicting writer or file-management lease.

Do not equate a paused UI state with a safely finalized tape.

Use the existing writer lease and locking conventions.

## 14.2 Lossless archival compression

Investigate and implement WavPack as a preferred option for preserving 32-bit floating-point audio.

The purpose is to reduce storage without changing the decoded sample data.

Requirements:

- Preserve sample rate.
- Preserve channel count.
- Preserve frame count.
- Preserve floating-point samples exactly.
- Preserve recording UUID.
- Preserve timing sidecars.
- Preserve markers and Ideas.
- Preserve project associations.
- Preserve metadata.
- Preserve export functionality.

Use pure lossless WavPack, not WavPack hybrid lossy mode.

For successful conversions, compare decoded samples with the original using strong validation rather than relying only on encoder exit status.

Prefer bit-exact comparison where supported by the format and implementation.

## 14.3 Lossy space-saving compression

Provide an explicitly irreversible option.

Suggested UI label:

**Replace master with compressed AAC — irreversible**

Offer configurable quality presets, such as:

- AAC 128 kbps.
- AAC 192 kbps.
- AAC 256 kbps.

Actual supported formats and encoder settings must be verified on macOS.

Display:

- Estimated destination size.
- Actual size after conversion.
- Expected percentage saved.
- Warning that the original samples cannot be reconstructed.

Do not describe this as lossless or reversible.

After successful replacement, the user should still be able to:

- Play the recording.
- Find it by title or tag.
- See original metadata.
- Navigate existing markers.
- Add it to Collections.
- Export a compatible audio file.
- Drag audio into Logic.

However, restoring a WAV from AAC does **not** restore the original quality.

The interface must make that distinction clear.

## 14.4 Storage abstraction

The existing storage engine assumes `audio.caf` contains interleaved float32 samples and uses known offsets.

Do not simply rename `audio.caf` or replace its contents with an incompatible codec.

Introduce a media-reader abstraction capable of supporting:

- Original CAF.
- Lossless WavPack.
- AAC archive.
- Future supported formats.

Keep the existing CAF reader working.

Before enabling removal of original CAF files, update and test every path that currently assumes CAF:

- Frame reads.
- Waveform generation.
- Preview.
- Marker navigation.
- Idea ranges.
- WAV export.
- Drag-to-Logic materialization.
- Library inspection.
- Integrity checks.
- Recovery.

The metadata must identify the current master asset and encoding.

Legacy tapes must remain readable.

Older installed plugin versions may not support newly compressed tapes; document this explicitly instead of claiming compatibility that has not been implemented.

## 14.5 Archive replacement transaction

Use a safe multi-step operation:

1. Verify the source recording is finalized and not locked for writing.
2. Confirm adequate free space on all relevant volumes.
3. Create a unique conversion job.
4. Write compressed output to a temporary destination.
5. Finalize and flush the encoded file.
6. Decode and validate the result.
7. Compare duration, frame count, channels, and sample rate.
8. For lossless encoding, verify decoded sample identity.
9. Atomically publish the new asset reference.
10. Update durable sidecar metadata.
11. Reconcile the SQLite catalog.
12. Remove the original source only after successful verification and durable publication.
13. Record the final job result and space savings.

A crash at any step must not leave the recording with no valid playable master.

Make conversion jobs restartable or safely recoverable.

For lossy codecs, handle encoder delay, padding, and seeking so markers remain aligned with the original tape timeline.

If exact temporal preservation cannot be guaranteed, do not delete the source until the issue is resolved.

## 14.6 Temporary storage

Remember that converting a large recording may temporarily require both original and compressed versions.

If intermediate WAV materialization is necessary, that may require still more space.

Calculate a conservative temporary-space budget.

Do not start a conversion when doing so threatens the recorder's safety reserve.

## 14.7 Batch compression

Support:

- Compress selected recordings.
- Compress all recordings in a project.
- Compress a Collection.
- Compress all eligible finalized recordings.
- Compress recordings matching a filter.

Provide progress information for each recording.

Allow cancellation between files and during an individual conversion where supported.

A cancellation must not damage the current master.

If a batch partly fails, preserve successful results and report unsuccessful items without pretending the entire batch succeeded.

---

# 15. RECORDING IDENTITY MUST SURVIVE COMPRESSION

A recording's UUID is its permanent logical identity.

The recording is not its filename.

An example:

Recording:

`recording UUID: 1042...`

Initial master:

`audio.caf`

After lossless archive:

`audio.wv`

After optional destructive compression:

`audio.m4a`

These are successive storage representations associated with the same logical recording.

Its:

- Project association.
- Creation time.
- Title.
- Tags.
- Notes.
- Markers.
- Ideas.
- Collection memberships.

must remain intact.

### Original timing coordinates

Preserve original tape-frame coordinates as the authoritative time domain for markers and Ideas.

Do not reassign marker identifiers or casually rebase positions during encoding.

If archive output uses a different sample rate, store the necessary mapping and avoid accumulated rounding or drift.

Ideally, archive masters should preserve source sample rate.

### External references

The internal Sketch Tape UUID will continue to work, but an external Logic project that already references a materialized WAV file may depend on that file's path.

Do not assume updating the SQLite catalog updates Logic's external audio-file references.

Treat existing exports as potentially used by other Logic projects.

Warn before removing externally referenced material where dependency information is uncertain.

---

# 16. EXPORT FORMATS

Provide non-destructive export operations for complete recordings.

Required initial options:

- WAV with the source sample representation where practical.
- WAV using a selected compatible format.
- AAC at selected quality.
- Apple Lossless when the source can be represented appropriately.
- Original media format, when useful.

Use native macOS audio conversion facilities where appropriate.

Keep export separate from archive replacement.

Export should normally leave the current master unchanged.

Support:

- One recording.
- Multiple selected recordings.
- All recordings in a Collection.
- All recordings in a project.
- All matching a search/filter.

### Export naming

Provide editable naming patterns.

Examples:

`{project} - {track} - {date}`

`{collection} - {trackNumber} - {title}`

Sanitize filenames safely.

Do not overwrite an existing export without explicit user approval.

### Export management

Track generated exports separately from masters.

Do not count or report exported copies as if they were unique original recordings.

Provide cleanup for temporary exports while preserving explicitly saved exports.

---

# 17. COLLECTIONS — A FIRST-CLASS FEATURE

A Collection is a user-defined, ordered group of recordings.

It is independent of Logic project membership.

Examples:

- My Banana — All Takes.
- Sam the Rolling Stones — New Album.
- Best Guitar Ideas.
- November Keyboard Sketches.
- Songs to Review.
- Promising Instrumentals.

A Collection can contain recordings from multiple Logic projects.

## Collection metadata

Support:

- UUID.
- Title.
- Description.
- Artist/persona.
- Album artist.
- Optional artwork.
- Optional genre.
- Optional year.
- Ordered recording references.
- Per-item title overrides for export.
- Creation and update dates.

## Collection management

Provide:

- Create.
- Rename.
- Duplicate.
- Delete.
- Add selected recordings.
- Remove recordings.
- Change order.
- Edit export titles.
- View total duration.
- View total source storage.
- Preview recordings.
- Export all.

Deleting a Collection must not delete its member recordings.

A recording may belong to multiple Collections.

## Example: individual song takes

Project:

`My Banana`

Recordings:

- Take 01.
- Take 02.
- Take 03.
- Take 04.
- Take 05.
- Take 06.
- Take 07.
- Take 08.
- Take 09.
- Take 10.

The user selects the ten takes and chooses:

**Add to Collection → My Banana — Takes**

They can then export that Collection to their personal Music library.

## Example: album project

Artist:

`Sam the Rolling Stones`

Collection:

`New Album Sketches`

Contents:

1. My Banana.
2. Saturday Groove.
3. Midnight Instrumental.
4. Untitled Ballad.
5. Guitar Experiment.
6. The Long Road.
7. Studio Jam.
8. Keyboard Theme.
9. Second Movement.
10. Finale.

This Collection can function as a personal draft album.

No public music distribution functionality is required.

---

# 18. MACOS MUSIC APPLICATION INTEGRATION

Implement bulk export to the local macOS Music application.

This is for the user's **personal music library**, not publication to the public Apple Music streaming catalog.

The user should be able to select recordings and send them to Music without manually importing each file.

## Required modes

### A. Create playlist

Select recordings and choose:

**Export to Music → New Playlist**

User enters:

- Playlist name.
- Artist/persona, if desired.
- Track titles.
- Track order.
- Export format.
- Optional artwork and description.

Example:

`My Banana — Takes`

The application:

1. Exports all selected recordings to Music-compatible files.
2. Creates the playlist.
3. Imports the audio.
4. Adds the imported tracks.
5. Preserves the requested order.
6. Verifies successful import.
7. Reports the resulting playlist.

### B. Create personal album

Select recordings and choose:

**Export to Music → Personal Album**

User enters:

- Album title.
- Artist.
- Album artist.
- Year.
- Genre.
- Artwork.
- Track titles.
- Track order.
- Optional disc numbers.

The application exports the recordings with consistent album metadata.

The macOS Music app can then group them as a personal album.

This should not be represented as a public Apple Music release.

No distributor or public publishing service is required.

### C. Add to existing playlist

Allow users to select an existing playlist and add new recordings.

Do not create duplicate entries without an explicit option or user confirmation.

### D. Update a previous export

Store enough identifiers and export history to support:

- Re-exporting a Collection.
- Adding new tracks.
- Detecting previously exported recordings.
- Updating titles and metadata.
- Avoiding accidental duplicate imports.

Do not silently replace a track already in Music.

Offer an explicit replace/update workflow and report any limitations imposed by Music.

---

# 19. MUSIC INTEGRATION IMPLEMENTATION

Investigate the current Music application scripting dictionary.

A preferred approach is native Apple Events or AppleScript integration through the standalone Library application.

Do not make the Audio Unit process responsible for controlling the Music application.

## Implementation responsibilities

### Prepare files

Convert or materialize audio in a Music-compatible format.

Support AAC 256 kbps as a convenient default for portable listening.

Support Apple Lossless for compatible sources when requested.

### Metadata

Set, where supported:

- Title.
- Artist.
- Album.
- Album artist.
- Track number.
- Disc number.
- Genre.
- Year.
- Artwork.

Do not rely solely on filenames to communicate metadata.

Prefer tagging the exported file before importing it into Music.

### Import

Automate the local Music application.

Track imported item identifiers where possible.

Verify that the correct items were added.

### Playlist

Create or identify the destination playlist.

Add the exact imported items.

Verify track count and intended order.

### Album

Ensure shared album metadata is consistent across all album tracks.

Verify that Music groups the imported recordings as expected.

### Privacy

Treat these as personal recordings.

Do not automatically share playlists publicly or publish them on a Music profile.

A user-created playlist should remain private unless the user explicitly changes its visibility through an appropriate supported workflow.

### Permissions

Handle macOS Automation permission requirements.

Provide a descriptive permission prompt.

If permission is denied:

- Do not report success.
- Explain the failure.
- Provide an alternative export-to-folder workflow so the user can import files manually.

### Import-copy safety

The Music application may reference an external file instead of maintaining an independent copy, depending on user settings.

Do not delete a Music export that may still be referenced.

Prefer ensuring Music has its own durable copy, then verify the behavior.

Do not assume importing always copies files.

---

# 20. IPHONE AND APPLE MUSIC SYNC

A major use case is listening to Sketch Tape recordings on an iPhone.

The intended workflow is:

1. Record ideas in Logic.
2. Organize them in Sketch Tape.
3. Create a Collection.
4. Export the Collection to Music.
5. Let the user's configured Music library sync make it available on their phone.

The application should not implement its own Apple Music cloud-upload service.

It should use the local Music application.

## Sync limitations

Apple Music Sync Library depends on the user's account, subscription or applicable service, settings, network connectivity, and Apple's processing.

The app must distinguish:

- Successfully exported by Sketch Tape.
- Successfully imported into local Music.
- Added to the intended playlist or album.
- Available in the cloud.
- Available on the iPhone.

The first three can be verified locally.

The last two must not be claimed without appropriate evidence.

Apple documents a 200 MB per-file limit for its cloud music library.

Provide a warning when the destination file is likely to exceed applicable limits.

For ordinary listening, AAC exports are an appropriate default.

The local Music library should remain useful even without an Apple Music subscription.

---

# 21. BULK OPERATIONS

Bulk operations are a central product requirement, not an optional enhancement.

Support operations against:

- Multiple manually selected recordings.
- A whole project.
- A Collection.
- Favorites.
- Search/filter results.
- All eligible recordings.

## Required bulk actions

- Add tags.
- Remove tags.
- Set status.
- Toggle/set favorite.
- Assign project.
- Add to Collection.
- Losslessly archive.
- Lossily compress and replace.
- Export files.
- Export to Music playlist.
- Export as personal album.
- Reveal/locate.
- Delete, with explicit confirmation.

Use the same general selection and job system for these operations.

## Job queue

Create a persistent job queue for operations that can take significant time.

Statuses should include:

- Queued.
- Running.
- Completed.
- Partially completed.
- Failed.
- Cancelled.

Record per-item results.

Show progress, elapsed time, and errors.

Do not block the UI.

A failed file should not necessarily abort every other item in a batch.

## Operation safety

Prevent:

- Compression of active tapes.
- Deletion of active tapes.
- Duplicate concurrent replacement of the same master.
- Conflicting archive and delete operations.
- Unsafe changes during another writer's lease.
- Insufficient-space conversions.

Keep the existing tape lock and metadata edit lock conventions.

---

# 22. WORKING WITH EXISTING MARKERS AND IDEAS

Do not create a second competing marker system.

The existing marker/Idea implementation is substantial and should remain authoritative.

## Markers

Preserve:

- IDs.
- UUIDs.
- Frame positions.
- Names.
- Notes.
- Colors.
- Pending/resolved/unresolved states.
- Musical offsets.
- Undo/redo history.
- Timing provenance.

Surface relevant markers in the standalone Library.

Allow navigation to markers during preview.

Do not change their positions merely because a recording is compressed.

## Ideas

Existing Ideas are saved ranges within a tape.

Retain them.

Do not confuse them with Collections.

An Idea describes a meaningful passage inside a recording.

A Collection is an ordered group of complete recordings.

These serve different purposes.

## Current scope

The existing Infinity Shelf is implemented through `RecordingsTable` in Idea mode and scans the selected library.

Do not replace this functionality unnecessarily.

Integrate its metadata into search where appropriate, while keeping recording and Idea records conceptually distinct.

## No new audio editing

The user does not want the Manage application to become another waveform editor.

Maintain marker and Idea navigation, but defer new destructive range editing and arrangement functionality.

---

# 23. STORAGE REPORTING

Create a comprehensive storage dashboard.

## Library summary

Display:

- Number of recordings.
- Total recorded duration.
- Number of projects.
- Number of Collections.
- Total library size.
- Current master-audio storage.
- Exports storage.
- Temporary conversion storage.
- Cache/index storage.
- Space saved through compression.

## Project summary

Display:

- Project title.
- Recording count.
- Total duration.
- Total size.
- Largest recordings.
- Archived/unarchived counts.

## Recording summary

Display:

- Original size.
- Current size.
- Percentage saved.
- Format.
- Duration.
- Archive state.

## Sorting and filtering

Support questions such as:

- Which recordings are largest?
- Which projects use the most storage?
- Which recordings are longer than 30 minutes?
- Which recordings have not been compressed?
- Which recordings have no title or tags?
- Which recordings were recently exported?

## File accounting

Avoid double-counting hard links or shared assets where applicable.

Do not report file sizes from stale database records without checking or reconciling as appropriate.

When detailed totals are still being calculated, show a pending or approximate state.

---

# 24. SEARCH AND ANNOTATION WORKFLOW

Sketch Tape should make it extremely easy to describe a recording.

The user may make many recordings and rarely have time to organize them immediately.

## Fast annotation

Support a simple workflow:

1. Select recording.
2. Enter title.
3. Add note.
4. Add tags.
5. Toggle favorite.
6. Continue working.

Avoid requiring a modal Save operation for every text change.

Use debounced autosave with clear saved/pending/error feedback.

Do not lose text edits if the user changes selection or closes a window.

## Search examples

Support queries such as:

- `funk guitar`
- `My Banana`
- `chorus`
- `promising`
- `ambient`
- `piano`
- `Saturday Groove`

The search should consider user-authored metadata and project/track context.

Advanced filters should cover:

- Project.
- Date range.
- Track.
- Duration.
- Size.
- Favorite.
- Tag.
- Archive format.
- Recording status.

Do not require AI inference or cloud services for the initial search implementation.

---

# 25. FILE PORTABILITY AND RECOVERY

Tape portability is already an important design principle.

Preserve it.

A complete finalized tape folder should remain movable to another library location.

The new metadata system should not make a copied tape meaningless without its original SQLite catalog.

## Rebuild support

Provide a **Rebuild Library Index** operation.

It should:

1. Scan the selected library.
2. Validate manifests.
3. Read durable metadata.
4. Read asset/codec information.
5. Reconstruct recording records.
6. Reconstruct project associations where stored.
7. Reconstruct portable Collection information.
8. Rebuild full-text indexes.
9. Report unreadable or missing assets.
10. Leave the source tapes unchanged unless an explicit repair is authorized.

## Library relocation

Handle:

- Folder renames.
- Moved library roots.
- Missing external drives.
- Reconnected drives.
- Restored backups.
- Copied tape directories.

Prefer UUID resolution over pathname-only identity.

Do not treat a temporarily disconnected volume as proof that a recording should be deleted from the catalog.

## Compression recovery

A completed compressed recording must remain recoverable with its metadata.

A partially converted recording should retain a valid original master.

Do not claim crash safety based solely on an atomic rename without considering file flushes, catalog updates, and job-state persistence.

---

# 26. THREADING AND REAL-TIME RULES

These requirements are mandatory.

### Audio callback

Do not add:

- SQLite transactions.
- Filesystem enumeration.
- Compression.
- AppleScript.
- Network activity.
- WebKit activity.
- Synchronous interprocess requests.
- Blocking locks.
- Dynamic heavyweight object allocation.
- Complex metadata serialization.

Maintain bounded real-time work.

### Writer thread

Preserve the existing packet queue and checkpoint behavior.

Do not change packet ordering or frame accounting while implementing library features.

### Background workers

Use background execution for:

- Indexing.
- Storage enumeration.
- Waveform rebuilding.
- Audio conversion.
- Archive verification.
- Export.
- Music integration.
- File cleanup.

### UI thread

Do not block the UI while waiting for an encoder, database scan, file conversion, or Music application response.

### Locking

Review:

- `active-v1.lock`.
- `.edits.lock`.
- Directory leases.
- Recording worker lifetime.
- Existing serialized control operations.

Define and document lock ordering for any new operations.

Avoid deadlocks between preview, metadata edits, compression, deletion, and export.

---

# 27. BUILD AND DEPLOYMENT

Preserve the existing build architecture.

Current build entry point:

`./scripts/build.sh`

Existing AU output:

`build/Tape_artefacts/Release/AU/Sketch Tape.component`

Existing optional video helper:

`build/Sketch Tape Capture.app`

Add a separate build target for:

`Sketch Tape Library.app`

Use native macOS build tooling consistent with the existing project.

Do not introduce Electron or an unnecessarily large runtime.

Do not force a user to run a Node.js or Python server to use the Library.

## Application installation

Provide a separate installation workflow for the standalone Library.

Avoid replacing installed components during ordinary development builds unless explicitly requested.

Preserve the existing bundle ID and AU identifiers for the plugin:

- Bundle ID: `local.sketchaudio.sketchtape`
- AU type: `aufx`
- Subtype: `SkTp`
- Manufacturer: `SkAu`

Do not break existing Logic project compatibility.

## Signing and sandbox

The existing project uses local ad hoc signing.

Do not assume a production sandbox or App Group design has already been implemented.

Document the chosen sharing mechanism for the plugin and standalone Library.

Design it so notarization, sandboxing, and distribution can be addressed later without changing the database and media model.

Handle Music automation permissions independently of audio permissions.

---

# 28. IMPLEMENTATION PHASES

Implement in the following order.

Each phase must leave the application in a usable, testable state.

## Phase 0 — Repository audit and safety baseline

Before modifying behavior:

- Inspect the real source tree.
- Verify the current Git status.
- Preserve current uncommitted work.
- Identify the existing recording/preview changes.
- Confirm build dependencies.
- Run baseline tests.
- Map storage dependencies.
- Locate all direct assumptions about `audio.caf`.
- Identify current project/session/instance identity semantics.
- Identify all existing record-list scans.
- Review marker and Idea metadata serialization.
- Review locking behavior.

Produce a concise architecture and compatibility checklist.

Do not modify the video code except where a necessary shared build change requires it.

## Phase 1 — Project association and metadata

Implement:

- Persistent logical project IDs.
- Project assignment UI.
- Project-to-instance associations.
- Project-scoped recording display.
- Default-checked project filter.
- Recording metadata enrichment.
- Titles, notes, tags, favorites, status.
- Durable metadata storage.
- Compatibility with existing tapes.

Acceptance:

Existing recordings remain accessible and recording remains unaffected.

## Phase 2 — SQLite catalog and search

Implement:

- Schema and migrations.
- Catalog indexing.
- Rebuild functionality.
- FTS5 search.
- Project and recording queries.
- Filtering and sorting.
- Concurrency handling.
- Stable UUID-based indexing.

Acceptance:

The index can be deleted and rebuilt without losing media or persistent annotations.

## Phase 3 — Storage display and monitoring

Implement:

- Live current-recording size.
- Project and library totals.
- Volume free space.
- Configurable warning thresholds.
- Background storage calculations.
- Multiple-instance awareness.
- Safe handling of full disks.

Acceptance:

Storage monitoring does not create audio glitches or block the recorder.

## Phase 4 — Standalone Library

Implement:

- Native Mac application shell.
- WebKit interface.
- HTML/Bootstrap/vanilla JS.
- Native bridge.
- Browse and Manage.
- Playback without Logic.
- Search and annotations.
- Launch from plugin.

Acceptance:

The application can browse, preview, and annotate recordings with Logic closed.

## Phase 5 — Lossless archive support

Implement:

- Media-reader abstraction.
- WavPack lossless encoding and decoding.
- Verification.
- Atomic asset replacement.
- Job queue.
- Batch archiving.
- Restoration to WAV for Logic.
- Archive-state tracking.

Acceptance:

A losslessly archived recording has identical decoded samples and retains every relevant recording reference.

## Phase 6 — Lossy compression and export

Implement:

- AAC compression.
- Irreversible replacement workflow.
- Quality presets.
- Batch conversion.
- Export formats.
- Conversion warnings.
- Accurate marker timing.
- Temporary-space controls.

Acceptance:

Lossy archives remain searchable, playable, and exportable; the UI never suggests that their original quality can be restored.

## Phase 7 — Collections

Implement:

- Collection schema.
- Portable Collection metadata.
- UI management.
- Ordering.
- Artwork.
- Artist/persona.
- Cross-project membership.
- Bulk add/remove.
- Preview.

Acceptance:

A user can build a ten-track Collection from multiple projects and reorder it without modifying the source recordings.

## Phase 8 — Music integration

Implement:

- Apple Events/Music scripting.
- Permissions.
- Bulk audio preparation.
- Playlist creation.
- Personal album metadata.
- Add to existing playlist.
- Music track/playlist identifiers.
- Export history.
- Error handling.
- Duplicate prevention.

Acceptance:

A user can select ten recordings, export them in one operation, and find the intended tracks in a newly created Music playlist or personal album.

## Phase 9 — Hardening and complete regression testing

Complete:

- Interruption recovery.
- Database repair.
- Large-library performance tests.
- Long recordings.
- Multi-instance behavior.
- Low-disk-space scenarios.
- App relaunch.
- Logic relaunch.
- Project copy/rename.
- Archive recovery.
- Music error handling.
- Real Logic integration testing.

---

# 29. TEST REQUIREMENTS

Preserve and extend the current CTest suite.

Existing tests include:

- `engine`
- `long_caf`
- `processor`
- `recovery`
- `marker_edits`
- `recording_state`

All should remain passing.

Add targeted tests for new functionality.

## Project identity

- Project rename.
- Two projects with the same name.
- Multiple plugin instances in one project.
- Copied Logic project state.
- Missing project UUID.
- Legacy Untitled Project recordings.
- Filter checked and unchecked.

## Metadata

- Round-trip persistence.
- Tags.
- Favorites.
- Notes.
- Empty fields.
- Unicode.
- Concurrent edits.
- Recovery after catalog rebuild.
- Unknown host values.

## Storage

- Correct 32-bit float size calculation.
- Mono and stereo.
- Different sample rates.
- Active and committed frames.
- Large files.
- External volumes.
- Multiple active writers.
- Low-space warnings.
- Disk-write failures.

## SQLite

- Schema migration.
- Index rebuild.
- Duplicate UUID detection.
- Folder relocation.
- Concurrent reads/writes.
- Search correctness.
- Interrupted indexing.
- Corrupt catalog recovery.

## Compression

- Bit-exact lossless decode.
- Long-recording conversion.
- Cancellation.
- Missing destination.
- Insufficient disk space.
- Crash during encoding.
- Crash before/after asset publication.
- Compression while active: refused.
- Correct marker and Idea positions.
- Correct WAV export after archive.
- Correct waveform generation.
- Lossy decode and seek accuracy.

## Collections

- Add/remove.
- Reorder.
- Duplicate membership handling.
- Cross-project membership.
- Missing recording.
- Collection deletion without recording deletion.
- Collection recovery after catalog rebuild.

## Music

- Import multiple files.
- Playlist creation.
- Album metadata.
- Ordering.
- Duplicate prevention.
- Denied automation permission.
- Music not running.
- Music import failure.
- Partial completion.
- Re-export.
- Existing playlist update.
- Unsupported file format.
- Oversized cloud-library files.

Use test doubles for Music automation where practical.

Verify actual Music integration in a logged-in macOS user session.

Do not claim that simulated tests establish real Music library behavior.

---

# 30. REQUIRED END-TO-END ACCEPTANCE SCENARIOS

The finished application must support the following scenarios.

## Scenario A — Normal recording

1. Open a Logic project.
2. Insert Sketch Tape.
3. Record audio.
4. Confirm sample rate and channels.
5. Confirm project identity.
6. Observe elapsed time and running file size.
7. Add a marker.
8. Stop/finalize recording.
9. Drag audio into Logic.

Expected: Original working behavior is retained.

## Scenario B — Project-based browsing

1. Open Project A.
2. Create several recordings.
3. Open Project B.
4. Create several recordings.
5. Open Stored Recordings.

Expected: The list defaults to Project B.

Uncheck:

`Show only this project's files`

Expected: Both projects appear.

Recheck.

Expected: Only Project B appears.

## Scenario C — Standalone management

1. Close Logic.
2. Open Sketch Tape Library.app.
3. Browse recordings.
4. Play a recording.
5. Add a title.
6. Add tags.
7. Add a note.
8. Mark favorite.
9. Close and reopen Library.

Expected: All annotations persist.

## Scenario D — Lossless archive

1. Select finalized 32-bit float CAF recording.
2. Archive losslessly.
3. Verify encoded output.
4. Remove original only after successful verification.
5. Play archive.
6. Navigate markers.
7. Export WAV.
8. Compare exported audio with the original.

Expected: Samples, timing, and metadata are preserved.

## Scenario E — Destructive compression

1. Select an old recording.
2. Choose AAC 256 kbps replacement.
3. Review irreversible warning.
4. Confirm.
5. Wait for verification.
6. Inspect file size.
7. Preview.
8. Export to Logic-compatible WAV.

Expected: The recording works and occupies less storage, with the expected irreversible loss in fidelity.

## Scenario F — My Banana playlist

1. Select ten takes from the My Banana project.
2. Create Collection: `My Banana — Takes`.
3. Order takes.
4. Choose Export to Music.
5. Select New Playlist.
6. Export AAC 256 kbps.
7. Verify Music playlist.

Expected: Ten recordings are available in the chosen order.

The original Sketch Tape masters remain unchanged.

## Scenario G — Personal album

1. Select ten songs from multiple projects.
2. Create Collection: `New Album Sketches`.
3. Enter artist: `Sam the Rolling Stones`.
4. Enter album title, artwork and track order.
5. Export as Personal Album.

Expected: Music imports the ten songs with shared album metadata, in the intended sequence.

No public release is created.

## Scenario H — Index recovery

1. Back up the library.
2. Remove or corrupt a test copy of the SQLite catalog.
3. Rebuild from tape folders and durable metadata.

Expected: Recordings, IDs, projects, annotations, and portable Collections are recovered.

## Scenario I — Disk almost full

1. Simulate low available space.
2. Start or continue capture.
3. Observe warnings.
4. Attempt a large compression job.
5. Reach the configured hard reserve.

Expected: Unsafe conversion is rejected, recording is protected according to its error contract, and committed audio remains recoverable.

---

# 31. DESIGN AND PERFORMANCE STANDARDS

The interface should feel like a professional audio product, not a generic database management tool.

Use the existing Sketch Tape visual language.

Prioritize:

- Fast startup.
- Responsive interaction.
- Good keyboard navigation.
- Clear recording status.
- Clear irreversible-operation warnings.
- Consistent file-size formatting.
- Consistent durations.
- Sensible default sorting.
- Minimal modal dialogs.
- Effective bulk actions.
- Reliable progress reporting.
- Accessible controls.
- Clear errors.

Avoid feature creep.

Do not add:

- Audio effects.
- Multitrack mixing.
- Destructive audio editing.
- AI music generation.
- AI tagging.
- Cloud hosting.
- User accounts.
- Public streaming distribution.
- Video capture enhancements.
- A full web server.
- A new audio engine for the plugin.
- A replacement for Logic.

An independent playback mechanism in the standalone application is necessary; a replacement recording engine is not.

---

# 32. DOCUMENTATION

Update the repository documentation.

Add or revise documents for:

- Architecture.
- Project identity.
- Metadata schema.
- SQLite schema.
- Catalog rebuilding.
- Media asset abstraction.
- Compression safety.
- Recording compatibility.
- Library application.
- Music integration.
- Collection workflows.
- Build and installation.
- Permissions.
- Recovery procedures.
- Test coverage.

Document all new file formats and version numbers.

Document compatibility limitations honestly.

Do not modify established storage contracts without documenting the reason and migration.

---

# 33. DELIVERY REQUIREMENTS FOR THE CODING MODEL

Work against the current repository.

Do not simply return a design proposal.

Implement the work in dependency order.

For each completed phase:

1. Explain the architectural changes.
2. Identify changed and added files.
3. Document persistent-data changes.
4. Identify effects on real-time audio.
5. Describe migration and failure behavior.
6. Build the affected targets.
7. Run relevant tests.
8. Record unresolved limitations.

Maintain a checklist of all requirements.

Do not mark a requirement complete merely because its UI is present.

A feature is complete only when its underlying operation works, persists correctly, handles failure, and has meaningful verification.

If a phase requires access to an actual Logic or Music session that the environment does not provide, implement and test the available components, then explicitly identify the remaining manual host test.

Do not invent test results.

### Preserve current work

Avoid overwriting existing uncommitted changes.

Preserve all established AU identifiers and project compatibility.

Create new features through additive migrations wherever possible.

### Architectural discretion

You may make different implementation decisions from those suggested in this document if repository inspection demonstrates that another approach is safer or more maintainable.

However, you must preserve the functional requirements and explain any substantive change.

Do not silently omit difficult requirements.

### Final completion report

Provide:

- Implemented features.
- Modified files.
- New components.
- Database changes.
- New application targets.
- Tests run and results.
- Remaining host verification.
- Known limitations.
- Features deferred.
- Instructions to launch and use the result.

---

# 34. FINAL PRODUCT VISION

Sketch Tape should become a dependable, always-available memory for musical work.

A musician should be able to:

- Record continuously while working in Logic.
- Preserve the original project-compatible audio.
- See how much storage recording is consuming.
- Find a particular take months later.
- Search by project, title, tags, notes, and markers.
- Archive recordings losslessly.
- Save storage with explicitly destructive compression.
- Group complete recordings into Collections.
- Organize multiple takes of one song.
- Build a personal draft album across several projects.
- Export an entire Collection to the Mac Music application.
- Listen to recordings on an iPhone through the user's existing Music synchronization setup.

The recording plugin should remain fast and simple.

The standalone Library should provide organization and storage management without becoming a second digital audio workstation.

**Preserve the working recorder. Make recorded ideas easy to retrieve, preserve, organize, and listen to.**

That is the central objective of this development effort.

## Implementation considerations I verified

I checked several external technical points while preparing the specification. Apple supports using local HTML and JavaScript within `WKWebView`; WavPack documents lossless encoding of IEEE floating-point audio; SQLite WAL supports concurrent local readers and a writer; and macOS Music supports importing local files, organizing playlists, and setting album information.&#x20;

[image](https://www.google.com/s2/favicons?domain=https://developer.apple.com\&sz=32)

Apple Developer Documentation+5



For Music synchronization, Apple documents both Sync Library and the 200 MB-per-file cloud-library limit, so the instructions distinguish successful local import from confirmed iPhone availability.&#x20;

[image](https://www.google.com/s2/favicons?domain=https://support.apple.com\&sz=32)

Apple Support



One architectural choice is especially important: I specified that SQLite is a rebuildable catalog, not the sole owner of recordings or annotations. That preserves the portability and recovery model your existing recorder already uses, while giving the new Library application the powerful searching, organization, and bulk operations you want.