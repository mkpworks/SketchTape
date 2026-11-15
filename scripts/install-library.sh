#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source_app="$PWD/build/Sketch Tape Library.app"
destination="${1:-$HOME/Applications}/Sketch Tape Library.app"
[[ -d "$source_app" ]] || { echo 'Build first with ./scripts/build.sh' >&2; exit 1; }
if [[ -e "$destination" ]]; then
  echo "Destination already exists: $destination. Quit Library and move the previous app aside before installing." >&2
  exit 1
fi
mkdir -p "$(dirname "$destination")"
/usr/bin/ditto "$source_app" "$destination"
/usr/bin/codesign --verify --deep --strict "$destination"
echo "Installed $destination. Open it once to register the Open Library URL."
