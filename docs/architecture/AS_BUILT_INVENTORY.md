# As-built inventory — SketchTape 0.5.0

**Date:** 21 November 2026  
**Repository:** `/Users/Shared/LogicRecorderPlugin`  
**Purpose:** Phase 0 baseline before master-spec migration. Describe what ships today; do not invent unfinished features.

## 1. Languages, toolchain, versions

| Item | Value |
| --- | --- |
| Languages | C, C++20, Objective-C++, Swift (library app / clipboard test), Python (scripts) |
| CMake minimum | 3.22 (`CMakeLists.txt`) |
| Pinned CMake | 3.31.8 under `deps/cmake-3.31.8-macos-universal/` (`scripts/build.sh`) |
| JUCE | 9.0.5 at commit `d60b7a78030661574a615b586d9325ba7a7fa7dd` in `deps/JUCE` |
| Deployment target | macOS 13.0 (`CMAKE_OSX_DEPLOYMENT_TARGET`) |
| Architecture | arm64 only |
| Product version | 0.5.0 (`src/Brand.h`, CMake project) |
| Publisher | TorusHead (`src/Brand.h`) |

Active developer directory on this machine may be Command Line Tools; builds use the Xcode SDK selected by `scripts/build.sh`.

## 2. Targets and identifiers

| Target | Kind | Notes |
| --- | --- | --- |
| `Tape` / `Tape_AU` | JUCE AUv2 insert effect | Bundle `local.sketchaudio.sketchtape`; codes `aufx / SkTp / SkAu` |
| `recorder` | Static library | Capture, storage, markers, media reader, video clock |
| `sketch_library` | Static library | SQLite catalog, workspace host, standalone bridge |
| `wavpack` | Static library | Vendored WavPack 5.8.1 |
| `library_app` | AppKit + WKWebView app | `build/SketchTape Library.app`, bundle `local.sketchaudio.library` |
| CTest binaries | See §8 | engine, processor, recovery, markers, features, library, media, images, clipboard, … |
| `au_host`, `soak` | Manual tools | Not registered in CTest |
| `companion/` | **Not built** | Legacy SketchTape Capture helper sources remain on disk |

Options: `SKETCHTAPE_DEVELOPMENT=ON` (default) enables all features; `SKETCH_INSTALL_AFTER_BUILD=OFF` (default).

## 3. Source layout

- `src/` — AU processor/editor, recorder, storage, library, license, video capture (in-process)
- `library/` — Swift shell + `Web/` HTML/JS UI + `Bridge.h`
- `companion/` — unbuilt capture agent (file-drop JSON protocol)
- `tests/` — unit/integration harnesses
- `scripts/` — build, install, release, waveform rebuild
- `third_party/wavpack/` — lossless archive codec
- `docs/` — library and capture docs; architecture docs live under `docs/architecture/`

## 4. AU host behavior

- Type: AUv2 audio effect (`FORMATT AU`), insert-compatible with Logic Pro.
- Channel layouts: host-driven through JUCE; mono/stereo validated in practice.
- State: plugin instance settings (project name, library root, selection, UI prefs). Global library catalog is **not** serialized into host state.
- Signing: ad hoc for local builds; Developer ID / notarization documented in `APPLE_SIGNING.md` / `scripts/release.sh` (credentials pending).
- Install path: `~/Library/Audio/Plug-Ins/Components/SketchTape.component` via `scripts/install-local.sh`.
- Validation command: `auval -v aufx SkTp SkAu` (requires registered component).

## 5. Recording, transport, markers

- **Audio path:** `Tape::processBlock` → lock-free SPSC → `Recorder` worker → `Storage` writes float32 LPCM `audio.caf`. No SQL/IPC/ObjC on the render thread (`src/Plugin.cpp`, `src/Recorder.cpp`).
- **States:** `stopped | armed | recording | waiting | error` (`src/Recorder.h`); UI mapping in `src/RecordingState.h` / `docs/recording-states.md`.
- **Modes:** Follow Transport and Free Record; max length setting; bypass/offline render excluded.
- **Markers:** live `MARK NOW`, MIDI/keyboard triggers, `edits-v1.json` undo/redo (`src/MarkerEdits.mm`).
- **Panic:** `Tape::panic()` stops video capture (if any) and finishes the recorder — stop/safe idle, not rewind (`src/Plugin.cpp`).
- **Preview / drag:** selection on waveform; float WAV (BWF timestamp) for Logic drag; Save Selection export (`src/Editor.cpp`, `src/Preview.h`).
- **Default library root:** `~/Music/Sketch Tape`.

Tape directory contents (authoritative masters): `audio.caf` or WavPack via `media-v1.json`, `recording.json`, `timing.jsonl`, `flags.*`, `passes.idx`, `waveform.N`, `edits-v1.json`, `library-v1.json`, optional `Media/`, `Exports/`, `music.map`, `clock.map`, `active-v1.lock`.

## 6. Library catalog and desktop app

- Catalog path: `~/Library/Application Support/Sketch Tape/Catalogs/<SHA256 of standardized root>.sqlite`.
- Schema: `PRAGMA user_version=2`; tables `recordings`, FTS5 `search`, `images`, `image_links`, `image_tags`, FTS5 `image_search` (`src/Library.mm`).
- WAL mode, foreign keys, 3 s busy timeout.
- Human metadata authoritative in portable JSON (`library-v1.json`, `projects-v1.json`, `collections-v1.json`, `Jobs/`).
- Bridge: versioned JSON operations via `libraryRequest` / `sketch_library_request`.
- Desktop UI: AppKit window + WKWebView (`library/main.swift`, `library/Web/`). Standalone capture via `StandaloneCapture.swift` / `StandaloneRecorderBridge.mm`.
- Plugin Stored Recordings still scans tape folders asynchronously; it does not subscribe to catalog change events.

## 7. Feature flags and licensing

Registry in `src/Features.h`: recording, playback, markers, markerEditing, libraryBrowser, librarySearch, metadata, images, audioExport, wavPackArchive, aacExport, musicPlaylistExport, storageProtection, videoCapture.

- **Pro-only today:** `videoCapture`.
- **Development builds:** all features enabled when override is None.
- Gated call sites today: audio export, storage sheet, video start.
- License: Gumroad verify + serial stub (`src/License.cpp`); state under Application Support.

## 8. Threads and safety

| Context | Work |
| --- | --- |
| AU render | Metering, recorder enqueue, preview mix |
| Recorder worker | CAF/WavPack I/O, checkpoints, peaks |
| Preview reader | Decode for audition |
| UI / message | Transport, markers, library bridge, video start/stop |
| Library queues | SQLite, scans, conversion, Music scripting |

## 9. Video / capture status (doc conflict)

- **In-process** `src/VideoCapture.mm` is compiled into the AU and gated as Pro (`Feature::VideoCapture`). Settings expose video capture.
- Legacy **companion** capture app and Capture panel are **not** in the CMake build (`IMPLEMENTATION_STATUS.md`).
- `ARCHITECTURE.md` still describes the companion agent as current — treat that section as stale relative to this inventory.

## 10. Tests and baseline (this machine, 21 Nov 2026)

Command: `./deps/cmake-3.31.8-macos-universal/CMake.app/Contents/bin/ctest --test-dir build --output-on-failure`

| Test | Result |
| --- | --- |
| engine, long_caf, processor, recovery, marker_edits, recording_state, features, video_clock, library, images | Passed |
| media | Failed — `AAC unavailable for source format` |
| music_automation_double | Failed — `Simulated Music export failed` |
| clipboard | SIGTRAP — `Native bitmap missing` |

**77% passed (10/13).** Pre-existing failures match `IMPLEMENTATION_STATUS.md`.

`auval` may be blocked if the active developer directory is Command Line Tools rather than Xcode.app. Manual verification: install AU, then `DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer auval -v aufx SkTp SkAu`.

## 11. Build and install commands

```sh
cd /Users/Shared/LogicRecorderPlugin
./scripts/build.sh
./deps/cmake-3.31.8-macos-universal/CMake.app/Contents/bin/ctest --test-dir build --output-on-failure
./scripts/install-local.sh          # AU → ~/Library/Audio/Plug-Ins/Components/
./scripts/install-library.sh        # Library → ~/Applications/ (refuses overwrite)
```

Artifacts: `build/Tape_artefacts/Release/AU/SketchTape.component`, `build/SketchTape Library.app`.

## 12. Backup procedure (pre-migration)

Before any catalog migration that rewrites SQLite:

1. Quit Logic and SketchTape Library.
2. Copy the recording root (default `~/Music/Sketch Tape`) to a dated folder, e.g. `~/Music/Sketch Tape-backup-YYYYMMDD/`.
3. Copy `~/Library/Application Support/Sketch Tape/` (license, catalogs, any helper state) to a dated sibling.
4. Do **not** edit production SQLite by hand. Prefer `VACUUM INTO` or filesystem copy of `.sqlite`, `-wal`, and `-shm` together while apps are closed.
5. Verify a sample tape opens and a recording plays from the backup before proceeding.

See also `docs/architecture/FILE_LIFECYCLE.md` (added in later phases) for staging/orphan policy.
