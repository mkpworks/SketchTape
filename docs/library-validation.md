# Library development validation — 2026-11-14

## Build

`./scripts/build.sh` succeeds for the AU, existing helper, recorder/library static libraries, standalone Library application and tests. The standalone Library and AU both pass `codesign --verify --deep --strict`. `library/Info.plist` passes `plutil -lint`; `git diff --check` passes. No installed AU was replaced.

## Tests

Baseline before implementation: **6/6 passed**.

Final compiled implementation: **9/9 passed**, total 7.03 seconds in the final recorded run:

- engine
- long_caf
- processor
- recovery
- marker_edits
- recording_state
- library
- media
- music_automation_double

Command: `deps/cmake-3.31.8-macos-universal/CMake.app/Contents/bin/ctest --test-dir build --output-on-failure`.

The macOS codec service is unavailable to the restricted execution sandbox. The AAC-containing tests were run with reviewed access outside that sandbox. No encoder failure was bypassed or converted into a passing skip. The full suite passes with the system codec service available. Music tests use a test double and do not import into the user's Music library.

`library` covers project capture/filter, UTF-8 annotations, favorite/tags, revision rejection, FTS notes search, deleted/corrupt catalog recovery, retained collection data, relocation without duplicate rows, duplicate UUID detection, validated metadata fields, WAV export, persisted completed/cancelled jobs and source preservation on cancellation.

`media` covers mono/stereo float32 including signed zeros, infinities, NaNs and subnormal samples; bit-exact WavPack encoding/decoding; random seek; preserved recording UUID and marker coordinate; bit-exact WAV payload round trip; active-writer/reader-lease refusal; cancelled archive preservation; and non-destructive AAC export with full decoded-frame-count validation.

`music_automation_double` covers a two-track ordered import, personal album metadata, playlist/track identifier retention, repeat-export duplicate avoidance, and denied automation errors. It does not establish actual Music scripting or cloud behavior.

The processor test was updated to wait for asynchronous list completion rather than assuming a blocking scan. It also verifies the default-checked project filter, additional recording-table columns, project UUID state restoration and existing recording/preview/layout behaviors.

## Actual application observations

The built application was launched and relaunched through the macOS UI. It indexed **47 existing recordings** and displayed indexed storage of **2.6 GiB**. Searching `Audio 3` returned one row. Opening it displayed title/notes/tags/favorite/status controls, the waveform control, 48 kHz stereo metadata, 1,969,280 committed frames, and musical context labeled as host-observed (146 BPM, 4/4). No existing recording audio or annotations were edited during these observations; indexing creates coordination lock files and the local catalog.

Native launch/relaunch and the executing JavaScript search/detail flow were observed. A separate Node syntax probe was unavailable in the tool runtime; it is not claimed as a passed check.

## Not yet verified

No claim is made for this build's real Logic recording/drag/restore/Save As behavior, actual Music import/playlist/album behavior, Automation permission prompts, cloud/iPhone availability, full crash injection, archive-scale benchmarks, or physical external-volume/low-space behavior. The original automated recorder tests passing is necessary but does not replace these host acceptance tests.
