# Sketch Tape

Sketch Tape is an arm64 AUv2 insert effect for recording ideas in Logic. Put it on the track or bus whose signal you want to keep. Turn on **Follow Transport**, click the red **Record** button, and play a cycle. Click **MARK NOW** during a good pass. Once the pass completes, select it, click **Drag Audio into Project**, then drag the blue waveform selection to a track. Select the imported region and choose **Edit → Move → To Recorded Position** to restore its original timeline position. **Save Selection** exports the same selection directly.

Sketch Tape 0.4 includes persistent marker undo/redo and an optional **Video & Capture** panel inside the plugin. See the [workflow guide](docs/capture-and-ideas.md), [architecture and migration notes](ARCHITECTURE.md), and [verification record](VALIDATION.md).

## Build and install

From the workspace on this Mac:

```sh
cd /Users/Shared/LogicRecorderPlugin
./scripts/build.sh
./deps/cmake-3.31.8-macos-universal/CMake.app/Contents/bin/ctest --test-dir build --output-on-failure
./build/au_host "$PWD/build/Tape_artefacts/Release/AU/Sketch Tape.component"
```

The first build fetches JUCE 9.0.5 at commit `d60b7a78030661574a615b586d9325ba7a7fa7dd` and the SHA-256-pinned Kitware macOS CMake 3.31.8 archive. Both stay under `deps/`. Subsequent builds reuse those copies. The script selects Xcode 26.0.1, its clang toolchain, the macOS 26 SDK, Unix Makefiles, and arm64 for this process. Xcode’s first-launch check returned 69 on this machine. The build succeeded without running first-launch setup or accepting an agreement. A fresh machine needs a usable Xcode installation and internet access to the two upstream repositories.

The built AU is `build/Tape_artefacts/Release/AU/Sketch Tape.component` (macOS 13+). The optional capture agent is `build/Sketch Tape Capture.app` (macOS 14+). Both are ad hoc signed; the default build leaves installed software alone. Run `./scripts/install-local.sh` and, for video, `./scripts/install-capture.sh` after saving and quitting Logic. The AU installer swaps the complete component. In Logic, rescan in Plug-in Manager if needed and look under **Audio Units → MKP Works → Sketch Tape**. Run `auval -v aufx SkTp SkAu` after installing to validate the registered version. The legacy `SKETCH_INSTALL_AFTER_BUILD` option is available for local development; it also refreshes registration caches and stops AU hosting processes.

## Recording and retrieval

- The red **Record** button arms or disarms **Follow Transport** and starts, pauses or resumes **Free Record**. Follow Transport remains armed between runs and appends on the next playing callback. In Settings, **Maximum recording length** defaults to 60 minutes, and 0 means unlimited. The limit counts captured frames and finalizes the tape when reached.
- **Armed / Waiting** covers transport pauses and unavailable capture callbacks. **Recording** indicates recent captured audio. The main clock shows elapsed/remaining time while a limited tape is open for capture, or elapsed time alone otherwise. The input meter has one lane per channel and holds the red clipping segment briefly. Silent buffers still count as elapsed audio.
- **MARK NOW** marks the current capture or review position. Right-click a flag or use **Markers** to edit it. In playback, **Undo** and **Redo** persist with the tape. See the [workflow guide](docs/capture-and-ideas.md) for marker preview and media.
- **Settings → Marker triggers** controls keyboard and MIDI marking per instance. **Space in preview** defaults on and works with plug-in focus while Logic’s transport is stopped. **MARK NOW** shows **SPACE** when that shortcut is available. Use **Assign hotkey…** and press a key or key combination to mark while Sketch Tape has keyboard focus. **Clear** removes the shortcut. MIDI defaults to **Off**. Choose an input by name to mark on any Note On from that input, even with the plug-in editor closed. Marking skips positions that already have a marker.
- Drag across the waveform to select audio, or drag either boundary to adjust it. The lower overview shows the full recording with 4–10 elapsed-time ticks and unlabeled amber lines. Click an amber line to jump to its marker. Drag the middle of its selection box to pan, or drag either edge to resize the view while keeping the opposite edge anchored. The playhead stays centered while you navigate. Releasing the overview box cues its center for playback and preserves the audio selection. Preview uses the full tape when cued outside the selection. Edits only change frame references.
- The waveform ruler shows elapsed tape time and, where timing is available, inferred measures marked with a `~`. Selection edges snap to available downbeats. Hover for precise tape and Logic times and sample positions. Click or drag the ruler to cue preview within the selection.
- The preview transport offers selection start, back five seconds, play, pause, stop, forward five seconds and selection end. **Loop Playback** defaults on. Clear it to finish at the next selection boundary. The project remembers this setting. The level slider controls the audition signal added to the insert’s output. Capture copies incoming audio first. Downstream inserts affect what you hear. A route that feeds this output back to the input can still record that external return. Audition requires render callbacks and matching host and recording sample rates.
- **Drag Audio into Project** renders a float WAV in the recording’s `Exports/` folder. The selected waveform turns amber while preparing and blue when ready. Drag the highlighted waveform onto a Logic track. **Back to Editing** exits drag mode. A completed pass or custom committed range can be exported while recording continues. Entire-tape export uses the committed end at preparation time. Export retains leading silence, channel count, sample values, sample rate and selected duration. Very large exports use RF64. Compatibility of RF64 imports in Logic is a separate host check.
- Drag and saved WAV exports carry a Broadcast Wave timestamp derived from the selection's original Logic sample position, including cycle wraps and offsets within partial passes. After importing, select the audio region and choose **Edit → Move → To Recorded Position**. Logic owns the drop location and subsequent movement. Choose **Bar** or **Beat** in Logic's Snap menu for later movement, and use **Snap Regions to Absolute Value** for regions beginning on a grid boundary. Partial performances retain their recorded offset. [Apple’s region placement guide](https://help.apple.com/logicpro/mac/10.1/en.lproj/lgcpf7c0d489.html)
- **Settings → Default start 01:00:00** supplies the standard project timecode origin when the host does not provide one. Click it to match the SMPTE time at timeline sample zero in Logic's **Project Settings → Synchronization**. A host-provided origin is recorded in the timing journal and takes priority for exports. The current JUCE AUv2 host callbacks do not expose this origin. Old tapes use the adjustable default. Files with no recorded sample position export without a placement timestamp. A timestamp locates the first sample of the selection. A selection spanning multiple cycle passes or transport jumps remains one continuous audio region. [Apple’s synchronization settings](https://support.apple.com/en-om/guide/logicpro/lgcp7c04a41a/mac)

Playback controls appear automatically whenever capture is disarmed or paused. **New Recording** is always available. **Follow Transport** and **Free Record** are locked while capture is engaged. The record indicator flashes while armed or waiting, stays solid during capture, and is outlined while disarmed or paused. See the [recording state table](docs/recording-states.md). **Back to Tape** closes Settings.

## Storage, recovery and portability

The default library is the user’s Music folder under **Sketch Tape**. **Settings → Choose Folder...** chooses a recording destination. **Stored Recordings** shows a sortable table with Project, Track and Date columns, newest first by default. Click a row to load it, or use **Open in Finder** to open the library folder. A fresh recording takes a new UUID and snapshots the manual track label, the host context name if available, or “Track”. Enter the Logic document title in **Project name** once per instance. The AU receives the channel name from Logic. New recording folders begin with the saved project and track names, followed by the local timestamp and random suffix. Dragged WAVs and Save Selection suggestions include the project and track. A blank project field uses **Untitled Project**. The manifest retains the original label, UTC creation time, local time zone, UTC offset, recording format and identities.

Each tape is a directory:

| File | Contents |
|---|---|
| `audio.caf` | Interleaved little-endian float32 LPCM. The CAF data chunk has an indefinite 64-bit length and extends to EOF. |
| `recording.json` | Atomically replaced checkpoint with committed frame count, format, IDs, open pass and final/error status. |
| `timing.jsonl` | Append-only timing observations, pass starts/ends, discontinuities, finalization and errors when writable. Missing observations use JSON null and missing meter uses zeros. |
| `flags.jsonl` and `flags.idx` | Flag context and fixed-width signed 64-bit recording offsets. The JSON also stores the host block sample position, offset within the block, estimated PPQ, tempo, meter, play/cycle flags and locators. |
| `passes.idx` | Ordered, fixed-width pass ranges for on-disk binary search. Ranges include the first frame and exclude the end. |
| `waveform.N` | Peak pairs at successive resolutions, starting at 256 frames per bin. Rebuild a finalized tape’s caches with `python3 scripts/rebuild-waveform.py "/path/to/tape"`. |
| `Exports/` | Prepared drag files. Keep them with the tape while a project references them. |
| `edits-v1.json` | New marker and Idea state and persistent undo/redo history. |
| `music.map`, `clock.map` | Musical timing changes and monotonic audio clock anchors. |
| `Media/` | Optional screenshots, separate camera/desktop video tracks and metadata. |

Copy the **complete recording folders** alongside the Logic project after stopping capture. Include the exported WAVs or collect them into the Logic project’s audio assets. On another machine, choose the copied library in Settings and select the recording from Stored Recordings to relink. Save the project after relinking. State stores references, selection and active pin. It can resolve a renamed folder by recording UUID inside the saved library. Duplication creates a fresh instance identity and each new capture creates its own folder. Restoring state leaves capture and audition stopped.

The writer flushes buffered audio, journal and indices and publishes a checkpoint approximately every 250 ms, and again on clean stop. After a crash, open the tape folder and export from the last complete checkpoint. The reader limits the snapshot to whole available CAF frames and presents an interrupted open pass as partial. Incomplete trailing index records fall outside the index count. A torn JSON line does not prevent reading the checkpoint or audio. A process crash can lose the interval since the last checkpoint plus queued input. A stalled disk can extend that interval. Buffered filesystem writes do not guarantee power-loss durability.

Capture at 48 kHz stereo uses approximately 1.38 GB per hour for audio, plus indices and exports. Each writer observes free space and reserves 512 MiB, including in Unlimited mode. An overrun or failed write ends recording with an error and preserves the contiguous completed prefix. Multiple applications can consume free space between probes.

## Engineering boundaries

The recording core under `src/Recorder.*`, `Storage.*` and `Preview.h` has no JUCE dependency. Storage uses Foundation for JSON/atomic replacement and stdio with 64-bit file offsets. The render path uses an allocated-once SPSC ring of 256 packets, each holding up to 1,024 stereo frames. The preview reader has a separate 16-block ring. On overflow the producer stops accepting audio. Timing compaction, CAF writes, peak aggregation and checkpoints run on the writer thread. Preview reads and WAV materialization run separately. Flag and pass retrieval page from disk. The application’s render method performs bounded copy, metering, transport observation and optional preview mixing. JUCE’s AU wrapper also has its own callback synchronization.

Host timing is sampled at buffer entry. Known tempo and locators allow interpolation of in-buffer cycle boundaries. An observed backward jump or tempo change is reconciled with the next available host position. Missing tempo limits wrap detection to observed callback boundaries. Arbitrary within-buffer tempo ramps, project bar numbering across signature changes and PDC-relative placement require host evidence. Recording offsets stay monotonic across wraps. Sample-rate or bus-format changes and resource teardown finalize the current tape. Reset marks a discontinuity and cancels audition. Bypass and host-reported offline render exclude their audio. Manual capture while transport is stopped requires Logic to continue delivering buffers.

The project targets local Apple Silicon development. The publisher is **MKP Works** (https://mkpworks.com/). Existing projects use bundle ID `local.sketchaudio.sketchtape`, and AU type/subtype/manufacturer `aufx / SkTp / SkAu`. Public naming, source licensing, Developer ID signing and notarization remain distribution decisions. See [dependency notices](NOTICES.md).

## Audio Library development build

`./scripts/build.sh` now also produces `build/Sketch Tape Library.app`. It provides standalone browsing, annotations, collections, WAV/AAC copies, and verified WavPack lossless archiving. Stored Recordings adds logical-project scope and Open Library. The existing AU identifiers are unchanged; ordinary builds do not replace the installed AU.

Read [Library implementation and launch instructions](docs/library-implementation.md), [requirements/acceptance checklist](docs/library-requirements.md), and [validation results](docs/library-validation.md) before using archive replacement. Older Sketch Tape versions cannot read tapes after their CAF has been replaced with WavPack. This development build does **not** yet implement every feature in the supplied specification; destructive AAC replacement is not enabled.

### Image attachments

The Library now supports project image galleries, native clipboard/file imports, captions/tags, shared recording/marker/Idea associations and a full-resolution viewer. One-shot window/display/region capture requires macOS 14 and Screen Recording permission; paste/import works on macOS 13 without it. Plugin Images actions open the matching Library context. See [image attachment implementation, recovery and Logic acceptance checklist](docs/image-attachments.md).
