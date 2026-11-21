# Backup procedure before catalog migrations

## When required

Before the first migration that rewrites a production catalog (`PRAGMA user_version` bump that changes tables), and before any bulk import that could touch every tape.

## Steps

```sh
DATE=$(date +%Y%m%d-%H%M%S)
ROOT="${HOME}/Music/Sketch Tape"
SUPPORT="${HOME}/Library/Application Support/Sketch Tape"
DEST="${HOME}/Music/SketchTape-backups/${DATE}"

# 1. Quit Logic Pro and SketchTape Library.
mkdir -p "$DEST"
# 2. Copy recordings (masters).
if [ -d "$ROOT" ]; then
  ditto "$ROOT" "$DEST/recordings"
fi
# 3. Copy Application Support (catalogs, license, helper state).
if [ -d "$SUPPORT" ]; then
  ditto "$SUPPORT" "$DEST/application-support"
fi
# 4. Spot-check: open one tape folder; confirm audio.caf or media-v1.json exists.
find "$DEST/recordings" -name recording.json | head
```

Optional helper: `scripts/backup-library.sh` (same steps).

## Restore

1. Quit apps.
2. Move aside the current root/support directories.
3. `ditto` from the backup.
4. Relaunch Library and confirm search; open a tape in the AU.

## What backup does not cover

iCloud CloudKit records (Phase 8+), external referenced sources that live outside the managed root, or temporary drag export files.
