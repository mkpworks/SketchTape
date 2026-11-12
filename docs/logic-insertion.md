# Logic insertion investigation

Status: investigation and loop-boundary validation only. No insertion helper is installed,
no Logic project was modified, and the existing drag/export workflow is unchanged.

## Separate action

Keep Drag Audio into Project. Add Insert Audio into Project only when an actual insertion
bridge is available and verified. Do not rename the drag action or claim that exporting a
WAV inserts a region.

The user clarified that only a loop boundary should trigger the overlap restriction;
the current capture/preview playhead is not a boundary for this purpose.

`crossesLoopBoundary` in Storage.mm checks the existing pass index and the checkpoint's
open-pass boundary. Exact endpoints are allowed. A partial selection inside a pass is
allowed. A selection with an interior pass boundary is not. The predicate is currently
not connected to the drag button, deliberately preserving existing drag behavior.
The insertion-only tooltip should read:

    This section overlaps the play boundary. Select audio within a single loop pass.

## Position source

Use the original host sample position, already written into exported Broadcast WAV
metadata by exportWave, including loop wrap offsets. Do not place by the displayed
approximate measure number. A partial pass retains its offset within the original loop.
The default project timecode origin must match Logic when no host origin was recorded.
If the timeline mapping is unavailable, insertion must explain this rather than guess.
A loop-free selection spanning a transport seek also needs a continuity check before
being represented by one region; a start timestamp alone cannot represent two positions.

## Integration findings

The installed AUv2 SDK HostCallbackInfo supplies tempo, musical location, and transport
callbacks, but no region-creation command. No usable Logic-specific region scripting
interface was found in the installed application's resources. Reading its scripting
dictionary with sdef failed; that failure alone is not evidence of an absolute absence.

Read-only UI inspection confirmed File > Import > Audio File… in Logic's menu.
Apple documents Edit > Move > To Recorded Position for an imported, timestamped region:
https://support.apple.com/en-ae/guide/logicpro/lgcpf7c0d489/mac

A separate macOS Accessibility helper is a candidate, not yet a verified implementation.
It should run outside the audio process, and never issue blind shortcuts from an audio
callback. Its Accessibility permission would be separate from Codex's permission.

## Required prototype workflow

1. Determine the destination policy: new audio track or selected audio track. An Aux
   channel is not an audio-region destination. This choice is pending with the user.
2. Preflight Logic's intended project, track destination, stopped/appropriate transport
   state, lack of conflicting dialogs, and required import/placement commands.
3. Snapshot and validate the selected committed audio and loop pass, then export a WAV
   with its original timestamp. Preserve existing recording and drag behavior.
4. Import using verified Accessibility elements; wait for the import to complete and
   identify the newly created region before selecting a positioning command.
5. Invoke To Recorded Position on that region only, and verify its final position.
   Do not report success merely because the command was sent.
6. Abort on ambiguous project/track/region or unexpected dialogs. Report whether an
   import occurred, so a retry cannot silently create duplicate regions. Do not blindly
   undo, delete regions, move existing content, or stop the user's recording.

## Validation required before installation

Use a disposable Logic project to verify full loop, partial loop, consecutive passes,
nonzero project origin, first bar, custom shortcuts, modal dialogs, wrong destination,
missing Accessibility permission, and imported-region identity/position. Verify failure
recovery and original drag/export behavior. The helper has not undergone these checks.

## Completed checks

Engine tests cover full-pass and partial-pass selections, exact start/end boundaries,
one-sample overlap, and multiple passes. The engine and processor regression executables
passed after adding the predicate. No insertion button has been enabled or deployed.
