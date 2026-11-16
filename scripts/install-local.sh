#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
src="${1:-build/Tape_artefacts/Release/AU/SketchTape.component}"
dir="$HOME/Library/Audio/Plug-Ins/Components"
dest="$dir/SketchTape.component"
legacy="$dir/Sketch Tape.component"
if [[ -e "$dest" ]]; then
  id=$(/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' "$dest/Contents/Info.plist")
  [[ "$id" == local.sketchaudio.sketchtape ]] || { echo "Another component occupies $dest" >&2; exit 1; }
fi
codesign --verify --strict "$src"
mkdir -p "$dir"
# Stage and swap complete bundles so a running host keeps its loaded executable.
python3 - "$src" "$dest" <<'INSTALL'
import ctypes
import os
from pathlib import Path
import subprocess
import sys
import tempfile

source, destination = map(Path, sys.argv[1:])
with tempfile.TemporaryDirectory(prefix=".sketchtape-", dir=destination.parent) as stage:
    staged = Path(stage) / destination.name
    subprocess.run(["ditto", source, staged], check=True)
    os.utime(staged, None)  # Distinguish this build from the cached AU bundle.
    subprocess.run(["codesign", "--verify", "--strict", staged], check=True)
    if destination.exists():
        libc = ctypes.CDLL(None, use_errno=True)
        if libc.renamex_np(os.fsencode(staged), os.fsencode(destination), 0x2):
            code = ctypes.get_errno()
            raise OSError(code, os.strerror(code))
    else:
        staged.rename(destination)
INSTALL
codesign --verify --strict "$dest"
if [[ -e "$legacy" ]]; then
  legacy_id=$(/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' "$legacy/Contents/Info.plist" 2>/dev/null || true)
  if [[ "$legacy_id" == local.sketchaudio.sketchtape ]]; then
    rm -rf "$legacy"
    echo "Removed legacy Sketch Tape.component so Logic lists SketchTape once."
  fi
fi
