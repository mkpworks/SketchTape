# Implementation status (SketchTape 0.5.0)

## Done in this pass

- Branding: SketchTape / TorusHead via `src/Brand.h`
- Playback: Play at end rewinds 30 seconds (or to start)
- Delete confirmation: single “Don't ask me again” label
- Storage sheet: Cancel / Escape dismiss without saving
- Save Selection: file panel parented to the plug-in editor
- Video & Capture panel and Capture helper removed from the build
- Free/Pro feature registry (`src/Features.h`) with all current features in both editions
- License manager + Gumroad verify client + serial-provider stub
- Settings license UI and development edition override
- Update manifest parser + Check for Updates action
- `scripts/release.sh` development / unsigned / signed / notarized modes

## Pending external accounts

- Apple Developer ID signing credentials
- Apple notarization credentials
- Live Gumroad product ids and listings
- Production update-manifest hosting URL

Until those exist, treat release status as **implementation complete, release authorization pending**.

## Tests (this machine)

Passed: engine, processor, recovery, marker_edits, recording_state, features, library, images.

Pre-existing failures unrelated to this pass: media (AAC unavailable for source format), music_automation_double (Simulated Music export failed), clipboard (Native bitmap missing).

Unsigned installer path after `./scripts/release.sh unsigned 0.5.0`: `build/release/SketchTape-0.5.0-macOS.pkg` (labeled not for public distribution).

## Feature identifiers registered

recording, playback, markers, markerEditing, libraryBrowser, librarySearch, metadata, images, audioExport, wavPackArchive, aacExport, musicPlaylistExport, storageProtection

Central config: `src/Features.h`  
Feature manager: `sketch::FeatureManager` in `src/Features.h`  
License manager: `src/License.h` / `src/License.cpp`  
Development override: `SKETCHTAPE_DEVELOPMENT` + Settings edition combo  
Operations gated today: audio export (`Feature::AudioExport`), storage sheet (`Feature::StorageProtection`)

## How to change Free → Pro for a feature

Edit the masks in `src/Features.h` (`kFreeFeatures` / `kProOnlyFeatures`). No other call sites need to change if they already use `hasFeature(...)`.
