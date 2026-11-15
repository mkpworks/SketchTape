# Sketch Tape, as of 2026-11-15

Human reference for the author. This file explains what exists, how to install the Audio Unit, and the record → mark → preview → drag workflow. It consolidates the repo `README.md`, `BUILD_BRIEF.md`, and the later library and image notes. It does not replace those files.

This pass read the source and the existing notes. It did not rebuild the project or open Logic. A claim is **implemented** when the current tree does it, **verified in Logic** only when an earlier note records a real Logic session, and **still open** when a host or physical check has not been recorded.

When an older brief and the current code disagree, both are named. The code is what the program does today. The brief remains the original requirement until a later request changed it.

## What Sketch Tape is

Sketch Tape is a local ideas recorder for guitar and other insert signals. It is an arm64 Audio Unit effect. You put it on the Logic track or bus whose sound you want to keep. It passes that audio through and writes a copy to a folder on disk. You mark a good moment, audition it, and drag a WAV back into the project.

Two applications share the recordings:

| Application | What it is | Role |
|---|---|---|
| Sketch Tape | AUv2 insert, JUCE, macOS 13+ | Capture, markers, waveform, audition, WAV drag |
| Sketch Tape Library | Standalone AppKit/WebKit app, macOS 13+, bundle version 0.5.0 | Browse, annotate, archive, export, images, Music |
| Sketch Tape Capture | Optional background helper, macOS 14+, version 0.4.0 | Camera and desktop video from inside the plug-in |

The Library can stay closed while you record. Audio does not depend on it. Video does not depend on the Library. Capture can stay uninstalled while you use audio and markers.

The CMake project version is **0.4.0**. The Library’s own plist says **0.5.0**. An installed Audio Unit on this Mac can be older than the tree you are reading. See the machine build note for how to tell which binary Logic actually loaded.

Publisher string in the component: **MKP Works**. Bundle ID `local.sketchaudio.sketchtape`. Component type/subtype/manufacturer: `aufx` / `SkTp` / `SkAu`. Menu path after a rescan: **Audio Units → MKP Works → Sketch Tape**.

## Versions this work was aimed at

The original brief, written when the folder was empty, named this machine as Apple Silicon, macOS 27.2, Logic Pro 13.0 at `/Applications/Logic Pro.app`, a separate Logic Pro Creator Studio 12.2 install, GarageBand, and Xcode 26.0.1. Logic Pro 13.0 is the primary host. GarageBand was a secondary check and did not finish. Creator Studio was observed on disk and has no recorded acceptance pass.

The plug-in and Library build for macOS 13 or later. One-shot screenshots and the Capture helper need macOS 14. The first builds are arm64. Intel is not a promised target.

Public Developer ID signing, notarization, and a project source license are still decisions. Local builds are ad hoc signed.

## How to install the Audio Unit

From `/Users/Shared/LogicRecorderPlugin`, after a successful `./scripts/build.sh`:

1. Save and quit Logic. A running Logic keeps the Audio Unit it already loaded.
2. Run `./scripts/install-local.sh`. It copies `build/Tape_artefacts/Release/AU/Sketch Tape.component` into `~/Library/Audio/Plug-Ins/Components/` and refuses to replace a bundle with a different identifier.
3. Open Logic, and rescan Sketch Tape in Plug-in Manager if an older copy is still listed.
4. Insert **Audio Units → MKP Works → Sketch Tape**.
5. Optional check of the registered component: `auval -v aufx SkTp SkAu`.

The default build does not install anything. `SKETCH_INSTALL_AFTER_BUILD` is off. Building again leaves the copy inside Logic’s plug-in folder untouched.

The Library installer is separate: `./scripts/install-library.sh`. It refuses to overwrite an existing Library app. Open the built or installed Library once so `sketchtape-library://open` is registered. The Capture helper, only if you want video, is `./scripts/install-capture.sh`.

## Record → mark → preview → drag

This is the path the current editor implements. Host confirmation of the whole path on the current build is **still open**. Pieces of earlier builds were **verified in Logic**, noted at the end.

1. **Record.** Choose **Follow Transport** or **Free Record**, then press the red Record button.
   - Follow Transport stays with the same tape while Logic plays, including across a cycle. When Logic stops, that tape stops accepting audio and waits. The next play appends.
   - Free Record keeps accepting host buffers even while Logic’s transport is stopped, as long as Logic is still delivering audio to the insert.
   - The length cap defaults to 60 minutes of captured audio. Zero means unlimited. A low-disk reserve still applies.
2. **Mark.** Press **MARK NOW** when the passage is good. There is no naming dialog. The flag is stored against the tape. If Logic is cycling and the pass is unfinished, the passage stays pending until that pass completes. Stopping mid-pass keeps the partial audio and labels it partial.
3. **Preview.** Disarm or pause capture. Playback controls appear. Select a range on the waveform, or use **Preview Mark** to audition the finished cycle pass (or about four seconds on either side of the marker when there is no finished pass). **Loop Playback** defaults on. Clear it to stop at the next selection boundary. The level slider adds the audition to this insert’s output. Capture copies the input before that audition is mixed, so the tape does not record its own preview unless some other route sends the output back into this input.
4. **Drag.** Press **Drag Audio into Project**. The selection turns amber while a float WAV is written into the tape’s `Exports/` folder, then blue when the file exists. Drag the blue waveform onto a Logic track. **Save Selection** writes the same kind of WAV to a folder you choose. The WAV keeps the leading silence, sample rate, channel count, and duration of the selection. A Broadcast Wave timestamp records the selection’s original Logic sample position when that position is known.

After the region is in Logic, select it and choose **Edit → Move → To Recorded Position**. Logic decides where the drag lands. The timestamp is what the later move uses. Snap settings in Logic affect later nudges. A selection that crosses a cycle boundary or a transport jump is still one continuous piece of tape audio with one start timestamp.

**Implemented** for steps 1–4, including the timestamp in the WAV. **Verified in Logic** only for an earlier generation: the author confirmed the plug-in was working and that a WAV could be dragged from the button into Logic. Dropping from the current waveform surface, and Move → To Recorded Position on a current export, are **still open**.

## What has happened so far

Work started from `BUILD_BRIEF.md` on a planning handoff. The brief asked for a single-purpose Audio Unit: continuous capture, a large Mark control, one-shot audition, and drag-back into Logic at the original musical position. Coding then proceeded through capture, recovery, markers, waveform, preview, and export. The author later confirmed basic Logic use and button drag. The interface grew Follow Transport and Free Record, persistent marker undo, and an optional Video & Capture panel. A source handoff was written, then a large library specification, then image attachments.

Today the tree contains:

- The Audio Unit and the JUCE-free recording core.
- Tape folders with CAF audio, a checkpoint, timing journals, and marker sidecars.
- The standalone Library, a rebuildable SQLite catalog, WavPack archiving, AAC listening copies, collections, and a Music export path exercised with a test double.
- Image galleries for projects, recordings, markers, and Ideas.
- The optional Capture helper for desktop and camera video.

The library specification is not finished. Destructive AAC replacement of the master is withheld. Several host checks from the original brief are still open, including alignment with plug-in delay compensation, a one-hour Logic soak, multiple instances in one project, and low-disk behavior on a real volume.

## Conflicts worth keeping in view

**Preview looping.** The original brief required a simple play-once audition and excluded loop playback. The current **Loop Playback** control defaults on, the project remembers it, and missing state restores it as on. The engine tests cover both one pass and looping. The loop option is **implemented**. A Logic session that confirms the control is **still open**. The original one-shot requirement is the older rule. The code is the newer behavior.

**Where a drag lands.** The brief said a drag must not be described as automatic placement at the original timestamp. The current workflow writes the timestamp and asks you to use Move → To Recorded Position afterward. That matches the brief’s caution. Whether Logic honors the timestamp for this exporter is **still open**.

**Space to mark.** The brief left Space off by default and only while the editor has focus. The current **Space in preview** control defaults on, and it marks only while the plug-in is previewing and Logic reports that the transport is stopped. MIDI marking defaults off. Whether Logic eats the spacebar is **still open**.

**Direct insertion.** A predicate exists that detects a selection crossing a cycle boundary. It is not wired to the drag button. There is no Insert Audio into Project action. Drag remains an export plus a manual drop.

**Shifted marks.** The 14 November handoff describes MARK −10 and MARK +2, including marks that stay pending until the tape catches up. The current plug-in has **MARK NOW** only. A mark is stored as already resolved. Older sidecar rows that are still scheduled stay in the file and are left out of the playable list.

## Where to read next

| If you want | Open |
|---|---|
| The Logic recording workflow in more detail | `2026-11-15_human_logic-workflows.md` |
| The Library, images, video, and Music | `2026-11-15_human_library-and-media.md` |
| File and symbol map for a coding session | `2026-11-15_machine_ARCHITECTURE.md` |
| Tape folders, IDs, and crash recovery | `2026-11-15_machine_storage-and-recovery.md` |
| Exact build and install commands | `2026-11-15_machine_build-and-install.md` |
| What tests exist and what Logic still needs | `2026-11-15_machine_VALIDATION.md` |
