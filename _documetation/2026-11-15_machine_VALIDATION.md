# Validation map, as of 2026-11-15

Machine reference for what the tree can prove and what still needs a host. This pass did not execute tests or Logic. Dates below are the dates written in the existing notes.

Labels:

- **implemented** — the behavior exists in source.
- **automated** — a test in this tree asserts it. A historical log may show a past run. Re-run before calling a new edit verified.
- **verified in Logic** — a person recorded that Logic did it.
- **still open** — the check is specified and does not have a recorded pass.

Do not collapse these. `engine` proving a BWF timestamp is **automated**. It is not **verified in Logic**.

## Automated coverage

Command: `deps/cmake-3.31.8-macos-universal/CMake.app/Contents/bin/ctest --test-dir build --output-on-failure`

Historical counts, each tied to a note, not to this documentation pass:

| When | Result | Note |
|---|---|---|
| 2026-11-06 initial | 4 CTest suites, `auval` succeeded, `au_host`, editor snapshot, >4 GiB CAF, 120 s soak | `VALIDATION.md` opening section. Logic and GarageBand insertion timed out on a save dialog. Not a pass |
| 0.2.0 | User confirmed the plug-in in Logic and sent waveform screenshots. `auval` manufacturer MKP Works. 4 suites. Engine covered cycle sample positions, loop-from-seek, pause, one-pass stop | `VALIDATION.md` “Sketch Tape 0.2.0”. In-project check of that revised UI was still pending |
| 0.3.0 | User confirmed button drag of a WAV into Logic. Processor test covered transport-record start, names on the WAV, preparing → ready → editing. Waveform-surface drop **still open** | `VALIDATION.md` “Sketch Tape 0.3.0” |
| 0.4.0 multimedia | 5 suites plus marker edits. 120 s soak. Synthetic capture export. `auval` of the registered 0.4 component **still open** at that writing | `VALIDATION.md` “Sketch Tape 0.4.0” |
| Library | 6/6 baseline, then 9/9 including `library`, `media`, `music_automation_double`. AAC run outside the restricted sandbox. Library app launched and indexed 47 tapes | `docs/library-validation.md` (2026-11-14) |
| Images | 11 suites: the nine above plus `images` and `clipboard`. Logged-in smoke test for import, viewer, caption persistence | `docs/image-attachments.md` |

Current CTest names and what they own:

| CTest | Binary | Asserts (see the test `require` strings for the exact predicates) |
|---|---|---|
| `engine` | `tests/Engine.cpp` | Input samples, follow wait, offline exclusion, duplicate live mark, cap disarm, complete and partial passes, `crossesLoopBoundary`, WAV timestamps, torn journal, peaks, project frames across a wrap, measure snap, one-shot preview, loop after seek, pause, disable-loop at the boundary, preview markers, live checkpoint, unwritten export rejected, discontinuity, checkpoint fault, reserve, disk failure, overrun |
| `long_caf` | `engine_tests --long` | CAF past 4 GiB, bounded resident growth, RF64 tail and `bext` reference |
| `processor` | `tests/Processor.cpp` | Editor destroyed while capturing, 37-frame delay with and without source compensation, preview mixed while a second capture records silence, state restore leaves capture and preview stopped, sample-rate change finalizes, project filter default, recording table columns, project UUID restore, drag overlay transitions |
| `recovery` | `tests/Recovery.cpp` | Interrupted writer / checkpoint, readable prefix |
| `marker_edits` | `tests/MarkerEdits.cpp` | Clamp to the tape end, duplicate suppression, undo/redo, rename/notes/colour/move/delete, Ideas and asset links, legacy `flags.idx` left intact. Does not exercise shifted or pending marks |
| `recording_state` | `tests/RecordingState.cpp` | `recordingPresentation` for follow/free × engaged × status |
| `library` | `tests/Library.mm` | Project filter, UTF-8 annotations, favorite/tags, stale revision, FTS, deleted and corrupt catalog, collections, relocation, duplicate UUID, WAV export, job persistence, cancel leaves the source |
| `media` | `tests/Media.cpp` | Float specials, bit-exact WavPack, seek, UUID and marker coordinate preserved, WAV round trip, writer/reader lease refusal, cancelled archive keeps CAF, AAC decoded frame count |
| `music_automation_double` | `tests/Music.mm` | Two-track order, album metadata, saved ids, no duplicate on repeat, denied automation error. Not Music.app |
| `images` | `tests/Images.mm` | Formats, limits, links, hash repair, rebuild, library copy, legacy snapshot migration, tombstones |
| `clipboard` | `tests/Clipboard.swift` | Isolated named pasteboard. Does not touch the general clipboard |

`tests/AUHost.mm` and `tests/Soak.cpp` are built and are not CTest entries. `tests/CaptureIntegration.py` is the synthetic video timeline check.

Processor integration detail worth reusing: a simulated 37-frame upstream delay places the impulse at frame 137 with no compensation and at frame 100 when the source is scheduled 37 frames early. That encodes “alignment is at the insert, compensation is the host’s job.” It is **automated**. It is not a Logic PDC measurement.

## Reproducible Logic test cases

Use a disposable project. The original attempt on 2026-11-06 hit a save/discard dialog in the user’s open project and stopped. Do not save, discard, or restart that project.

Fixture: `python3 scripts/alignment-fixture.py` writes `build/alignment-120bpm.wav`. Mono, 120 BPM, 4/4, 192,000 frames, first impulse at frame 12,000.

The checklist below is the union of `VALIDATION.md` “Remaining Logic acceptance checks”, the 0.4 live list, `docs/recording-states.md`, and `docs/image-attachments.md`. None of these items are marked **verified in Logic** for the current tree unless the note in the right-hand column says the author already saw them on an older build.

| # | Case | Expected if the source behaves as written | Status |
|---|---|---|---|
| 1 | Insert on a mono audio track and a stereo bus. Rename the track before and after arming. Minimum editor size | Folder prefix and manifest `label` follow manual override, else host context name, else `Track`. Layout stays usable. MARK remains the large control | **still open**. `au_host` context rename is not Logic |
| 2 | Fixture at bar 5, cycle bars 5–7, tempo 120, Follow Transport. Mark midway through pass 2. Close the editor for two passes. Stop mid-cycle | Pending, then a complete pass at the cycle locator. Partial pass on stop. Editor close does not stop the writer (`releaseResources` does, on teardown) | **still open**. Pass math is **automated** |
| 3 | While capture continues, drag the finished pass and also Save Selection. Count 192,000 frames, 12,000 frames of leading silence, impulses at 12,000 / 60,000 / 132,000 / 180,000. Null test at unity. Record the free-drop position separately from Move → To Recorded Position | Export keeps silence and writes `bext`. Drop position is Logic’s. The menu command is the placement step | Drag-from-button **verified in Logic** on a pre-0.3 build. Waveform drag, null test, and the menu command **still open**. Timestamp math **automated** |
| 4 | Look-ahead limiter before Sketch Tape, unity gain, note latency, buffer, Low Latency Monitoring, PDC off and all. Repeat with the limiter after Sketch Tape | Captured impulse matches the signal at this insert. A later latency plug-in does not rewrite the file | **still open**. 37-frame processor fixture is **automated** |
| 5 | Guitar input: manual capture during playback, stopped transport with monitoring on and off, bypass, freeze, offline bounce | Follow appends after a gap. Offline adds no frames. Bypass does not capture. Internal preview is not in the tape unless an external route returns it | **still open**. Offline and bypass exclusion **automated** |
| 6 | Space in preview, hold the key, text field, focus back on the Tracks area. Optional MIDI Note On with the editor closed | Space marks only in the preview-only condition. MIDI marks via the processor callback | **still open**. Duplicate-frame suppression **automated** |
| 7 | Save and reopen. Duplicate the insert and capture on both. Move a tape folder, relink, preview, export. Reopen a project that references an exported WAV | Restore leaves capture and audition stopped. Distinct recording UUIDs. Relink by UUID inside the saved root | **still open** in Logic. Restore and duplicate isolation **automated** |
| 8 | GarageBand mono and stereo, render, editor, record, stop, export. Note which timing fields arrive | Secondary host from the brief | **still open**. The 2026-11-06 attempt timed out during AU scan |
| 9 | One-hour Logic soak: 60-minute cap, editor closed ≥ 15 minutes, two marks, export an earlier pass while running, one transport pause, 172,800,000 frames at 48 kHz, disarmed on the next play | Cap finalizes and stays disarmed | **still open**. `soak 120` and `long_caf` are not this test |
| 10 | Free Record while Logic is stopped, then Follow with a tempo change. The 0.4 checklist also says MARK −10 and MARK +2 | Current editor has **MARK NOW** only. `addShiftedMarker` is not in the tree. The handoff’s pending-mark timer is not in the tree. Undo/redo of a normal mark is **automated** | Shifted-mark Logic check is **not applicable** to this UI. Free Record and Follow in Logic remain **still open** |
| 11 | Video: region on each display, camera, collapse panel, deny permissions, kill the helper during audio capture | Audio writer continues. Helper failure stays in the helper | Synthetic export recorded. Live hardware **still open** |
| 12 | Images from the installed AU: project with no tape, paste, drop, link to a marker and an Idea, Capture Screenshot of a plug-in window while recording | URL open does not capture. Record-only screenshots have no invented frame | Library smoke test recorded. Logic session **still open** |

## Open checks called out by topic

### Export alignment

**implemented** and **automated**: `exportWave` time reference for a full cycle pass and a partial selection; zero is a valid timestamp; missing position omits `bext`; RF64 length and tail sample; leading silence retained; no normalize step in the exporter.

**still open**: Logic Move → To Recorded Position, RF64 import, a project whose SMPTE origin is not 01:00:00, and the PDC matrix in case 4. `getEditOriginTime()` is called. Existing notes say the JUCE AUv2 wrapper generally does not provide it. Confirm on a disposable project before describing the origin as host-supplied.

`crossesLoopBoundary` is **automated** and unwired. A future insert command must not be described as present.

### Cycle boundaries

**automated**: in-buffer wrap, complete pass `[1000, 2000)`, partial end at the cap, project frame `4000 + offset % 1000` in the engine fixture, measure snap that refuses to cross a stop.

**still open**: the bar 5–7 Logic session, a tempo change mid-cycle in Logic, and any claim about within-buffer tempo ramps. The code reconciles with the next host position. It does not claim sample-accurate ramps inside the buffer.

### Long recordings

**automated** historically: CAF payload beyond 4 GiB readable by Core Audio, RF64 export, resident growth bound in that run, 120 s paced soak (5,760,000 stereo frames).

**still open**: `soak 3600`, the one-hour Logic procedure, multi-hour archive, and memory of the editor over a long tape. Do not report the accelerated writer test as an hour inside Logic.

### Low disk space

**automated**: start refused at the reserve, mid-capture reserve error, checkpoint failure leaves the last good manifest, overrun preserves the prefix, archive preflight math, image import space check.

**still open**: a small volume, two instances plus an archive job, warning banners versus hard stop, and power loss. The 250 ms checkpoint is the stated crash window, not a durability proof.

### Multiple instances

**implemented**: separate `instanceId`, separate `Recorder`, new directory per `start`, shared `projectId` until fork, Capture helper one video session with an owner id per command.

**automated**: processor restore does not resume capture or preview. A second capture in the processor test records silence while the first auditions (preview is mixed after the tap).

**still open**: two inserts in one Logic project, both capturing, distinct folders, and a duplicated project that should keep `projectId` until fork. Also **still open**: concurrent Library archive against a tape the plug-in has open for preview (leases are **implemented**; the host race is not demonstrated in Logic).

## Conflicts to preserve in test plans

| Topic | Original requirement | Current tree | What a test should report |
|---|---|---|---|
| Preview | `BUILD_BRIEF.md`: play once, no loop mode | `Preview::loop` default true, UI “Loop Playback”, state default true | Both modes **automated**. Logic toggle **still open**. Do not file the default as a surprise regression unless the author wants the brief restored |
| Placement | Do not promise the drop position | Timestamp plus the user command Move → To Recorded Position | Report drop position and menu-command position as separate measurements |
| Record control | Manual Record/Stop plus Follow Play | Follow Transport and Free Record. Record pauses or resumes. New Recording finalizes | State labels **automated**. Logic transport matrix **still open** |
| Spacebar | Off by default | `markerSpace` default true, preview-only, transport stopped | Host key consumption **still open** |
| Shifted marks | 0.4 checklist and `docs/technical-handoff.md` describe MARK −10 / MARK +2 and pending settlement | `createMarker` writes a resolved mark. No shifted-mark control | Do not write a Logic step that presses those buttons against this tree. Scheduled sidecar rows are retained and hidden from the resolved list |
| Library scope | Recorder brief had no catalog | Library is a later request, partially delivered | Use `docs/library-requirements.md` for unfinished boxes. Do not treat a green `library` test as the whole specification |
| Destructive AAC | Requested as a master replacement | Export-only. UI withholds replacement | A test that expects CAF to disappear after AAC should fail |
| Direct region insert | Investigated, not shipped | Drag and Save Selection only | Accessibility helper must not be described as installed |

## Evidence rule for the next coding session

Before writing “verified”:

1. Name the binary: build tree path or installed component plist version and mtime.
2. Name the test command and its exit status from this session.
3. For Logic, name the disposable project and the case number above.
4. Keep **automated** and **verified in Logic** in separate sentences.
