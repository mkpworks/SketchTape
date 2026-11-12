# Build brief: a focused Logic ideas recorder

You are implementing this project, not merely proposing an architecture. Work autonomously through implementation, compilation, meaningful automated verification, and the host checks possible on this machine. Keep the user informed. Do not claim host behavior has been verified unless you actually verified it. The user deliberately reserved coding for this new chat; this brief is the agreed planning handoff.

## Workspace and current environment

- Workspace: `/Users/Shared/LogicRecorderPlugin`. Read this file and any applicable AGENTS.md before working. The folder was empty before this brief was created; there is no implementation to preserve yet. Recheck the current contents.
- Observed November 6, 2026: Apple Silicon (`arm64`), macOS 27.2, Logic Pro 13.0 at `/Applications/Logic Pro.app`, a separate Logic Pro Creator Studio 12.2 installation, GarageBand, and Xcode 26.0.1 at `/Applications/Xcode.app`.
- `xcode-select -p` currently points to `/Library/Developer/CommandLineTools`, not full Xcode. Git and clang are present. `cmake` was not found on PATH.
- Prefer a per-command `DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer` over changing the machine's global developer directory. Verify the SDK/toolchain and whether Xcode first-launch/license steps are complete. If an interactive Apple agreement or administrator action is necessary, explain the exact user action; do not accept agreements on the user's behalf.

## Product purpose and boundaries

Build a polished, single-purpose Audio Unit effect: a cassette-like ideas recorder that continuously captures the signal at its insert, remembers musical context, flags good moments, and makes them easy to drag back into Logic.

Primary workflow: the user cycles a backing track, improvises guitar for minutes, clicks a large Mark button on a good passage, and later drags that complete cycle pass into Logic at its original musical position. No take management during performance.

This is NOT a performance looper or a DAW. Exclude overdubbing, loop playback, time stretching, pitch shifting, effects, comping, destructive editing, automatic phrase detection, cloud accounts, telemetry, and global keyboard interception. A simple play-once audition is in scope.

Logic Pro 13.0 on this Mac is the primary target. GarageBand is a secondary compatibility check. Do not build Pro Tools/AAX, Windows, or other formats for this release. Keep the recording core separate from JUCE/host integration so future formats do not require a rewrite.

## Framework, downloads, and licensing

- Use modern C++, JUCE, CMake, and Apple's build tools. Build an AUv2 audio-effect `.component` first, with mono and stereo configurations appropriate for guitar tracks and buses. Keep the first local build arm64; do not promise Intel support without testing it.
- JUCE is the user's chosen framework. Use an official stable JUCE release compatible with the installed toolchain, pin an exact release/commit, and record it. Obtain it from `https://github.com/juce-framework/JUCE` or the official download at `https://juce.com/get-juce/`. Never rely on a floating development branch.
- Supply an explicit reproducible dependency bootstrap/build path. A pinned CMake FetchContent dependency is acceptable; document the initial network requirement and cache location. No account credentials belong in the repository.
- If CMake is missing, obtain an official macOS release from `https://cmake.org/download/` or `https://github.com/Kitware/CMake/releases`, preferably staged locally without installing a package manager or making system changes. Follow the execution environment's network and filesystem permissions. Do not introduce paid dependencies.
- The user accepts JUCE licensing and will pay for a suitable tier if necessary. At planning time JUCE Starter was free with all features and a $20,000 annual revenue/funding eligibility limit. Verify the current terms rather than treating this as a permanent entitlement: `https://juce.com/legal/juce-9-licence/`. Eligibility differs for individuals and companies. AGPLv3 is another route; do not equate selling software with automatically requiring a paid license.
- Read JUCE's LICENSE.md and preserve dependency notices. The user may open-source the project on GitHub and sell inexpensive builds. Do not publish, create a public repository, select a final project license, or represent the entire dependency tree as MIT without resolving the licensing choice. A clearly documented pending project-license decision is acceptable for the local prototype.
- Apple's SDK/system frameworks are platform dependencies, not open-source libraries. Public Developer ID signing/notarization is separate from JUCE and may require Apple Developer Program membership. Local development should proceed without a distribution certificate.

## Required behavior

### Capture and safety

- Manual Record/Stop starts and ends continuous capture. There is no redundant Continuous mode: manual capture already keeps running.
- Optional Follow Play latches into an armed state and captures while Logic plays, independently of Logic's Record button. Preserve a single logical recording across transport stops/starts, with explicit discontinuity events. Cycle wraps append audio; never overwrite earlier passes.
- Configurable duration cap with a reasonable initial default of 60 minutes, presets, Custom, and Unlimited. Count captured audio duration. On reaching a cap, finalize and disarm, including Follow Play; do not immediately restart on the next callback.
- Maintain a disk-space reserve even in Unlimited mode. Show elapsed/remaining time, meters, and distinct Armed/Recording/Waiting/Stopped/Error states. Never imply audio is being captured when the host supplies no audio.
- Record when the editor is closed. A host can suspend/bypass/unload processing: do not promise capture in those states or when Logic is stopped without callbacks. Verify what the host actually does and document limitations.
- Pass incoming audio through unchanged, with no added processing latency in capture-only mode. The insertion point determines dry/wet content. No microphone permission is needed merely to process host-provided track audio.
- Exclude offline bounce from capture by default. Handle reset, reinitialization, sample-rate changes, resource teardown, and shutdown deliberately.
- Multiple instances must have independent identities, files, and bounded resource use. No automatic resume of recording solely from restoring a project/preset.

### Flags and retrieval

- Make MARK the largest/easiest mouse target, approximately 160 by 64 logical points or larger if layout permits. Clear text and flag icon, instant acknowledgment, no naming dialog. Repeated intentional clicks may create separate flags.
- Optional spacebar-to-Mark only when the editor actually has keyboard focus, off by default. Ignore auto-repeat and text-editing contexts. Do not intercept system-wide keys. Verify whether Logic forwards/consumes it; do not claim host transport is unaffected without a host test.
- A flag stores a precise recording sample offset and available host context. During cycling, soft-select the containing captured cycle pass and list it as a flagged passage. If the pass is incomplete, show Pending until it completes. At stop, preserve available partial audio and identify it as partial.
- Retain original audio. Selection edits change references, not source samples. Outside a cycle, Mark drops a pin for navigation and manual range selection.
- Display elapsed capture time and available bars/beats without confusing them. The capture timeline advances monotonically even as Logic cycles backward.
- Navigable/zoomable waveform, overview, draggable selection boundaries, Follow live/Return to live, and a compact flagged-passages list. Simple play-once preview with seek/stop and level; no loop mode.
- Define and document preview routing. Capture input before adding audition audio so preview is not internally re-recorded; warn about unavoidable external routing feedback only where relevant. Audition playback must never start unexpectedly on restore.

### Export and alignment — essential, not optional polish

- Drag entire recording, a flagged passage, or custom selection into Logic. Also offer WAV export as a fallback.
- Render/materialize files on background workers before initiating a valid external file drag; use an explicit Preparing/Ready state if needed. Never block the audio callback or make a drag depend on a nonexistent file. Keep dragged files stable long enough for host import/reference; do not delete on an arbitrary short timer.
- Export captured cycle boundaries exactly, including leading silence. Do not trim to the first transient. Full original-resolution output, no normalization by default. Any optional edge fades must not shift time or change duration.
- Distinguish internal sample alignment from automatic region placement. Primary guarantee to verify: placing an exported pass at its documented original cycle start aligns it with the captured project audio. Investigate host timestamp support but do not promise that plain dragging automatically places regions at original timestamps.
- Test latency compensation with a deterministic signal and a latency-inducing insert. Document whether alignment is relative to plugin input and how host latency affects it; do not silently assume callback sample position proves musical alignment.
- Support extracting a finalized portion while capture continues, without racing the writer or reading unwritten data. A recording still in progress may export only a safely committed snapshot.

## Metadata and storage design

Prefer per-recording folders over a central database. Suggested contents: `audio.caf` (or recoverable CAF segments), `recording.json`, append-only `timing.jsonl`, and rebuildable `waveform.cache`. Choose final details after a small format/streaming spike; do not add a database merely for flags. If a future library needs SQLite, it should be a rebuildable index.

- Use CAF/64-bit-capable capture storage; ordinary RIFF WAV cannot be the sole unlimited-recording format. Segments may appear as one logical continuous recording. Verify the writer actually supports recordings beyond 4 GB. At 48 kHz stereo float32, budget about 1.38 GB/hour per instance.
- Assign recording, session, and instance UUIDs. Automatic readable timestamped names, e.g. `BlueBass1_2026-11-06_14-32-08_a7c2`. Persist UTC creation time and timezone/offset for local display. Calendar timestamps are never the alignment clock.
- Obtain host track/context name if available (AU ContextName / JUCE track properties), permit a manual label, and fall back gracefully. Test insertion and rename propagation in Logic. Snapshot the initial label for stable filenames, sanitize filesystem characters, and preserve the original string in metadata.
- Do not assume access to Logic project path/name, markers, regions, other tracks, or a full tempo map. Use an explicit session label saved in plugin state, with a small recording picker. Save file references/IDs, selections, and flags; never embed hours of audio in plugin state. Duplicated instances must not collide or concurrently mutate the same active recording.
- Store integer recording frame offsets for flags/ranges, explicit sample rates per segment, and optional host sample/beat positions. Include timing validity flags, tempo/meter observations, cycle locators, pass boundaries, transport gaps/jumps, and error/dropout events. Capture bounded timing observations with audio blocks and compact predictable runs off-thread. Account for events occurring inside a block where the API permits; state remaining boundary precision limitations.
- Journal changes, checkpoint with safe atomic replacement, tolerate an incomplete final journal entry, and provide recovery of completed audio after interruption. Flush policy should balance recoverability with disk load; state the possible loss window honestly.
- Disk errors/queue overruns must be visible and must not silently concatenate lost time as valid uninterrupted audio. Preserve live pass-through and completed audio; stop capture safely if continuity cannot be maintained.
- Provide understandable recording-folder selection/relinking and document how to collect/copy a session with its recordings. Avoid deleting source recordings automatically.

## Real-time architecture

Audio callback: bounded pass-through/copy work, preallocated queues, sample/timing capture, and buffered preview output only. No filesystem operations, allocations, locks that can block, JSON serialization, UI calls, or synchronous logging in render callbacks. Recheck framework helper guarantees rather than assuming they are real-time safe.

Background workers handle disk writing, buffered playback reads, waveform peak pyramids, metadata, exports, and cleanup. Memory must remain bounded over arbitrarily long recordings. Carefully coordinate stop/finalize/teardown so worker objects cannot outlive required resources or deadlock the audio thread.

## Visual direction

Restrained Logic-compatible dark interface, strong contrast, readable typography, large MARK target, subtle tape-counter character. Use JUCE standard controls for interaction/focus/accessibility; custom waveform drawing and selection are appropriate. No animated reel requirement, web UI, external fonts/assets, or distracting decoration. Resizable window with useful compact minimum size. Keep implementation/licensing details out of ordinary product controls.

## Implementation and verification

Build iteratively within this chat, rather than generating an untested code dump. First prove AU loading/validation and host timing/name retrieval; then capture/recovery; then flags/waveform/preview/export. Adapt internals based on evidence while preserving scope.

Deliver:

1. Complete source, pinned dependencies, reproducible bootstrap/build instructions, and dependency notices.
2. A locally compiled AU component, with its absolute path. Install to the user's Audio Units folder only through permitted actions; do not replace unrelated plugins or restart Logic without consent if unsaved work could be lost.
3. Meaningful engine tests: deterministic sample preservation, cycle mapping, ranges/export duration/alignment, cap disarming, queue saturation/disk error behavior, state restore/duplicate identities, recovery journal truncation, and bounded memory. Test real code paths, not copies of the implementation.
4. `auval` results for supported mono/stereo layouts, plus compile/test logs summarized honestly.
5. Actual Logic checks where UI access permits: insert, track naming, live monitoring, cycle capture, closed-window capture, flag/pass selection, file drag/import, alignment, restore, multiple instances, stopped-transport behavior, bypass/offline behavior. Use a disposable test project; preserve the user's projects and recordings. If a host check requires user performance or unavailable access, identify the exact remaining test instead of claiming completion.
6. Long-duration verification: >4 GB file/segment correctness (accelerated non-real-time engine test is acceptable), a documented manual one-hour soak procedure, and whatever actual soak duration is feasible. Do not claim an hour-long host test from an accelerated writer test.
7. README with controls, storage locations, project portability, known host limitations, licensing status, and clear remaining work. Finish with what works, what was tested, artifact paths, and any blockers.

## User involvement

No product decisions are required to start. Use `Sketch Tape` as a provisional display name, `LogicRecorderPlugin` as the repository/build project name, and clearly provisional manufacturer/plugin identifiers; choose stable identifiers before distributing public builds. Ask only when an actual account/license agreement, privileged installation, irreversible action, inaccessible host operation, or unresolved distribution decision requires the user. The user can later supply the preferred public name, publisher identity, source license, and signing credentials. Never request secrets in chat.

Do not publish to GitHub, buy anything, enroll in developer programs, or contact third parties. Complete all authorized local work and report concrete limitations. A broad implementation request does not override the environment's approval rules.
