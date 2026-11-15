# Build and install, as of 2026-11-15

Machine reference for pinned tools, commands, signing, and how to tell which binary a host loaded. Labels: **implemented** (script or CMake exists), **automated** (a test target), **verified in Logic**, **still open**.

This documentation pass did not run the build. Historical success is recorded in `VALIDATION.md` and `docs/library-validation.md`. Repeat the commands after you change code. Do not cite those logs as proof of the tree you just edited.

## Pinned dependencies

| Dependency | Pin | How it is checked | Location |
|---|---|---|---|
| CMake | 3.31.8 macOS universal | SHA-256 `d1449f969c54d5c00886d5b643340d493dfb3c81cb39ee29b35453395c11ebf7` of the downloaded `.tar.gz` | `deps/cmake-3.31.8-macos-universal/` via `scripts/build.sh` |
| JUCE | tag `9.0.5`, commit `d60b7a78030661574a615b586d9325ba7a7fa7dd` | `git -C deps/JUCE rev-parse HEAD` must match | `deps/JUCE`. First build clones `https://github.com/juce-framework/JUCE` |
| WavPack | 5.8.1 unmodified portable sources | SHA-256 `7322775498602c8850afcfc1ae38f99df4cbcd51386e873d6b0f8047e55c0c26` of the upstream tarball, recorded in `third_party/wavpack/ORIGIN.md` | `third_party/wavpack`. Already vendored. BSD `COPYING` |
| SQLite | `find_package(SQLite3 REQUIRED)` | System SDK | Linked by `sketch_library` and the Library app |
| Xcode | Script forces `DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer` | Does not change `xcode-select` | Toolchain clang, `MacOSX.sdk`, `arm64`, Unix Makefiles, `/usr/bin/make` |
| C++ | `CMAKE_CXX_STANDARD 20` | | |
| Deployment | `CMAKE_OSX_DEPLOYMENT_TARGET 13.0` for the CMake project | Capture helper compiled `-target arm64-apple-macos14.0`. Library app `-target arm64-apple-macos13.0` | |

License notes: `NOTICES.md`, `notices/JUCE-LICENSE.md`. Project source license is undecided. JUCE is AGPLv3 or the commercial JUCE 9 licence. Do not describe the tree as MIT. Do not publish the repo as part of a normal coding task.

First build needs network to GitHub for CMake and JUCE if `deps/` is empty. Later builds reuse `deps/`.

`xcode-select -p` on the original machine pointed at Command Line Tools. The script overrides `DEVELOPER_DIR` per run. The brief recorded Xcode 26.0.1 and a first-launch status of 69. The historical build completed without accepting a license. A new machine still needs a usable Xcode. Do not accept licenses on the user’s behalf.

## Build and test commands

From `/Users/Shared/LogicRecorderPlugin`:

```sh
./scripts/build.sh
./deps/cmake-3.31.8-macos-universal/CMake.app/Contents/bin/ctest --test-dir build --output-on-failure
```

`build.sh` configures Release, arm64, and builds with `--parallel 6`. One build produces:

- `build/Tape_artefacts/Release/AU/Sketch Tape.component`
- `build/Sketch Tape Library.app`
- `build/Sketch Tape Capture.app`
- test binaries: `engine_tests`, `processor_tests`, `recovery_tests`, `marker_tests`, `recording_state_tests`, `library_tests`, `media_tests`, `music_tests`, `image_tests`, `clipboard_tests`, plus tools `soak` and `au_host`

CTest names (**implemented** in `CMakeLists.txt`): `engine`, `long_caf` (`engine_tests --long`), `processor`, `recovery`, `marker_edits`, `recording_state`, `library`, `media`, `music_automation_double`, `images`, `clipboard`.

`long_caf` needs on the order of 9 GB free and deletes its temp data on success. AAC and pasteboard tests need the system codec and pasteboard services. A sandbox that blocks those services is not a reason to skip the assertion. `music_automation_double` uses an in-process double and does not import into the user’s Music library.

Other tools, not CTest:

```sh
./build/soak 120
./build/au_host "$PWD/build/Tape_artefacts/Release/AU/Sketch Tape.component"
python3 tests/CaptureIntegration.py "$PWD/build/Sketch Tape Capture.app"
python3 scripts/alignment-fixture.py
python3 scripts/rebuild-waveform.py "/path/to/finalized/tape"
```

`soak 3600` is the one-hour paced engine run. It is not a Logic soak. Capture integration needs a logged-in GUI session, ffmpeg, and ffprobe. It generates its own media and does not open the camera.

Default configure leaves `SKETCH_INSTALL_AFTER_BUILD` off. The AU post-build step is `codesign --force --sign - --timestamp=none` on the built component. The install-after-build path runs `scripts/post-build-au.sh`, which can refresh AU caches and stop AU hosts. Leave it off unless the user asked to install.

## Installing the three bundles

Quit Logic before replacing the component it has mapped. The installer swaps the bundle with `renamex_np` so a still-running host keeps the inode it already loaded. The new file is what the next launch sees.

| Script | Source default | Destination | Guard |
|---|---|---|---|
| `scripts/install-local.sh` | `build/Tape_artefacts/Release/AU/Sketch Tape.component` | `~/Library/Audio/Plug-Ins/Components/Sketch Tape.component` | Existing bundle must have id `local.sketchaudio.sketchtape`. `codesign --verify --strict` before and after. `os.utime` so the bundle mtime changes |
| `scripts/install-library.sh [dir]` | `build/Sketch Tape Library.app` | `~/Applications/Sketch Tape Library.app` or `<dir>/Sketch Tape Library.app` | Refuses if the destination exists. Tells you to open it once to register `sketchtape-library` |
| `scripts/install-capture.sh` | `build/Sketch Tape Capture.app` | `~/Applications/Sketch Tape Capture.app` | Id `local.sketchaudio.sketchtape.capture`. Refuses while `SketchTapeCapture` is running |

`scripts/refresh-au.command` is the cache-refresh helper used when installation should also kick AU hosts. Read it before running it. It is separate from a plain `install-local.sh`.

Logic menu after rescan: **Audio Units → MKP Works → Sketch Tape**.

Ad hoc signature (`--sign -`) is the local development signature. Developer ID and notarization are **still open** distribution steps. There is no App Group. The Capture protocol directory is `~/Library/Application Support/Sketch Tape/Capture-v1` for the same user. That is not a sandboxed IPC design.

## Signing checks

```sh
codesign --verify --deep --strict "build/Tape_artefacts/Release/AU/Sketch Tape.component"
codesign --verify --deep --strict "build/Sketch Tape Library.app"
codesign --verify --strict "build/Sketch Tape Capture.app"
lipo -archs "build/Tape_artefacts/Release/AU/Sketch Tape.component/Contents/MacOS/"*
```

Expect `arm64` for the AU binary. Historical logs recorded a strict ad hoc verify. Re-run after a build you intend to call current.

Registered-component validation, after install:

```sh
auval -v aufx SkTp SkAu
```

`auval` sees the component Audio Component Manager resolves, which is the installed copy, not `build/` unless that path is the registered one. Historical `auval` success is for builds that were installed and validated on those dates (see `VALIDATION.md`: initial run, 0.2.0, 0.3.0). The 0.4 note says the validator for the registered 0.4 component still required installation. Treat a current-tree `auval` as **still open** until you run it.

## Which build Logic loaded

Logic can keep a component it opened at launch even after the file in `Components` is replaced. Distinguish these three binaries:

| Binary | How you know you are looking at it |
|---|---|
| Tree you edited | Source mtime and git status. Not a running instrument |
| Just built | `build/Tape_artefacts/Release/AU/Sketch Tape.component`. `au_host` with that path loads this file inside the test process. It does not prove Logic’s choice |
| Logic’s copy | `~/Library/Audio/Plug-Ins/Components/Sketch Tape.component`. Compare `CFBundleIdentifier`, `CFBundleShortVersionString`, `CFBundleVersion`, codesign hash, and directory mtime with the build tree |

Useful reads:

```sh
/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' ~/Library/Audio/Plug-Ins/Components/Sketch\ Tape.component/Contents/Info.plist
/usr/libexec/PlistBuddy -c 'Print CFBundleShortVersionString' ~/Library/Audio/Plug-Ins/Components/Sketch\ Tape.component/Contents/Info.plist
/usr/libexec/PlistBuddy -c 'Print CFBundleVersion' ~/Library/Audio/Plug-Ins/Components/Sketch\ Tape.component/Contents/Info.plist
stat -f '%Sm %N' ~/Library/Audio/Plug-Ins/Components/Sketch\ Tape.component
```

CMake project version is `0.4.0`. JUCE normally publishes that as the component version. The Library plist is independently `0.5.0` (`library/Info.plist`). The Capture plist is `0.4.0` (`companion/Info.plist`). Matching `0.4.0` on the AU does not prove the Library or the latest image work is what Logic loaded. The AU and the Library are different bundles.

After `install-local.sh`, the installed directory mtime is touched even if bytes were identical, so a fresh mtime means the installer ran. It does not mean Logic has reopened the file. Quit Logic, launch again, rescan in Plug-in Manager if the old name remains, then run `auval`.

`au_host` (source `tests/AUHost.mm`) instantiates a component from an explicit path, opens the Cocoa view, and can render. Use it to inspect the build tree. Use `auval` plus a disposable Logic project to inspect the installed component. Opening the user’s current Logic project is out of bounds when it has unsaved work. The original validation attempt stopped on a save dialog. **still open** for this tree.

Native probe versus Logic: `au_host` accepts a context name the test sets. Logic’s track-name string is a separate check and was already called out as unverified in the first validation record. `updateTrackProperties` is **implemented**. The name Logic actually sends is **still open** until a disposable project shows it in the manifest `label` and the folder prefix.
