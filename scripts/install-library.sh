#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
src="${1:-build/SketchTape Library.app}"
dest_dir="${2:-$HOME/Applications}"
dest="$dest_dir/SketchTape Library.app"
legacy="$dest_dir/Sketch Tape Library.app"
[[ -d "$src" ]] || { echo "Missing $src" >&2; exit 1; }
mkdir -p "$dest_dir"
if [[ -e "$dest" ]]; then
  echo "Refuse to overwrite existing $dest" >&2
  exit 1
fi
ditto "$src" "$dest"
codesign --force --sign - --timestamp=none "$dest"
if [[ -e "$legacy" ]]; then
  echo "A legacy Sketch Tape Library.app is still at $legacy. Open SketchTape Library.app once to register sketchtape-library://."
fi
echo "Installed $dest. Open it once to register sketchtape-library://."
