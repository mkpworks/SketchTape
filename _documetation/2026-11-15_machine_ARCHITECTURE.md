# Architecture map, as of 2026-11-15

Machine reference. Use this file to find the owner of a behavior before editing. Claims use four labels:

- **implemented** — present in the working tree on 2026-11-15. This pass did not compile.
- **automated** — asserted by a named test target. Historical pass logs are in `VALIDATION.md`, `docs/library-validation.md`, and `docs/image-attachments.md`.
- **verified in Logic** — a recorded Logic session. Rare. Do not promote **automated** to this label.
- **still open** — required by a brief or checklist and not established here.

Precedence when documents disagree: current source, then a later request (`docs/library-request.md`, `docs/image-attachments-request.md`), then `BUILD_BRIEF.md` for original intent. Name the conflict. Do not silently pick the brief over the code.

Products in one CMake tree (`project(LogicRecorderPlugin VERSION 0.4.0)`):

| Target | Output | Minimum OS | Owns |
|---|---|---|---|
| `Tape` / `Tape_AU` | `build/Tape_artefacts/Release/AU/Sketch Tape.component` | 13.0 | AUv2 insert |
| `recorder` | static lib | with its caller | Capture, storage, preview, markers, media reader |
| `sketch_library` | static lib | with its caller | Catalog, annotations, images, jobs, Music scripting |
| `library_app` | `build/Sketch Tape Library.app` (plist version 0.5.0) | 13.0 | Standalone UI |
| `capture_app` | `build/Sketch Tape Capture.app` (plist 0.4.0) | 14.0 | Video helper |
| tests | `engine`, `long_caf`, `processor`, `recovery`, `marker_edits`, `recording_state`, `library`, `media`, `music_automation_double`, `images`, `clipboard` | | See the validation note |

`recorder` does not link JUCE. `Tape` links `recorder` and `sketch_library`. The Swift apps do not share a process with the audio callback.

## AU / JUCE host integration

**Entry.** `Tape` in `src/Plugin.h` / `src/Plugin.cpp`, registered by `juce_add_plugin` in `CMakeLists.txt`.

- Name `Sketch Tape`. Company `MKP Works`. Website `https://mkpworks.com/`.
- Bundle `local.sketchaudio.sketchtape`. Codes `aufx` / `SkTp` / `SkAu`.
- Stereo input and output buses. `isBusesLayoutSupported` accepts matching mono or stereo. `EDITOR_WANTS_KEYBOARD_FOCUS TRUE`.
- `getTailLengthSeconds()` is 0. One program. `acceptsMidi()` and `producesMidi()` are false. Marker MIDI is a `juce::MidiInput` opened by device id, not host MIDI.
- `updateTrackProperties` stores the host track name in `Tape::hostName`.
- `processBlock` reads `AudioPlayHead::PositionInfo` once per buffer into `sketch::Timing`: sample position, host time nanoseconds, PPQ, last bar PPQ, edit origin, BPM, playing, recording, cycle, loop points, meter.
- `isNonRealtime()` is passed to the recorder as offline. `processBlockBypassed` calls `reset()`, which sets a discontinuity and cancels preview.
- `prepareToPlay` / `releaseResources` stop preview and the recorder. `releaseResources` finalizes capture.
- State is JUCE binary XML, tag `SketchTape`. Fields are listed in `Tape::getStateInformation`. Audio bytes are not in that blob.

**Editor.** `src/Editor.cpp` is the plug-in UI, including `Wave` and `RecordingsTable`. Minimum size 740×480, maximum 1280×860. `src/CapturePanel.cpp` is the Video & Capture panel. `src/TransportControls.h`, `src/RecordingState.h`, and `src/Theme.h` are presentation.

**Instance identity.** `Tape::Tape()` assigns new `settings.instanceId`, `settings.sessionId`, and `settings.projectId`. State serializes session and project IDs. It does not serialize `instanceId`, so a restored or duplicated processor keeps the new instance id and the saved project id. **implemented**.

**Logic evidence.** Apple `auval` success and a native `au_host` probe are recorded for earlier builds in `VALIDATION.md`. Loading this tree’s component inside Logic Pro 13.0 is **still open**.

## Real-time audio callback boundary

`Tape::processBlock` is the only render entry that should grow with care.

Allowed there today (**implemented**):

1. Read the playhead into a stack `Timing`.
2. `Recorder::process`: meter peaks, and if capturing, copy interleaved float into a preallocated SPSC ring.
3. If the buffer is not offline, `Preview::mix` adds already-buffered audition to the output pointers.

Ring: 256 packets (`Recorder::slots`). Each packet holds 2,048 floats (up to 1,024 stereo frames), timing, a source-buffer offset, a count, and a gap flag. Host buffers larger than 1,024 frames are split. Publish is atomic. Overflow sets `overflow`, clears `enabled`, and keeps the prefix already queued. The callback does not write the error string.

Explicitly outside this callback (**implemented** by absence): CAF writes, JSON, SQLite, ImageIO, WebKit, AppleScript, Swift helper requests, directory locks, and marker sidecar edits. `Recorder::run` on the writer thread consumes the ring. MIDI Note On increments an atomic and posts to the message thread (`Tape::processMidiMarks`). The editor timer refreshes the UI. It does not settle markers. There is no shifted-mark scheduler in this tree. `docs/technical-handoff.md` describes `Tape::addShiftedMarker` and a 250 ms pending-mark timer. Those symbols are absent now. `createMarker` writes `state` 0. Older sidecar rows with another state stay in the file and are skipped when listing playable marks.

JUCE’s AU wrapper has its own callback lock. Do not add a lock that the writer or UI might hold across disk.

`Recorder::process` skips capture when paused (`suspended`), offline, Follow Transport while `!Timing.playing`, or the channel count differs. The first such buffer after captured audio enqueues one gap packet. Status becomes `waiting`. A lapse of about 500 ms, or longer for large buffers, also forces a gap on the next accepted audio. **automated** in `tests/Engine.cpp` (`offline exclusion`, follow wait, overrun).

## Capture writer and background workers

| Worker | Started by | Work |
|---|---|---|
| `Recorder::run` | `Recorder::start` | `Storage::append`, peaks, pass detection, checkpoint about every 250 ms, final checkpoint on stop or fault |
| `Preview` reader | `Preview::play` | `MediaReader::read` into 16 blocks of 1,024 frames. Never called from the callback except via the filled ring |
| Editor export job | Drag / Save Selection in `src/Editor.cpp` | `exportWave` on a `std::future` |
| Library queues | `library/main.swift` | Catalog queries, conversions, Music. WebKit main thread does not run those |
| Image worker | `library/Attachments.swift` | Decode and thumbnails |
| Storage totals | editor worker | `measureLibraryStorage` about every five seconds |
| Capture agent | `CaptureLaunch.mm` | ScreenCaptureKit / AVFoundation, off the AU process |

`Recorder::stop()` disables input and joins the writer. It does not need another callback. Control methods on `Tape` take `Tape::controls`, a recursive mutex. The audio thread does not take that mutex.

`Recorder::elapsed()` is `accepted` (frames the callback has copied). `Recorder::committed()` is `written` (last checkpoint). `inspect()` clamps to whole frames present in the current master. Export and preview ranges use the inspected prefix. Live marks use `elapsed`. A frame can be accepted and still be unreadable. **implemented**. **automated** by the unwritten-range rejection and live-checkpoint cases in `tests/Engine.cpp`.

`recordingEngaged()` is `busy() && !isPaused()`. `Recorder::status()` returns `stopped` when paused and not in error, and downgrades `recording` to `waiting` after the lapse above. UI labels are `recordingPresentation(follow, engaged, status)`. **automated** by `recording_state`.

Cap: `Tape::toggleCapture` sets `settings.cap` from `minutes * 60 * rate` at start. The writer finalizes at the cap and does not restart on the next callback. **automated** (`cap disarm`, `exact cap`).

Disk: `Settings::reserve` defaults to 512 MiB. Start fails if free space is at or below the reserve. The writer rechecks and keeps an extra 64 KiB margin. Low and critical warnings default to 20 GiB and 5 GiB and are UI-only thresholds. **automated** for the hard reserve. Physical volume exhaustion with several writers is **still open**.

Sample-rate or channel-layout changes and `releaseResources` finalize the open tape. **automated** for a sample-rate change in the processor test.

## Playback and export paths

**Audition.** `Preview` (`src/Preview.h`) snapshots path, `Info`, and `Range` at `play()`. `mix()` runs after the input copy, so the recorder tap hears insert input. Gain default 0.4. `loop` default true. The consumer stops at `range.end` when `loop` is false, including data already in the ring. Pause holds `position`. `cancel` bumps `generation` so stale blocks are dropped. Rate mismatch or a read error sets `readFailed` and stops. Restore calls `preview.stop()` before applying state. **implemented**. **automated** (one-shot, loop-after-seek, pause, disable-loop).

**Conflict.** `BUILD_BRIEF.md` line 52: play-once, no loop mode. Current default and `setStateInformation` (`loopPreview` default true) are the opposite. Keep both facts. Do not remove loop as a “bugfix” unless the author asks. Do not describe the brief as the UI.

**WAV.** `sketch::exportWave` (`src/Storage.mm`). Float32 RIFF, RF64 when the 32-bit size would overflow, optional 602-byte `bext`. Time reference is the timeline sample of the first selected frame plus the SMPTE origin in samples. `recordedTimecodeOrigin` supplies a journaled origin. `Tape::timecodeOrigin` (default 3600) is the fallback. `INT64_MIN` sample position omits `bext`. Drag writes under `<tape>/Exports/` and only then enables the file drag. Save Selection uses the same function and a user path. **automated** for timestamps, partial offset, RF64 size, and rejected uncommitted ranges. Logic drop of the waveform surface and Move → To Recorded Position are **still open**. Button drag of an older build was **verified in Logic**.

**Insert predicate.** `sketch::crossesLoopBoundary` (`src/Storage.mm`, declared in `src/Recorder.h`). True when a pass boundary lies strictly inside the range. Endpoints and a partial pass are false. Not called by the drag button. **automated**. No insertion helper is **implemented**. `docs/logic-insertion.md` is the investigation record.

**WavPack / AAC.** `src/Media.h`: `MediaReader` reads CAF or the published WavPack master in tape-frame coordinates. `archiveLossless` verifies IEEE bits before publishing `media-v1.json`. `exportAAC` is a side file. Preview, peaks, and WAV export go through the reader. **automated** in `media`.

**Video export.** `companion/Export.swift` maps `clock.map` spans onto camera and desktop tracks. Output is 1920×1080 H.264 MP4 using tape audio. Synthetic timing test recorded in `VALIDATION.md`. Live drift is **still open**.

## Ownership across plug-in instances

Each `Tape` has its own `Recorder`, `Preview`, `settings`, selection, and `controls` mutex. `Recorder::start` creates a new directory `<root>/<sanitized project>_<sanitized track>_<local time>_<8 hex chars>` and a new recording UUID inside it. Two instances therefore do not append to one live CAF. **implemented**.

Shared by design:

- Library root path, often `~/Music/Sketch Tape`.
- `projectId`, copied with plug-in state. Fork/join is an explicit user action (`RecordingsTable` project menu → `Editor` `onProject`).
- Read-only access to the same finished tape. `MediaReader` takes a shared directory lease. Archive and trash take an exclusive lease plus `active-v1.lock`.
- The Capture helper allows one video session process-wide. Commands carry the AU instance UUID as owner.

Not shared:

- `instanceId` (per processor object).
- The open writer and its folder.
- Preview rings and editor drag jobs.
- MIDI input ownership (per processor).

State restore (`Tape::setStateInformation`) stops capture and preview, checks `recordingId`, and if the saved path’s manifest UUID differs, scans immediate children of `settings.root`. A miss with a leftover path becomes `Missing recording <uuid>` under that root. Capture stays stopped. **implemented**. **automated** for duplicate isolation and restore in the processor test. Two inserts recording in one Logic project is **still open**.

Deleting a tape: `Tape::trashRecording` refuses the engaged tape, stops the processor’s own paused writer if it is the target, then `sketch::trashRecording` (`src/Storage.mm`) locks the directory, checks the writer lease, and uses Finder trash. Exports inside the folder go with it. **implemented**.

## Module index

| Path | Symbol | Responsibility |
|---|---|---|
| `src/Plugin.cpp` | `Tape` | Host, state, capture lifecycle, marker dispatch |
| `src/Recorder.cpp` | `sketch::Recorder` | Ring, writer thread, cap, reserve, overrun |
| `src/Storage.mm` | `sketch::Storage`, `exportWave`, `inspect` | CAF, journals, peaks, WAV |
| `src/Media.mm` | `MediaReader`, `archiveLossless`, `exportAAC` | CAF/WavPack read, archive, AAC |
| `src/Preview.h` | `sketch::Preview` | Audition ring (header-only) |
| `src/Timeline.mm` | `projectFrames`, `nearestMeasures` | Tape frame → Logic sample / bar |
| `src/MusicalMap.mm` | `readMusicalMap` | Tempo/meter segments for Library labels and capture context. No `shiftMeasures` in this tree |
| `src/MarkerEdits.mm` | `createMarker`, Ideas, history | `edits-v1.json` |
| `src/Library.mm` | `libraryRequest` | Catalog and durable library ops |
| `src/ImageAttachments.inc` | included by Library | Image folders and catalog v2 |
| `src/Editor.cpp` | `Editor`, `Wave` | Plug-in UI |
| `library/main.swift` | app | Library shell and bridge |
| `companion/main.swift` | agent | Video command loop |

Callback rule for new work: if a change needs the disk, the catalog, the helper, or a lock, it belongs on a worker that already exists or a new non-realtime worker. The render function may only copy, meter, observe `Timing`, and mix preview.
