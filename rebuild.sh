#!/bin/bash
# Rebuild SketchTape and install the Audio Unit.
# Quit Logic before running this if a project is open.
set -euo pipefail
root="$(cd "$(dirname "$0")" && pwd)"
cd "$root"

tag=3.31.8
cmake="$root/deps/cmake-$tag-macos-universal/CMake.app/Contents/bin/cmake"
component="$root/build/Tape_artefacts/Release/AU/SketchTape.component"

if [[ ! -x "$cmake" || ! -d "$root/deps/JUCE" || ! -f "$root/build/CMakeCache.txt" ]]; then
  "$root/scripts/build.sh"
else
  export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
  export CC="$DEVELOPER_DIR/Toolchains/XcodeDefault.xctoolchain/usr/bin/clang"
  export CXX="${CC}++"
  jobs="$(sysctl -n hw.ncpu 2>/dev/null || echo 6)"
  "$cmake" --build "$root/build" --target Tape_AU --parallel "$jobs"
fi

"$root/scripts/install-local.sh" "$component"
echo "Installed $component"
echo "Quit and reopen Logic. Rescan SketchTape in Plug-in Manager if the insert still shows the previous version."
