# Image attachments

The existing AppKit/WebKit Library now stores local images alongside project notes and links them to projects, recordings, existing markers and Ideas. The audio engine, companion video code and audio formats are unchanged by this feature.

## Using images

Select a project in the sidebar (no recording is required), a recording, or an Images button beside a marker/Idea. Paste with Command-V or Paste Image, drop files on the attachment area, or use Add Image. Multiple file imports report individual failures without discarding successful imports. Text-only clipboard content continues to paste as text. PNG, JPEG, TIFF and native-supported HEIC/HEIF are decoded with ImageIO.

A successful single-image import opens the viewer with the caption focused. Titles, captions, notes and comma-separated tags autosave, with revision checks against concurrent changes. Project descriptions also autosave. Images search includes titles, captions, notes, tags, source application and associated project names; select Images in the sidebar to search across the library. Refresh/rebuild updates project-name search terms after project renaming.

The viewer offers fit, actual pixel size (Retina-aware), zoom, drag-to-pan, previous/next, open original, reveal, and copy image. Add association links the same asset without another physical copy. Remove association only removes that link, including the final link; unreferenced originals remain visible in All library images. Move Image to Trash explicitly removes all links and moves the complete image folder to macOS Trash.

## Native capture and Logic

Capture Screenshot uses `SCScreenshotManager` on macOS 14+. The source picker lists visible windows, displays and display regions, excluding the Library process from display capture. Region selection supports Escape. Configuration follows the existing companion still capture: native point-to-pixel scale, no audio or cursor. Only one frame is requested. macOS 13 continues to support paste, drag/drop and file import.

Screen Recording permission is requested only when Capture Screenshot is invoked. Capture permissions opens System Settings; denied permission leaves other import methods available. The companion is not needed. The companion's capture code remains coupled to its session/timing service; the Library reuses its still-capture configuration in a small independent service rather than importing the companion's video/session lifecycle.

The plugin's recordings panel has an Images button, and marker menus offer Add Screenshot / View Images. These launch the Library with the selected recording or marker context; if no recording is selected, the current logical project is used. The Library can register a previously unused project from that explicit launch. Choose Capture Screenshot in the Library. Launching the URL alone never captures the screen. Open the built Library app once to register the URL scheme. These actions execute on the editor/message thread, never the audio callback.

Marker links retain the exact stored marker frame and its provenance; Idea links retain their start frame. The viewer can distinguish pending marker/Idea frames from committed audio. Legacy companion capture mappings are retained. New Library screenshots attached only to a recording have no inferred audio frame: a separate process cannot reliably infer the current tape position. `capturedAt` for the new capture service is the wall-clock completion time of the still capture, not a sample-accurate audio clock mapping. No musical position is fabricated.

## Files and catalog

| Owner | Portable image folder |
| --- | --- |
| Project | `LibraryMetadata/Projects/<project UUID>/Images/<image UUID>/` |
| Recording, marker or Idea at import | `<tape>/Media/Attachments-v1/<image UUID>/` |

An image folder contains unchanged `original.<extension>`, `image-v1.json`, 192px `thumb-small.jpg` and 512px `thumb.jpg`. The full-resolution oriented `display.png` is generated on demand. Thumbnails/display files are disposable. Optional EXIF removal explicitly stores an oriented full-resolution PNG instead of preserving the imported bytes. ImageIO decodes the first image/page of multi-image formats for previews; the original file remains intact unless metadata stripping is selected.

JSON version 1 is authoritative: UUID, revision, original and stored filenames, dimensions, MIME, bytes, SHA-256, source, dates, optional capture context, editable text/tags and explicit link records. Paths in SQLite are relative to the library root. Stable marker identifiers are scoped by recording UUID, including older decimal marker IDs.

The existing SQLite catalog migrates additively from user_version 1 to 2: `images`, `image_links`, `image_tags`, `image_search` (FTS5), and an association lookup index. Additional descriptive fields live in each image row's versioned JSON, avoiding image BLOB storage. Foreign keys remove links/tags when an image row is deleted. Already-migrated readers do not run schema write transactions. The catalog remains rebuildable; it is not the sole copy of annotations.

Imports enforce 100 MiB, 40 megapixels and 16,384 pixels per edge; verify native decoding; reserve estimated decoding space plus 512 MiB; stage under a hidden directory; fsync files and directories; atomically publish the complete folder; then update SQLite and UI. Identical content is imported as a new UUID rather than silently discarded. Image mutations use a library image lock and revision checks; tape-owned operations hold the existing tape directory lease. Contention produces a retryable error rather than overwriting changes. A single image worker serializes decoding and thumbnail requests, keeping encoding off the UI/audio threads.

## Migration, portability and recovery

Refresh/rebuild discovers durable attachment JSON. It additively imports existing companion `Media/<UUID>.json` entries with kind `snapshot`, keeping the original UUID and copying the image into the attachment folder. Old sidecars and originals are untouched; video assets are ignored. Existing resolved clock-map frames remain identified as legacy capture timing; unresolved timestamps remain unresolved. Deleting an imported legacy image records its UUID in root `image-tombstones-v1.json` before Trash, preventing the old sidecar from recreating it. Restore the trashed attachment folder to its original location and refresh to recover it; the tombstone suppresses legacy reimport, not an explicitly restored attachment folder.

Interrupted unpublished staging folders are ignored. If publication succeeded but catalog update failed, rebuild recovers the complete folder. Missing thumbnails regenerate lazily. A missing original stays visibly missing; Restore missing original accepts only a user-selected file whose SHA-256 matches. If metadata or the entire owning folder is missing, restore the whole folder and refresh; cached catalog metadata remains readable but editing is disabled. A rebuild from an entirely new catalog cannot recover annotations whose JSON has also been lost.

Copying the whole library preserves project and tape images, notes, links and legacy deletion tombstones. Copying only a tape preserves its tape-owned images; project-owned originals remain with the project folder. Copy the referenced project metadata and registry too when those originals are needed. There is no automatic asset promotion when an owning recording is deleted: tape-owned assets go with the tape to Trash even if another project links to them, and surviving catalog entries show missing assets. Restore the tape to recover these shared assets. No automatic irreversible orphan cleanup is performed.

Duplicate UUID folders are reported as ambiguous during rebuild. Resolve duplicate copies before relying on their catalog location. Metadata paths and image retrieval are constrained to the library; symbolic-link image storage is rejected. Images are local only; no upload, OCR or AI analysis occurs.

## Bridge and source map

- `src/Library.mm`: additive schema migration, project descriptions/revisions, image dispatch and rebuild hook.
- `src/ImageAttachments.inc`: ImageIO validation, durable storage, links, search, repair, legacy import and cache generation.
- `library/Attachments.swift`: native pasteboard/file/drop imports, security-scoped picker handling, open/reveal/copy, image worker and UUID-based `sketch-image:` scheme.
- `library/Screenshot.swift`: one-shot source picker, Retina display/window/region capture and cancellation.
- `library/main.swift`: native handlers, image scheme registration, menu paste routing, context launch and save-before-switch.
- `library/Web/images.js`, `index.html`, `library.css`: notes/gallery/viewer/association/search UI. `library.js` integrates context switching and autosave flushing.
- `src/Editor.cpp`: compact Library launch actions for recording/project/marker images.
- `tests/Images.mm`, `tests/Clipboard.swift`, `CMakeLists.txt`: backend and native clipboard regression coverage and build integration.

The JS whitelist adds list/get/update/link/unlink/delete images and image storage statistics. Native methods add paste, picker import, capture, privacy settings, open/reveal/copy and original repair. JS never supplies source/destination filesystem paths: private `importImageFile`, `repairImageFile` and `imageFile` backend methods are reachable through trusted native code only. Custom scheme requests accept a UUID and fixed representation name. Existing main-frame/local-origin restrictions remain in place.

## Validation

`./scripts/build.sh` builds the AU and signed Library. Eleven CTest suites pass, including existing engine, long CAF, processor, recovery, marker, recording-state, Library, media and Music-double coverage plus images and clipboard. macOS codec/pasteboard services require running tests outside the restricted process sandbox. Clipboard tests use an isolated named pasteboard, never the general clipboard.

Image tests cover PNG/JPEG/TIFF and optional native HEIC, Unicode names, duplicates, original preservation, invalid/empty/oversized/overdimensioned files, path/patch rejection, captions/search, stale revisions, multiple/duplicate/final-unlink associations, marker frames, missing originals/metadata, exact-hash repair, lazy thumbnail generation, full-resolution output, lossless audio archive, tape relocation, catalog rebuild, full-library copy, legacy migration/tombstones, storage accounting, schema version and parallel catalog reads. Clipboard tests cover PNG, TIFF, file URLs, text-only, empty, multiple representations and unavailable bytes.

A logged-in AppKit/WebKit smoke test with a temporary library verified native file import, viewer rendering at 100% on a Retina display, caption/tag autosave, quit/reopen persistence and caption search. The user's original library selection was restored afterward.

Still requiring hands-on Logic/ScreenCaptureKit acceptance: permission granted/denied, window disappearing, display/region cancellation, multiple monitors and mixed scaling, capturing Logic/plugin windows while audio continues, and plugin launch from the installed AU. Unit tests do not establish those results. Native drag/drop and image Command-V routing are implemented and their pasteboard extraction is tested, but full end-to-end gestures remain in this manual checklist. Large-gallery memory/latency stress and VoiceOver navigation also need broader testing. Batch file imports are supported; bulk metadata edits across many images are not exposed yet.

## Manual acceptance in Logic

1. Build/install the updated AU using the existing installation instructions, and open `build/Sketch Tape Library.app` once. Use a disposable Logic project and test library.
2. Select/create “My Banana” in Sketch Tape. With no active tape, open Images and confirm the project context is usable.
3. Take a screenshot to the clipboard, focus project notes, press Command-V, caption it “Great synth bass settings”, and tag it `synth`. Check that text-only Command-V still enters text.
4. Import several Finder files by drop and Add Image; include one invalid file and confirm successful images remain.
5. Link the first image to Take 07 and an existing marker at 02:34. Verify the exact stored frame, then an Idea association. Remove one link and confirm the others remain.
6. Quit/reopen Library and Logic. Search all Images for `synth bass settings`, inspect the original at 100%, fit, zoom and pan, and test copy/open/reveal.
7. From a plugin marker menu open Add Screenshot / View Images. Capture a chosen plugin window, a full display and a region. Try Escape/cancel and denied permission; no asset should appear on cancellation.
8. Continue recording during a capture. Verify audio continuity and committed-frame behavior; record-only screenshots should not invent a frame.
9. Archive the tape using supported formats, rename/move it within the selected library, refresh and verify associations. Copy the full library and rebuild. Trash/restore only disposable fixtures to test ownership and legacy tombstone behavior.
