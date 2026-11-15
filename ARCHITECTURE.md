# Sketch Tape 0.4 architecture

Sketch Tape is a JUCE C++/Objective-C++ **AUv2 insert effect** (arm64, macOS 13 or later). The AU keeps its existing bundle ID and component codes so Logic projects can find it. There is no AUv3 target or app group. The Swift **Sketch Tape Capture** background app requires macOS 14 or later. All routine capture, review and export controls are in the AU’s Video & Capture panel. The background app owns permissions, the movable desktop outline, the capture devices, encoding and export. It has no Dock window.

## Audio and timing

The AU receives its input and host context through JUCE’s AUv2 wrapper. JUCE queries the host beat/tempo, musical-location and transport callbacks and exposes them through `AudioPlayHead::PositionInfo`. PPQ is measured in quarter notes. The AU preserves its input signal and puts a copy in the existing fixed-size queue. The writer thread appends float32 LPCM to `audio.caf`, aggregates peaks, and checkpoints the manifest and timing indices. Preview still reads separately and mixes downstream of the recorder tap. No capture commands, filesystem work, Objective-C calls, encoders, locks, or allocations were added to the AU render loop. Capture can start without the agent or any video permissions.

An integer tape frame identifies a position. It keeps advancing when Free Record receives samples with Logic stopped and does not follow the host when Logic seeks or loops. Follow Transport continues to omit periods without recorded audio. A rate or channel-layout change finalizes the current tape. The frame at the end of the last accepted render block is the live marker cursor. In review, an explicit preview cursor takes precedence over the tape end.

`music.map` records tempo and meter observations off the audio thread for screenshot context. Old tapes fall back to parsing `timing.jsonl`. Observations while stopped and retained values carry estimated provenance. Absent host values use the tape's fallback timing (120 BPM, 4/4 by default).

`clock.map` stores tape frame, host uptime nanoseconds, whether the anchor came from AU host time, discontinuity, and the previous block’s exclusive clock end. The writer makes periodic anchors and starts new spans after gaps or clock changes. Callback arrival time is a fallback if the AU has no host timestamp. The manifest stores an estimated boot epoch derived from Mach continuous time and wall time, so stale uptime values after a restart are rejected without a privileged sysctl. Major manual wall-clock changes may make a live mapping unavailable.

The agent uses ScreenCaptureKit’s frame display time where available and converts camera presentation timestamps from the AVCaptureSession synchronization clock to the Core Media host clock. Each track preserves its source timestamps and first/last matching host anchors. Export uses piecewise clock spans to account for offsets, pauses, and linear drift between anchors. It leaves black where there is no footage and uses only the original AU audio. Review uses muted native AVPlayers that follow the audio preview cursor; playback corrections are approximate. No live capture or long-run drift claim is made from synthetic tests.

## Metadata, edits and recovery

Each tape is a portable directory. Its existing manifest UUID is the session key. All paths in media sidecars are relative to that tape. The following are additive:

| File | Purpose |
| --- | --- |
| `edits-v1.json` | Versioned marker and Idea objects and the last 512 edit commands, with stable IDs, timestamps, and before/after values. |
| `active-v1.lock` | Writer lease used to guard against deletion during capture. The OS releases it on exit. |
| `music.map`, `clock.map` | Compact musical timing and audio-to-host clock observations. |
| `Media/<uuid>.json` | Snapshot/context or video asset metadata. |
| `Media/<uuid>.png`, `Media/<uuid>.mov` | Original captures. An unfinalized MOV is kept as `*.partial.mov`. |

The marker/Idea sidecar is replaced atomically under a tape-local file lock. A bad sidecar is reported rather than overwritten. The agent writes distinct media objects and never writes this edit sidecar. A journal command stores the item before and after an edit. Undo/redo only changes metadata, and a new edit clears redo. Scheduled marks from older builds remain in the sidecar. Resolved marks remain visible.

Existing CAF files, manifest IDs, timing/pass files, flag indices and optional legacy names are read in place. The overlay uses legacy ordinals in that session and does not migrate or rewrite the index. New markers carry UUIDs in the sidecar and do not appear in older versions of the plug-in. Existing Idea records and their media links remain in tape sidecars for compatibility.

A screenshot asset records request and actual host time separately, a request frame and an observed audio frame when there is coverage, capture source, dimensions, saved musical context and suggested nearby marker. A window capture also records the observed application and window title. This is visual context, not plugin parameter state or preset recall. Media review detects missing files. A crashed agent may leave a partial movie; the underlying tape and any independently finalized assets remain recoverable.

## Local command protocol and failure isolation

The AU and agent exchange version 1 JSON in the same user’s private `~/Library/Application Support/Sketch Tape/Capture-v1` directory. A command includes a unique ID, owner (AU instance), boot/monotonic time, action, and when applicable tape path, verified tape UUID, source selection or export range. The agent claims and removes each request before execution, expires stale commands, and suppresses duplicate IDs in memory. It writes a heartbeat and a response event keyed by AU instance. The UI detects stale heartbeats and never needs to call the helper from the render path. This protocol is local to one trusted macOS user; it is not a network service or a sandboxed distribution contract. There is one active video capture in the helper at a time; one capture can contain two independent tracks.

The agent reserves free space, uses bounded sample queues and hardware-capable system H.264 encoding, and monitors stream, display and camera failures. Camera preview uses low-resolution JPEGs under an editor lease so it expires if the panel closes or the editor disappears. Video capture does not use that lease and continues when the panel collapses. Permissions are checked only by the agent. To enable sandboxed distribution, use a reviewed shared container/IPC and stable code signing; the current local builds are ad hoc signed.

## Audio Library additions

The new `sketch_library` target owns the rebuildable local SQLite/FTS5 catalog and portable annotation/project/collection/job/Music-export sidecars. `MediaReader` extends existing frame reads, preview, waveform detail and WAV export to verified float32 WavPack masters while the recorder continues writing CAF. The separate `library_app` target is an AppKit/Swift shell with bundled WebKit HTML/JS, a versioned operation bridge, native playback and background service queues. No library work was added to the real-time audio callback.

See [library architecture, formats and lock ordering](docs/library-implementation.md) and the [remaining requirement checklist](docs/library-requirements.md). Existing uncommitted Recording/Playback work remains the baseline for these additions.
