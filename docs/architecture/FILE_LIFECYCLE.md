# File lifecycle

## Capture (AU / standalone)

1. Audio callback writes only to the preallocated recorder ring.
2. Worker writes float32 LPCM into a tape folder (`audio.caf`) with checkpoints.
3. On stop: flush, finalize `recording.json`, release `active-v1.lock`.
4. Register the asset in the catalog (agent `registerAsset` / library `enrollRecording` / `refresh`).
5. Publish `local_change_log` event after commit so AU and desktop subscribers refresh.

## Registration spool

AU and standalone paths call `sketch::agent::registerFinalizedRecording` after `Recorder::stop()` / `finish()` (never from `processBlock`):

1. Finalize audio on disk (never block or drop the take).
2. Try the Mac library agent (`registerAsset`) for live `change_sequence` publication.
3. If the agent is unavailable, write `~/Library/Application Support/Sketch Tape/LibraryAgent-v1/registration-spool/<assetId>.json` (idempotent by recording UUID).
4. Best-effort local `enrollRecording` so the take is searchable before the agent returns.
5. On agent start / accept loop, drain spool idempotently and acknowledge files.

## Sources (Phase 5)

Referenced folders keep originals in place. Offline volumes mark `asset_locations.available=0` without deleting catalog rows or annotations.

## Preview / drag temps

Rendered selection WAVs live under the tape `Exports/` or a short-lived agent temp directory. Do not delete while a drop target may still import. Cache cleanup never removes masters.

## Deletion

Distinguish remove-from-device, remove-source-index, and delete-managed-everywhere. The last requires explicit confirmation. Tombstones prevent resurrection after sync (Phase 8).
