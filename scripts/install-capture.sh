#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
src="${1:-build/Sketch Tape Capture.app}"
dir="$HOME/Applications"
dest="$dir/Sketch Tape Capture.app"
id=local.sketchaudio.sketchtape.capture
codesign --verify --strict "$src"
[[ "$(/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' "$src/Contents/Info.plist")" == "$id" ]]
if [[ -e "$dest" ]]; then
    [[ "$(/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' "$dest/Contents/Info.plist")" == "$id" ]] ||
        { echo "Another app occupies $dest" >&2; exit 1; }
fi
if pgrep -f '/Sketch Tape Capture\.app/Contents/MacOS/SketchTapeCapture' >/dev/null; then
    echo "Finish capture and let the Sketch Tape Capture helper exit before installing an update." >&2
    exit 1
fi
mkdir -p "$dir"
python3 - "$src" "$dest" <<'INSTALL'
import ctypes
import os
from pathlib import Path
import subprocess
import sys
import tempfile

source, destination = map(Path, sys.argv[1:])
with tempfile.TemporaryDirectory(prefix=".sketch-tape-capture-", dir=destination.parent) as staging:
    staged = Path(staging) / destination.name
    subprocess.run(["ditto", source, staged], check=True)
    subprocess.run(["codesign", "--verify", "--strict", staged], check=True)
    if destination.exists():
        libc = ctypes.CDLL(None, use_errno=True)
        if libc.renamex_np(os.fsencode(staged), os.fsencode(destination), 0x2):
            code = ctypes.get_errno()
            raise OSError(code, os.strerror(code))
    else:
        staged.rename(destination)
INSTALL
echo "Installed $dest"
