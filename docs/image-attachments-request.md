Since the Sketch Tape Library is now built, I would treat this as a new, self-contained image attachment subsystem, not a redesign of the library.

The first priority should be making screenshots exceptionally easy to add to project notes. The next would be associating them with recordings, markers, and Ideas.

Your earlier technical handoff also described an existing screenshot capture implementation. The coding model should inspect it and reuse the still-image functionality where appropriate, without resuming video development.

Below is a complete implementation plan you can hand to your coding model.

# Sketch Tape — Image Attachments and Screenshot Management

## Implementation Plan for the Existing Audio Library

**Project:** Sketch Tape\
**Feature:** Project and Recording Image Attachments\
**Platform:** macOS / Logic Pro / JUCE / Swift / WebKit\
**Priority:** High\
**Scope:** Extend the existing library. Do not rebuild it.

---

# 1. Assignment

Extend the existing Sketch Tape application to support screenshots and other image attachments.

The user must be able to attach visual information to musical projects, recordings, markers, and Ideas.

The primary use case is preserving visual references while working in Logic Pro.

Examples include:

- Synthesizer settings.
- Guitar amplifier plugin settings.
- Equalizer and compressor configurations.
- Logic mixer layouts.
- Arrangement screenshots.
- Instrument settings.
- Reference photographs.
- Images illustrating production techniques.
- Screenshots accompanying written project notes.

Images should be stored permanently with their metadata, indexed in the existing Sketch Tape library, and available from the plugin and standalone Library application.

## Important instructions

**The Sketch Tape Library has already been implemented.**

Before writing code:

1. Inspect the current repository.
2. Identify the implemented Library application's architecture.
3. Identify its current database and migration system.
4. Locate the existing project, recording, marker, and Idea models.
5. Inspect the current WebKit/JavaScript native bridge, if present.
6. Locate the existing screenshot capture functionality.
7. Review the project's current tests and build procedures.

Do not assume the earlier technical handoff exactly represents the current codebase. It predates the newly completed Library.

Extend the actual implementation using additive changes.

Do not introduce a parallel database or replace an existing working application framework.

Do not implement new video recording functionality.

---

# 2. Primary User Experience

Image attachment should be as simple as adding an image to a note-taking application.

There must be three ways to add an image:

### Method A — Paste from clipboard

This is the highest-priority workflow.

The user:

1. Takes a screenshot using macOS.
2. Opens a project, recording, or marker in Sketch Tape Library.
3. Places the cursor in a note or selects an image attachment area.
4. Presses Command+V.
5. The screenshot appears as an attachment.

The user can immediately type a caption or note.

Support standard macOS clipboard images.

Also support a pasted image file when the clipboard contains a file URL rather than decoded image data.

Do not require the user to save the screenshot to the desktop first.

### Method B — Drag and drop

The user can drag an image from:

- Finder.
- Desktop.
- Another supported macOS application.
- A file selection window.

Dropping the image into the appropriate project or recording area should import it as an attachment.

Display a clear drop target.

Show a preview before or immediately after attachment.

Accept common formats including PNG and JPEG. Support HEIC and TIFF where practical using native macOS image decoding.

### Method C — Capture Screenshot

Provide a camera button:

**Capture Screenshot**

The user can select:

- An application window.
- A screen.
- A rectangular region.

The screenshot should automatically become an attachment to the currently selected project, recording, or marker.

Use native macOS screenshot APIs.

Support cancellation without changing any metadata.

Do not start continuous screen recording or video recording.

---

# 3. Image Association Model

Images must be attachable at different levels of the Sketch Tape hierarchy.

## 3.1 Project images

Project images are the primary use case.

Each project should have an image gallery.

Examples:

Project: `My Banana`

Images:

- Main synthesizer settings.
- Arrangement reference.
- Guitar amp settings.
- Mixer routing.
- EQ settings for lead guitar.

These images belong to the project and should remain accessible regardless of which recording is selected.

Project screenshots must work even when no tape is actively recording.

## 3.2 Recording images

Individual recordings may have their own images.

Example:

Recording: `My Banana — Take 07`

Images:

- Guitar amplifier configuration.
- Reverb settings.
- Recording setup.

These should remain linked to the recording UUID, not its physical audio filename.

The association must survive audio compression, file relocation, and changes to the recording's title.

## 3.3 Marker images

Allow an image to be attached to an existing marker.

Example:

Marker: `02:34 — Interesting guitar sound`

Image: Screenshot of the guitar amplifier's settings.

Clicking that marker should make its associated images available.

Use the marker's stable identity and the existing tape-frame timing model.

Do not invent a second marker system.

## 3.4 Idea images

The current implementation already supports Ideas and their associated metadata.

Allow images to be associated with Ideas where supported by the existing model.

An Idea may refer to a particular audio interval, while an image shows the settings used to produce it.

Preserve existing Idea range behavior.

## 3.5 Multiple associations

An image may be relevant to both a project and a particular recording.

Support multiple logical associations without necessarily duplicating the physical image.

For example:

- Image belongs to Project A.
- Image is also linked to Recording B.
- Image is additionally associated with Marker C.

Use explicit association records.

Removing one association must not accidentally delete an image still used elsewhere.

---

# 4. Project Notes Interface

Extend the existing Project Details or Project Notes interface.

Add an **Images** section.

Suggested layout:

### Project Notes

Project: My Banana

Description:

> Working on a funky guitar instrumental. Trying different amplifier and delay combinations.

### Images

A responsive thumbnail gallery showing attached images.

Each image displays:

- Thumbnail.
- Optional title.
- Creation date.
- Optional caption.
- Attachment count or related context where useful.

### Actions

- Capture Screenshot.
- Paste Image.
- Add Image.
- Open Image.
- Rename.
- Edit Caption.
- Add Tags.
- Remove Attachment.
- Reveal in Finder.

Do not require a separate dialog just to add a screenshot.

A pasted image should appear in the project immediately after successful storage.

## Notes and inline images

If the current Library has a rich-text or structured notes editor, support inserting references to attached images within notes where practical.

If the current editor is plain text, do not replace it with a complex rich-text framework solely to add images.

Instead, place a gallery adjacent to the notes and let users add captions.

The underlying attachment model should not depend on a particular notes editor.

---

# 5. Image Viewer

Provide a dedicated image preview.

Clicking an image thumbnail should open a larger view within the application.

The viewer should support:

- Fit to window.
- Actual size / 100%.
- Zoom in.
- Zoom out.
- Pan.
- Next and previous image.
- View title.
- View caption.
- View associations.
- Open original.
- Reveal in Finder.
- Copy image to clipboard.

Retain the full original image resolution.

This is particularly important for plugin screenshots containing small text, knob values, or numerical settings.

Do not use a permanently downscaled thumbnail as the only stored representation.

## Editing restrictions

Do not implement a full image editor.

Cropping, drawing, filters, markup tools, OCR, and image recognition are not required for the initial version.

The original image should remain unchanged.

---

# 6. Image Metadata

Each image should have its own persistent identifier.

Store at least:

| Field             | Purpose                                         |
| ----------------- | ----------------------------------------------- |
| Image UUID        | Permanent logical identity                      |
| Filename          | Current stored filename                         |
| Relative path     | Portable storage location                       |
| Original filename | Name before import                              |
| Source            | Screenshot, paste, file import                  |
| Created UTC       | Attachment creation timestamp                   |
| Updated UTC       | Last metadata change                            |
| Capture time      | When screenshot was actually captured, if known |
| Width             | Pixel width                                     |
| Height            | Pixel height                                    |
| Format            | PNG, JPEG, HEIC, etc.                           |
| File size         | Actual bytes                                    |
| Hash              | Integrity and optional duplicate detection      |
| Title             | User-editable                                   |
| Caption           | User-editable                                   |
| Notes             | Additional description                          |
| Tags              | Searchable classification                       |
| Thumbnail path    | Preview cache                                   |
| Capture source    | Application/window information when available   |

Do not assume window title, application identity, or image capture time can always be determined.

Unknown information must remain optional.

Do not invent missing values.

## Audio associations

For images linked to recordings, also support:

- Recording UUID.
- Marker UUID, if applicable.
- Idea UUID, if applicable.
- Tape frame, when appropriate.
- Timing association provenance.
- Optional associated musical position.

When a user attaches an image to an existing marker, use that marker's exact stored frame.

When a screenshot is taken during recording, reuse the existing timestamp and audio-frame mapping infrastructure where it is reliable.

Do not confuse accepted audio frames with committed audio frames.

If a screenshot references an uncommitted point, preserve the pending state until the recording is safely committed or the association can be resolved.

---

# 7. Database Changes

Use the existing Sketch Tape database.

Do not introduce another catalog or database server.

Create additive migrations based on the actual current schema.

Conceptually, add the following entities.

## `images`

Fields:

- `id`
- `relative_path`
- `original_filename`
- `mime_type`
- `width`
- `height`
- `size_bytes`
- `sha256`
- `thumbnail_path`
- `source_type`
- `captured_at`
- `created_at`
- `updated_at`
- `title`
- `caption`
- `notes`
- `source_application`
- `source_window_title`
- `metadata_version`

Use existing project conventions for timestamps, UUIDs, and soft deletion if those are already established.

## `image_links`

Fields:

- `id`
- `image_id`
- `target_type`
- `target_id`
- `tape_frame`
- `timing_provenance`
- `created_at`

Supported targets:

- Project.
- Recording.
- Marker.
- Idea.

Use validated target types and stable target identifiers.

Create appropriate indexes for retrieving images by association.

Avoid duplicate links unless duplicate associations are explicitly meaningful.

## Image tags

Reuse the existing tag system if it supports multiple entity types.

Otherwise add an image-tag association structure.

Avoid storing tags in a format that cannot be indexed or searched efficiently.

## Search

Extend the existing search index so it includes:

- Image title.
- Caption.
- Notes.
- Tags.
- Related project name.

The user should be able to search for "compressor" and find the project containing a screenshot captioned "Lead guitar compressor settings."

---

# 8. Physical Storage

Images should remain ordinary image files.

Do not store large image binaries directly in SQLite.

Preserve the existing portable storage philosophy.

## Existing screenshot implementation

The earlier Sketch Tape implementation already stored screenshot assets under tape-related media storage and maintained image sidecars.

Inspect the current implementation before creating a new storage convention.

Reuse compatible existing files and identifiers.

Do not break existing media readers.

## Recording-related images

Prefer storage within the recording's portable tape folder where consistent with the current design.

For example, a versioned image-attachment structure under its existing `Media/` directory.

The exact path must be selected after inspecting the current media sidecar contract.

Do not overwrite or reinterpret existing video or screenshot assets.

## Project-related images

Project-level images require a location independent of any one recording.

Use a portable project metadata directory within the library.

For example, conceptually:

`LibraryMetadata/Projects/{projectUUID}/Images/`

This is an illustrative path, not a mandatory migration target.

Inspect the current Library storage conventions and choose a compatible location.

Copying the entire library should preserve project-level images.

Copying a single tape should preserve its tape-owned images; references to separate project-owned images may require relinking or an explicit portable export.

Document these cases.

## File writing

Import operations must:

1. Validate the source image.
2. Check destination capacity.
3. Allocate an image UUID.
4. Write to a temporary file.
5. Verify that the file is readable.
6. Publish the original image.
7. Generate a thumbnail.
8. Write durable metadata.
9. Update the catalog.
10. Publish the new UI state.

Recover safely from interruptions.

Do not leave a visible database record pointing to a missing image without marking it as unresolved.

Provide an index-rebuild mechanism that can recover durable attachment metadata.

## Duplicate handling

Optionally use a SHA-256 hash to identify duplicate images.

Do not silently replace or discard an image merely because its pixel content or hash matches another image.

Offer reuse of an existing asset when safe.

---

# 9. Thumbnail Generation

Generate thumbnails asynchronously.

Suggested thumbnail sizes:

- Small: 160–200 pixels.
- Medium: 400–600 pixels.

Maintain aspect ratio.

Use native ImageIO or another already adopted macOS image facility.

Do not load dozens of full-resolution screenshots into the thumbnail gallery.

Cache thumbnails on disk.

Regenerate missing thumbnails automatically.

Keep thumbnails disposable and originals authoritative.

Image previews should load progressively where appropriate.

---

# 10. Native Screenshot Capture

There is already screenshot-related code in the prior Sketch Tape architecture.

Inspect:

- `companion/Sources.swift`
- Existing image capture code.
- Existing media sidecars.
- Existing screenshot request and timing mapping.
- Current standalone Library native services.

Reuse proven screenshot functionality where it can be separated cleanly from video recording.

## Capture technology

Use ScreenCaptureKit where supported.

For one-shot capture, investigate `SCScreenshotManager`.

Support:

- Window capture.
- Display capture.
- Region capture.

Use the actual SDK and deployment-target availability.

If the existing Library supports an older macOS version, handle unsupported APIs explicitly rather than using unavailable interfaces unconditionally.

## Important application behavior

The Library may be in the foreground when the user clicks Capture.

It must still be possible to select a Logic window or another application.

Do not accidentally capture only the Library window.

Use appropriate window selection or native region-selection UI.

Handle multiple monitors and Retina scaling.

## Permissions

Screen capture requires macOS authorization.

Request it only when the user invokes a feature needing it.

Clipboard paste and file import should not require Screen Recording authorization.

If capture permission is denied:

- Explain what permission is missing.
- Provide a route to the relevant macOS privacy settings.
- Continue supporting Paste and Add Image.

Do not require the existing video companion application to be installed merely to paste screenshots.

If the most maintainable solution is to reuse a screenshot-only service from the existing helper, make it independently usable without starting video capture sessions.

Avoid adding duplicate capture systems when a safe shared service is feasible.

---

# 11. Image Capture Inside Logic

Support image attachment from the plugin interface without interfering with audio capture.

A user should be able to:

1. Open a recording or marker in Sketch Tape.
2. Choose Add Screenshot.
3. Capture a relevant Logic or plugin window.
4. Associate the screenshot with that recording or marker.

The implementation may invoke the standalone Library or an existing lightweight capture helper.

Do not place heavyweight screenshot APIs, image encoding, or filesystem work in the audio callback.

Do not block Logic's audio processing.

If the Library is unavailable, the recorder must continue functioning normally.

Prefer opening the appropriate image attachment context in the standalone app rather than embedding a complex image gallery in the JUCE audio plugin.

The plugin's initial image interface can remain compact:

- Add Screenshot.
- View Images.
- Show attachment count.
- Open Library.

---

# 12. Clipboard Integration

Implement clipboard handling carefully.

The Library's web interface may not receive every macOS clipboard representation in the same way as a standard browser page.

Provide a native bridge when necessary.

Support:

- PNG image data.
- TIFF/bitmap image data.
- File URLs representing image files.
- Other supported formats through native decoding.

Handle Command+V from both:

- A focused note/attachment area.
- An explicit Paste Image action.

Avoid hijacking normal text pasting.

If the clipboard contains text but no image, paste it as text when appropriate.

If the clipboard contains both image and text representations, use predictable behavior and avoid duplicate attachments.

Provide clear feedback for unsupported content.

Do not repeatedly read the clipboard in the background.

---

# 13. JavaScript and Native Bridge

Extend the current Library bridge.

Suggested logical methods:

- `listImages(targetType, targetId)`
- `importImage(targetType, targetId, file)`
- `pasteImage(targetType, targetId)`
- `captureScreenshot(targetType, targetId, options)`
- `getImage(imageId)`
- `updateImageMetadata(imageId, changes)`
- `linkImage(imageId, targetType, targetId)`
- `unlinkImage(imageId, targetType, targetId)`
- `deleteImage(imageId)`
- `getImageThumbnail(imageId)`
- `revealImageInFinder(imageId)`

These are conceptual names.

Use the Library's established request/response conventions.

Avoid passing large image contents as repeated base64 JSON messages if native file references or controlled binary transfer are more efficient.

Validate all IDs and file paths on the native side.

Do not let arbitrary JavaScript requests read unrelated files.

---

# 14. Searching and Browsing Images

Provide an **Images** filter or view in the existing Library.

At minimum, users should be able to find images by:

- Project.
- Recording.
- Date.
- Caption.
- Tag.
- Related marker.
- Source application, when known.

The main recording browser may show a small image count or thumbnail indicator.

For example:

`Take 07 · 3 images`

Clicking it opens the recording's image gallery.

## Project image gallery

Show all images associated with a project.

Optionally include recording-level images from that project under a clearly distinguished filter.

Suggested filters:

- Project images only.
- Recording images.
- All related images.

Do not make users guess which recording contains an image they remember.

---

# 15. Image Storage Reporting

Images consume storage and must be reflected in the existing storage dashboard.

Add:

- Total image count.
- Total original-image storage.
- Thumbnail/cache storage.
- Images per project.
- Largest images.
- Missing images.

Include image files in total Sketch Tape library usage.

Distinguish image attachments from audio masters and exports.

Do not double-count a shared image simply because it has multiple logical associations.

Image cleanup must not interfere with audio storage.

---

# 16. Deletion and Reference Management

Deleting an image association is different from deleting the underlying image.

Provide:

**Remove from this Project**

and, when appropriate:

**Delete Image from Library**

Removing the link should not delete the physical image if another recording, marker, Idea, or project still references it.

If a user deletes an entire recording, follow the current tape deletion and Trash semantics.

Record-owned images should be included in the portable tape contents.

For images shared across multiple logical objects, explicitly define and test what happens when the original owning object is deleted.

Never leave a dangling association that silently appears valid.

Consider retaining unreferenced assets until explicit cleanup or moving them to macOS Trash.

Avoid automatic irreversible deletion.

---

# 17. Security and Privacy

Screenshots may contain private information.

Treat them as potentially sensitive.

Requirements:

- Do not upload images to a cloud service.
- Do not perform AI analysis automatically.
- Do not capture screenshots without a user action.
- Do not record the screen continuously.
- Do not capture unrelated application windows in the background.
- Do not collect window titles or application identifiers unnecessarily.
- Store images locally.
- Respect macOS permissions.
- Validate imported file types.
- Enforce reasonable size and pixel-dimension limits.
- Prevent directory traversal and unsafe file paths.
- Avoid loading malicious or excessively large images directly into the web interface.

Support optional removal of imported image metadata that may contain location or other private EXIF information.

Original visual fidelity should otherwise be preserved.

---

# 18. Testing Requirements

Extend the existing test suite.

## Image import tests

- PNG import.
- JPEG import.
- HEIC import where supported.
- Unsupported format.
- Corrupt file.
- Empty file.
- Very large file.
- Unicode filename.
- Duplicate filename.
- Duplicate image content.

## Clipboard tests

- Clipboard image.
- Clipboard file URL.
- Text-only clipboard.
- Empty clipboard.
- Multiple clipboard representations.
- Clipboard permission or access failure.

## Association tests

- Attach to project.
- Attach to recording.
- Attach to marker.
- Attach to Idea.
- One image with multiple associations.
- Remove one association.
- Remove all associations.
- Delete recording.
- Rename project.
- Relocate tape folder.
- Rebuild library index.

## Viewer tests

- Thumbnail generation.
- Thumbnail cache invalidation.
- Full-resolution preview.
- Zoom.
- Multi-monitor scaling.
- Image orientation.
- Missing original.
- Missing thumbnail.

## Screenshot tests

- Capture Logic window.
- Capture another plugin window.
- Capture full display.
- Capture region.
- Multiple displays.
- Retina resolution.
- Permission granted.
- Permission denied.
- Capture canceled.
- Target window disappears.
- Library not running.
- Audio recording continues during capture.

## Persistence tests

- Restart Library.
- Restart Logic.
- Migrate existing database.
- Rebuild catalog.
- Copy complete tape folder.
- Move library root.
- Recover interrupted import.
- Verify storage counts.

Use mocks or test doubles for screenshot services where practical.

Real ScreenCaptureKit behavior requires testing in a logged-in macOS session.

Do not claim such functionality was verified by unit tests alone.

---

# 19. Implementation Phases

## Phase 1 — Images in Project Notes

**Highest priority.**

Implement:

- Image metadata model.
- Database migrations.
- Durable image storage.
- Project image gallery.
- Clipboard paste.
- Drag-and-drop import.
- File picker import.
- Image thumbnails.
- Captions and titles.
- Full-resolution viewer.

Acceptance:

The user can paste a screenshot into a project, annotate it, close the Library, reopen it, and find the image unchanged.

This phase must work without Screen Recording permission.

## Phase 2 — Recording, Marker, and Idea Associations

Implement:

- Recording image gallery.
- Marker attachments.
- Idea attachments.
- Multiple associations.
- Portable storage.
- Existing screenshot migration/indexing where needed.
- Stable UUID references.

Acceptance:

A screenshot associated with Take 07 remains associated after the audio is losslessly archived or replaced by a lossy archive.

## Phase 3 — Native Screenshot Capture

Implement:

- Capture Screenshot action.
- Window selection.
- Region selection.
- Display selection.
- Permission handling.
- Native-to-Library import.
- Optional plugin launch integration.

Acceptance:

The user can capture a Logic plugin window and attach the screenshot to the intended Sketch Tape project without saving an intermediate file manually.

## Phase 4 — Search and Advanced Management

Implement:

- Searchable captions.
- Image tags.
- Images search/filter.
- Storage reporting.
- Multiple-image operations.
- Association management.
- Missing-attachment repair.
- Index rebuilding.

Acceptance:

The user can search for "compressor settings" and retrieve the corresponding screenshot, project, and recording association.

## Phase 5 — Hardening

Complete:

- Performance testing.
- File-format validation.
- Large-image handling.
- Lock/concurrency tests.
- Migration tests.
- Portability tests.
- Error handling.
- Accessibility review.
- Documentation.

---

# 20. Out of Scope

Do not implement the following during this work:

- Video recording.
- Screen video capture.
- OCR.
- AI screenshot interpretation.
- Automatic plugin preset extraction.
- Automatic restoration of plugin settings.
- Image editing.
- Drawing or annotation directly onto screenshots.
- Cloud synchronization.
- Public image sharing.
- Image generation.
- A replacement notes editor unless required by the existing application architecture.

These are possible future enhancements, not part of this assignment.

---

# 21. Final Acceptance Scenario

The application should support this complete workflow:

1. Open Logic Pro.
2. Open a project named `My Banana`.
3. Work on a synthesizer sound.
4. Take a screenshot of the synthesizer settings.
5. Open the Sketch Tape Library.
6. Select `My Banana`.
7. Press Command+V.
8. See the screenshot attached immediately.
9. Add the caption: `Great synth bass settings`.
10. Add the tag `synth`.
11. Select Recording `Take 07`.
12. Associate the same image with that recording.
13. Link it to a marker at `02:34`.
14. Close the Library.
15. Continue recording normally.
16. Reopen the Library later.
17. Search for `synth bass settings`.
18. Find the image and its project/recording associations.
19. Open the full-resolution screenshot and inspect the original settings.

All image data and associations must remain intact.

The user should not need to understand image filenames, SQLite records, media sidecars, or filesystem layout to accomplish this.

---

# 22. Deliverables

Implement the feature in the existing repository.

At completion, report:

- New and changed source files.
- Database migrations.
- Image storage conventions.
- Native bridge changes.
- New Library interface elements.
- Any changes to the JUCE plugin.
- Screenshot permission requirements.
- Test results.
- Migration and recovery behavior.
- Remaining limitations.
- Manual steps for testing in Logic.

Preserve the current audio capture, playback, marker, compression, export, and Music integration features.

Do not rewrite established working functionality.

## Final design principle

**Sketch Tape should remember not only what the musician recorded, but also the visual context that made the recording useful.**

A screenshot of plugin settings can be as valuable as a musical marker.

Make attaching that information effortless, preserve it permanently, and make it searchable alongside the audio.

## My recommended order

I'd have the coding model implement Phase 1 and Phase 2 together, then tackle native screenshot capture separately. This gets you the most useful workflow immediately—paste a screenshot, add notes, and associate it with a project or recording—without introducing new macOS permissions.

For the capture phase, Apple's `SCScreenshotManager` provides single-frame screenshot functionality, and WebKit has a native JavaScript messaging bridge suitable for the standalone Library.&#x20;

[image](https://www.google.com/s2/favicons?domain=https://developer.apple.com\&sz=32)

Apple Developer Documentation+1



One additional design choice I'd preserve: the image gallery belongs primarily in the standalone Library, with a lightweight attachment button in the Logic plugin. That keeps Sketch Tape's main recording interface focused on audio while still making screenshots available directly from the musical workflow.