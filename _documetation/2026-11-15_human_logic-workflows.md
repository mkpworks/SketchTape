# Logic workflows, as of 2026-11-15

Human reference for the author. Each workflow below starts at the control you press, then names the code that handles it and the test that covers it. Status words mean:

- **implemented** — the current source does this.
- **automated** — a test in the tree exercises it. This documentation pass did not re-run the tests.
- **verified in Logic** — an earlier note records a real Logic session.
- **still open** — a host or physical check has not been recorded.

Older product wording lives in `docs/recording-states.md`, `docs/capture-and-ideas.md`, `docs/logic-insertion.md`, and the repo `README.md`.

## Free Record and Follow Transport

**UI.** Two mode buttons, **Follow Transport** and **Free Record**, plus the red Record button and **New Recording**. Mode buttons live in `src/Editor.cpp` and call into `Tape` only while capture is disarmed. Choosing a mode sets `Tape::settings.follow` and stops a paused writer so the next take uses the new mode. The choice is saved in the plug-in state attribute `follow`.

**Record button.** `Editor` calls `Tape::toggleRecording()` (`src/Plugin.cpp`).

- If no writer is alive, that starts a tape through `Tape::toggleCapture()` → `Recorder::start()`.
- If a writer is alive, the same button pauses or resumes it. Pause keeps the folder. Resume clears the old selection and continues the same tape.
- **New Recording** calls `Tape::newRecording()`, which finalizes the current writer and starts a new folder.

**What the engine does.** `Recorder::process()` (`src/Recorder.cpp`) runs on the audio callback. Follow Transport (`settings.follow`) accepts buffers only while host `Timing.playing` is true. A stop inserts a gap and the status becomes waiting. The next play appends. Free Record accepts buffers whether or not Logic is playing, including silence. Both modes refuse offline render and a channel count that does not match the tape. Bypass calls `Tape::reset()`, which marks a discontinuity and cancels audition.

The label you see comes from `recordingPresentation()` in `src/RecordingState.h`:

| What you see | Meaning | Record button |
|---|---|---|
| Follow · Disarmed | Writer is paused or absent, Follow is selected | Arm |
| Follow · Armed / Waiting | Follow is engaged, Logic is stopped or callbacks have lapsed | Disarm |
| Follow · Recording | Follow is receiving audio | Disarm |
| Free · Paused | Free Record writer is paused | Resume this tape |
| Free · Waiting for audio | Free Record is engaged and no recent audio is being kept | Pause |
| Free · Recording | Free Record is receiving audio | Pause |
| Recording error | Writer stopped on a fault | Retry or start a new tape |

The record icon is outlined when idle, flashes while waiting, and stays solid while samples are being kept. Waiting also appears if callbacks lapse for about half a second during an engaged recording. A host that stops delivering buffers is not capturing, even if the button looks armed.

**Cap.** Settings → maximum recording length defaults to 60 minutes (`Tape::minutes`). The cap is converted to frames at start. Reaching it finalizes the tape. Zero is unlimited. The disk reserve still applies in unlimited mode.

**Status.** Modes, pause/resume, cap disarm, offline exclusion, and the label table are **implemented** and **automated** (`tests/Engine.cpp` capture and snapshot cases, `tests/RecordingState.cpp`, processor tests for the Record button). A current Logic session that walks Free Record while stopped, Follow Transport across a stop/start, bypass, freeze, and offline bounce is **still open**. An earlier Logic session confirmed that the plug-in functioned. That confirmation predates this state table.

**Conflict with the original brief.** The brief described a manual Record/Stop plus an optional Follow Play latch, and said there was no separate Continuous mode. The current UI is Follow Transport versus Free Record, and the red button pauses or resumes rather than always destroying the tape. **New Recording** is the control that ends one tape and opens another. This is **implemented**. The brief’s wording is the older requirement.

## Cycle passes and partial takes

**UI.** You do not manage takes while playing. You cycle the backing track, keep Follow Transport engaged, and mark during a good pass. The tape timeline keeps growing while Logic’s cycle jumps backward.

**Code.** `Storage::append()` (`src/Storage.mm`) watches host tempo and cycle locators. With usable tempo and locators it estimates a wrap inside the current buffer, then checks later callbacks for a real wrap, a seek, or a tempo change. Each pass is a half-open frame range in `passes.idx`: the first frame is included and the end frame is excluded. `passage()` returns that range for a marker. An unfinished pass is pending. A pass that does not cover a whole cycle, including the pass that is open when you stop, is partial. Leading silence stays in the range.

**Status.** In-buffer wrap, a complete pass, and a partial final pass are **automated** in `tests/Engine.cpp` (`capture()`). The fixture used by the original Logic checklist is `scripts/alignment-fixture.py`: two bars, 120 BPM, 4/4, 192,000 frames, first impulse at frame 12,000. Running that checklist in Logic — mark on the second pass, see Pending, then a complete pass, then a partial pass on stop — is **still open**.

## Waveform selection

**UI.** The waveform is the `Wave` component in `src/Editor.cpp`. Drag across it to select. Drag either edge to resize. The overview shows the whole tape. Drag the middle of the overview box to pan, or an edge to zoom, with the opposite edge held still. Amber lines are markers. Click one to jump. The ruler shows elapsed tape time and, when timing exists, an inferred measure marked with `~`. Selection edges snap to available downbeats. Hover shows tape time, Logic time, and sample positions.

Edits change the selected frame range on the processor (`Tape::range`). They do not rewrite `audio.caf`.

**Code.** `src/Timeline.mm` maps a tape frame to the host sample position recorded in the timing journal. `nearestMeasures()` supplies the approximate bar numbers. Stopped transport and missing tempo produce fallbacks, and the UI is expected to show elapsed time in those cases.

**Status.** Sample preservation, measure snapping inside a pass, and the rule against snapping across a transport stop are **automated**. Looking at the waveform inside Logic on the current build is **still open**. The author previously sent screenshots of the earlier waveform. That is **verified in Logic** for that older layout, not for every control described here.

## Marker shortcuts

**UI.** **MARK NOW** calls `Editor::markNow()` → `Tape::addMarker()` → `createMarker()` in `src/MarkerEdits.mm`. The position is the last accepted audio frame while capture is engaged. In review, an explicit preview cursor wins. A second mark on the exact same frame is suppressed. Right-click a flag, or use the **Markers** menu, to rename, delete, move, annotate, or recolor. **Undo** and **Redo** persist in the tape and survive reopening. **Previous**, **Next**, and **Preview Mark** cue markers. **Preview Mark** selects the finished cycle pass around that point, or about four seconds on each side.

Undo history keeps the last 512 commands. `createMarker` writes the mark as resolved (`state` 0) at that frame.

**Conflict.** The 14 November handoff and the 0.4 Logic checklist describe **MARK −10** and **MARK +2**, with forward marks staying pending until the tape reaches them. Those controls are not in the current editor, and `addShiftedMarker` is not in the tree. A sidecar left by an older build can still contain a scheduled mark. The reader keeps resolved marks (`state` 0) and does not play the scheduled ones. Treat shifted marks as a past design, not as a button you can press today.

**Shortcuts.** Settings → Marker triggers:

- **Space in preview** defaults on (`Tape::markerSpace`). It works when the plug-in has keyboard focus, preview is playing, and Logic’s transport is reported stopped. The button draws **SPACE** when that shortcut is available.
- **Assign hotkey…** stores a key combination that marks while Sketch Tape has focus.
- MIDI defaults to off. A chosen input marks on Note On even if the editor is closed. The processor owns that input, not the editor.

**Status.** Create, clamp at the tape end, duplicate suppression, undo/redo, notes and colour, Ideas, and the legacy flag overlay are **automated** in `tests/MarkerEdits.cpp`. That test does not cover shifted or pending marks. Spacebar and MIDI behavior inside Logic are **still open**. The original brief wanted Space off by default and forbade claiming that Logic’s transport ignores it. The default is now on, and only during stopped-transport preview. That default is **implemented**. Host key handling is **still open**.

## Preview routing

**UI.** When capture is disarmed or paused, the transport shows selection start, back five seconds, play, pause, stop, forward five seconds, and selection end. **Loop Playback** and the level slider sit with them.

**Code.** Play calls `Preview::play()` (`src/Preview.h`) with the selected tape and range. A reader thread fills a 16-block ring. `Tape::processBlock()` copies input into the recorder first, then `Preview::mix()` adds audition to the output at `Preview::gain` (default 0.4). Offline render does not mix. Audition needs the host sample rate to match the tape and needs Logic to keep rendering. Restoring a project calls `preview.stop()` and does not start playback by itself.

Loop defaults on (`Preview::loop` and the saved attribute `loopPreview`, default true). Clearing the toggle finishes at the next selection boundary, including audio already queued.

**Conflict.** `BUILD_BRIEF.md` required play-once preview and excluded a loop mode. The current control and its default contradict that sentence. Both behaviors are **automated** in `tests/Engine.cpp`: one-shot playback of a 1,000-frame pass, looping after a seek, pause holding the cursor, and disabling loop so playback ends on the boundary. Hearing the control in Logic, and confirming that a downstream route does not feed the audition back into the tape, are **still open**.

## WAV export

**UI.** **Drag Audio into Project** starts an editor job that writes a float WAV under the tape’s `Exports/` folder. The waveform goes amber while that file is prepared and blue when it can be dragged. **Back to Editing** leaves drag mode. **Save Selection** uses a save panel and the same exporter.

A finished pass or a custom range can be exported while capture continues, limited to the committed frame count at preparation time. An entire-tape export uses that committed end. Samples are not trimmed to the first transient and are not normalized. Very large files are RF64.

**Code.** `exportWave()` in `src/Storage.mm` checks the range against the committed snapshot, writes a temporary file beside the destination, then renames it. The payload is little-endian IEEE float. A `bext` time reference is the original Logic sample position of the first selected frame, plus the project SMPTE origin in samples, when a position exists. A recorded host origin wins over the instance default of 01:00:00 (3,600 seconds). `Tape::processBlock()` does request `getEditOriginTime()`. The existing notes say the JUCE AUv2 path generally does not supply it. Old tapes use the adjustable default. A selection with no usable sample position exports without a placement timestamp.

`crossesLoopBoundary()` can tell a selection that contains an interior pass boundary from one that only touches an endpoint. Drag does not call it. The insertion note in `docs/logic-insertion.md` is an investigation. No insert-into-Logic command is installed.

**Status.** Duration, leading silence, cycle-pass timestamp, partial-pass offset, zero as a valid timestamp, missing-timestamp fallback, and RF64 length are **automated**. The author **verified in Logic** that an earlier build could drag a WAV from its button into the arrange window. Dragging the current blue waveform, RF64 import, and export-while-recording inside Logic are **still open**.

## Placement at the original Logic position

The number that placement uses is a host sample position stored with the audio, not the `~` measure printed on the ruler. Cycle wraps and an offset inside a partial pass are included in that number. After import, the region may sit where you dropped it. **Edit → Move → To Recorded Position** is the step that asks Logic to honor the timestamp. Apple’s own guide is the reference for that command. Logic’s Snap menu (**Bar** or **Beat**, and **Snap Regions to Absolute Value** for regions that start on a grid line) applies when you move the region afterward.

A range that covers more than one pass, or a seek, remains one region with one start time. The timestamp cannot describe two positions. The unused boundary predicate is the hook if a future insert action needs to refuse that range. It is not part of drag today.

Latency is a separate question. The processor test schedules an impulse with a 37-frame source delay and records it at frame 137 with no compensation, or at frame 100 when the source is scheduled 37 frames early. That is **automated** inside the test host. Repeating it in Logic with a look-ahead plug-in before and after Sketch Tape, with plug-in delay compensation on and off, is **still open**. Alignment is relative to the audio at this insert. A later latency plug-in does not move the captured samples. An earlier one can.

**Status.** The timestamp and the user instruction are **implemented**. Move → To Recorded Position on a Sketch Tape WAV inside Logic is **still open**.
