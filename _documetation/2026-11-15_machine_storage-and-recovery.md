# Storage and recovery, as of 2026-11-15

Machine reference for tape layout, identities, frame publication, reserves, crash recovery, relink, and migration. Pair with `2026-11-15_machine_ARCHITECTURE.md`. Labels: **implemented**, **automated**, **verified in Logic**, **still open**.

Default library root (**implemented**, `Tape::Tape()`): `File::userMusicDirectory()/Sketch Tape`, typically `~/Music/Sketch Tape`. Override is plug-in state attribute `root` (Settings → Choose Folder). The SQLite catalog is not inside this folder. It is `~/Library/Application Support/Sketch Tape/Catalogs/<SHA-256 of the standardized root>.sqlite`.

## Tape folder layout

Folder name (**implemented**, `Recorder::start` / `filePrefix`): `<project>_<track>_<YYYY-MM-DD>_<HH-MM-SS>_<8 chars of a UUID>`. `filePrefix` replaces `/`, `:`, `\`, and bytes under 32 with `_`, trims spaces and dots, caps each part at 72 bytes on a UTF-8 boundary, and falls back to `Untitled Project` and `Track`. The name is not the identity. Identity is the manifest UUID.

| Relative path | Role | Authority |
|---|---|---|
| `audio.caf` | Interleaved little-endian float32 LPCM. 68-byte header. Data chunk length is indefinite and runs to EOF. Read offset `68 + frame * channels * 4` | Capture master until `media-v1.json` exists |
| `media-v1.json` plus a sibling `.wv` | WavPack float32 master after a verified archive. `currentMedia()` selects it | Replaces CAF as the reader master. CAF may then be unlinked |
| `recording.json` | Version 1 checkpoint, atomic replace | Committed frame count and identities |
| `timing.jsonl` | Append-only observations, pass edges, gaps, stop/error | Timing and recovery of the journal prefix |
| `passes.idx` | Fixed-width pass records, ordered by frame | `passage()` binary search |
| `flags.idx`, `flags.jsonl` | Legacy marker offsets and context | Still readable. New UI marks go to the sidecar |
| `waveform.N` | Min/max peak pairs. Level 0 is 256 frames per bin | Cache. `scripts/rebuild-waveform.py` rebuilds a finalized tape |
| `music.map` | `frame bpm numerator denominator playing` | Musical map. Fallback is parsing `timing.jsonl` |
| `clock.map` | `frame uptimeNs hostClockFlag discontinuityFlag previousExclusiveEndNs` | Audio-to-host clock for video |
| `edits-v1.json`, `.edits.lock` | Markers, Ideas, undo/redo (512 commands) | Marker editor. Malformed file is reported, not overwritten |
| `library-v1.json`, `.library.lock` | Title, notes, tags, favorite, status, revision | Annotation sidecar |
| `active-v1.lock` | Exclusive writer lease. The lock lifetime matters. The name can remain after a crash | Guards trash and archive |
| `Exports/` | Drag WAVs, Save Selection copies, AAC, Music copies, WavPack preview caches | Keep files a Logic project references |
| `Media/` | Companion snapshots and movies (`<uuid>.json`, `.png`, `.mov`, `*.partial.mov`) | Video helper |
| `Media/Attachments-v1/<uuid>/` | Tape-owned images | Library images |
| Library root `projects-v1.json` | Project UUID registry | Recoverable from tape `projectId` if missing |
| Library root `collections-v1.json` | Ordered cross-project membership | Independent of SQLite |
| Library root `Jobs/<uuid>.json` | Batch job state. `.cancel` requests cancel. A vanished running lease is `interrupted` | Not auto-retried |
| Library root `MusicExports/<collection uuid>.json` | Playlist id, track ids, export paths | Retry without a stored Music id is refused |
| `LibraryMetadata/Projects/<project uuid>/Images/` | Project-owned images | Not inside the tape |
| `image-tombstones-v1.json` | UUIDs of legacy snapshots the user trashed | Stops refresh from reimporting that sidecar |

`DiskPass` records are two `int64` endpoints, one `double` locator, and one `int64` partial flag. Ranges are half-open.

Checkpoint keys written by `Storage::checkpoint` (**implemented**): `version`, `recording`, `instance`, `session`, `projectId`, `sampleFormat` (`float32`), `sourceApplication` (`Audio Unit host`), `label`, `sessionLabel`, `createdUTC`, `updatedUTC`, `finalizedUTC`, `originalMediaPath` (`audio.caf`), `timezone`, `utcOffsetSeconds`, `rate`, `clockBoot`, fallback tempo/meter, `channels`, `frames`, `final`, `openPass` (`-1` if none), `locator`, `partial`, `error`.

Unknown JSON fields in `library-v1.json` are preserved on update. Annotation writes: temp file, file fsync, rename, parent fsync. Revision mismatch throws. **automated** in `library`.

## Project and recording IDs

| ID | Where created | Stored | Meaning |
|---|---|---|---|
| Recording UUID | New tape, `recording.json` key `recording` | Manifest, plug-in state `recordingId` | The tape. Relink key |
| `instanceId` | `Tape` constructor, `uuid()` | Manifest `instance` only. Not in plug-in XML | Process-object id of the writer that created the tape |
| `sessionId` | `Tape` constructor | Manifest `session` and XML `sessionId` | Serialized with the insert. Distinct from the recording |
| `projectId` | `Tape` constructor, or fork/join/create in the Project menu | Manifest `projectId`, XML `projectId`, `projects-v1.json` | Logical project. Not a Logic path |
| Boot id | Writer, from wall clock minus Mach continuous time | Manifest `clockBoot` | Rejects stale uptime after restart. No privileged sysctl |
| Marker UUID | `createMarker` | `edits-v1.json`. Numeric ids above 2^52 plus legacy ordinals | Stable across rename. Legacy flags keep ordinals |
| Image UUID | Import | `image-v1.json` | One file, many links |
| Collection UUID | Library | `collections-v1.json` | Membership list |
| Job UUID | Library | `Jobs/` | One batch |

Calendar timestamps in the folder name are display only. Alignment uses host sample positions in the timing journal, plus the SMPTE origin. **implemented**.

A copied Logic project keeps `projectId` until the user forks. Legacy state with an empty `projectId` gets a new UUID once on restore (`setStateInformation`). **implemented**. **automated** for filter and state round-trip in the processor test. Logic Save As behavior is **still open**.

## Accepted versus committed frames

Three counts, and they diverge while recording:

| Count | API | Definition |
|---|---|---|
| Accepted | `Recorder::elapsed()` / atomic `accepted` | Frames copied into the ring by the callback. Live mark cursor uses `elapsed() - 1` while engaged |
| Committed | `Recorder::committed()` / atomic `written` | `frames` in the last successful `recording.json` replace |
| Readable | `inspect().frames` | `min(manifest frames, whole frames in the current master)`. A torn tail is excluded |

`exportWave` and `Preview::play` consume the readable prefix. A range past that prefix throws. **automated** (`unwritten range rejected`, `live checkpoint` at 256 frames).

Checkpoint interval is about 250 ms of writer time (`Recorder::run`, `ticks() + 250`), including while the ring is idle, and again on clean stop. Flush order: audio, journal, passes, music, clock, peak files, then atomic `recording.json`. **implemented**.

Loss window to state honestly: the interval since the last successful checkpoint, plus samples still in the 256-packet ring, plus whatever the OS has not flushed. A stalled disk extends it. Buffered writes are not a power-loss guarantee. **still open** as a power-pull test. Process-kill recovery of the committed prefix is **automated** (`tests/Recovery.cpp` and the torn-journal case in `tests/Engine.cpp`).

`openPass` on an interrupted tape is presented as partial through the committed end. Incomplete trailing index records sit past the readable count and are ignored. A torn last JSONL line does not block the checkpoint or the CAF. **automated**.

## Disk reserves

| Threshold | Default | Effect |
|---|---|---|
| Hard reserve `Settings::reserve` | 512 MiB (`536870912`) | `Recorder::start` fails if `space().available <= reserve`. Writer throws `Disk reserve reached` when free space drops to reserve + 64 KiB. State clamp on restore: 64 MiB … 1 TiB |
| Critical warning | 5 GiB | Editor prefix `CRITICAL SPACE`. Does not stop the writer |
| Low warning | 20 GiB | Editor prefix `LOW SPACE` |
| Archive budget | source size + 25% + 512 MiB | `archiveLossless` preflight |
| Image import | decode estimate + 512 MiB, plus 100 MiB / 40 megapixels / 16384 px per edge | Staging failure leaves the tape master |

UI copy in the storage dialog: warning ≥ critical ≥ reserve ≥ 0.0625 GiB, warning ≤ 1024 GiB. New values apply to the next recording for the writer reserve. **implemented**.

Overrun and a failed checkpoint end capture with `Status::error`, attempt a final error checkpoint, and keep the contiguous committed prefix. They do not stitch a hole into the timeline as valid audio. **automated** (`overrun`, `mid-capture checkpoint error`, `last checkpoint remains readable`).

Several processes can consume the free space between probes. Combined rate estimates and suspending every background job at the critical threshold were requested and are not a single coordinator. **still open**.

At 48 kHz stereo float32, audio is about 1.38 GB/hour per instance (2 channels × 4 bytes × 48000 × 3600). Exports and WavPack preview caches add more. The long CAF test writes past 4 GiB. **automated** historically (`long_caf`). Logic one-hour soak is **still open**.

## Crash recovery

1. Process death drops the POSIX lock on `active-v1.lock` and any reader lease.
2. Next `inspect` / load uses the last `recording.json` and the whole frames physically in the master.
3. Marker sidecars are independent of that lease. Current `createMarker` writes a resolved mark. It does not scan the lease to finish scheduled marks. Scheduled rows from older builds remain stored and are omitted from the resolved list (`state` must be 0).
4. A companion crash may leave `Media/*.partial.mov`. Finalized assets and the audio tape stay.
5. Archive crash before `media-v1.json` publication leaves CAF and possibly an orphan `.part`. No automatic orphan deleter. **implemented**. Fault injection at every publication step is **still open**.
6. Catalog crash: sidecars remain. Rebuild recreates SQLite. Explicit Rebuild quarantines a corrupt database with its WAL/SHM. A missing volume is not treated as deletion. Duplicate UUIDs are reported, not merged. **automated**.

Writer versus archive lock order (**implemented**, documented in `docs/library-implementation.md`):

1. Catalog lease (shared for ordinary calls, exclusive for rebuild).
2. Optional job or Music export lease.
3. Tape directory lease (shared for readers and annotations, exclusive for replacement).
4. `active-v1.lock` exclusive and nonblocking for replacement. A live or paused writer fails the archive.
5. Annotation lock.
6. Short SQLite transaction.

Do not invert 4 and 3. The audio writer holds `active-v1.lock` for the session. Preview’s `MediaReader` holds the directory lease by default (`acquireLease = true`), which blocks replacement for the duration of the read.

## Backups, relinking, and moving a session

Portability unit is the tape directory after capture is stopped, plus any `Exports/` files a Logic project references, plus library-root JSON if you need projects, collections, or project-owned images.

Plug-in relink (**implemented**): state saves `root`, `recording` path, and `recordingId`. On open, UUID match at the saved path wins. Otherwise immediate child folders of `root` are scanned. Save the Logic project after the insert resolves. Renames inside the same root work. A folder outside the saved root does not, until the user points Settings at the new root and the UUID is found there.

Catalog relocation: refresh matches moved folders by recording UUID and does not duplicate the row. A new root path hashes to a new SQLite file and rebuilds. It does not rewrite audio. **automated**.

Copy rules for images: copying one tape keeps tape-owned attachments. Project-owned originals stay under `LibraryMetadata`. Copy the registry and that metadata when those images must travel. Trashing a tape trashes tape-owned images even if another project linked them. Restoring the tape folder and refreshing recovers them. Tombstones suppress reimport of a legacy companion sidecar. Restoring an attachment folder to its original place and refreshing recovers that folder. **automated** for the library copy and tombstone cases in `tests/Images.mm`.

`backups/` in the repo holds old source and component snapshots (`recording-ui-before`, `transport-controls-before`, `transport-controls-rejected`). They are not read by the build. Do not install those components over the current AU.

## Migration compatibility

Readers are additive for pre-library tapes:

- CAF, `recording.json` v1, timing, passes, legacy flags, and waveform caches load in place.
- Missing `projectId` in plug-in state receives a new UUID once.
- Missing `music.map` falls back to `timing.jsonl`.
- Marker sidecar overlays legacy ordinals and does not rewrite `flags.idx`.
- New marker UUIDs are invisible to an older plug-in that only reads `flags.idx`.
- `media-v1.json` selects WavPack. An older build that only opens `audio.caf` cannot play the tape after the CAF is removed. **implemented** limitation. The archive UI is required to warn. Keep CAF, or keep a copy, when an older AU must open the tape.
- Catalog `user_version` 1 migrates additively to 2 for image tables. A newer schema version is refused. The catalog is rebuildable from sidecars and is not required to open a tape in the plug-in.
- Companion `Media/<uuid>.json` with kind `snapshot` imports into the attachment folder on refresh, copying bytes and keeping the UUID. Video sidecars are ignored by that importer. **automated**.

Plug-in state from older builds is forward-read with defaults: `loopPreview` true, `markerSpace` true, `minutes` 60, `diskReserve` 512 MiB, `timecodeOrigin` via the existing member if the attribute is absent (see `setStateInformation` for the exact default arguments). Do not assume an old project stored the loop preference. Absence means loop on, which conflicts with the original one-shot brief. **implemented**.

No central database is required to audition or export a single tape from the plug-in. The plug-in recording table scans directories. It does not query `sketch_library` SQLite. **implemented**.
