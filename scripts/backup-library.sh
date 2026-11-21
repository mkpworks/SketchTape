#!/bin/bash
set -euo pipefail
DATE=$(date +%Y%m%d-%H%M%S)
ROOT="${SKETCHTAPE_LIBRARY_ROOT:-$HOME/Music/Sketch Tape}"
SUPPORT="${HOME}/Library/Application Support/Sketch Tape"
DEST="${SKETCHTAPE_BACKUP_DEST:-$HOME/Music/SketchTape-backups}/${DATE}"
mkdir -p "$DEST"
echo "Backing up to $DEST"
if [ -d "$ROOT" ]; then
  ditto "$ROOT" "$DEST/recordings"
  echo "Recordings: $ROOT"
else
  echo "No recordings root at $ROOT"
fi
if [ -d "$SUPPORT" ]; then
  ditto "$SUPPORT" "$DEST/application-support"
  echo "Application Support: $SUPPORT"
else
  echo "No Application Support at $SUPPORT"
fi
echo "Done. Quit Logic and SketchTape Library before restoring."
