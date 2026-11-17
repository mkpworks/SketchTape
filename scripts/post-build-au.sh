#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
component="${1:?Pass the compiled AU component bundle path}"

# Workspace web assets are copied by CMake before this script runs. Re-copy if missing.
web_src="$(pwd)/library/Web"
web_dst="$component/Contents/Resources/Web"
if [[ -d "$web_src" ]]; then
  mkdir -p "$component/Contents/Resources"
  rm -rf "$web_dst"
  cp -R "$web_src" "$web_dst"
fi

# Hosts that read the AU Info.plist need the screen-capture usage string.
/usr/libexec/PlistBuddy -c 'Add :NSScreenCaptureUsageDescription string SketchTape records a selected screen area alongside the audio take.' \
  "$component/Contents/Info.plist" 2>/dev/null ||
/usr/libexec/PlistBuddy -c 'Set :NSScreenCaptureUsageDescription SketchTape records a selected screen area alongside the audio take.' \
  "$component/Contents/Info.plist"

# Sign the finished bundle before the installer verifies and atomically swaps it.
codesign --force --sign - --timestamp=none "$component"
./scripts/install-local.sh "$component"

# Keep AudioUnitCache/Logs and remove only the generated registration caches.
rm -f "$HOME/Library/Caches/AudioUnitCache/com.apple.audiounits.cache" \
      "$HOME/Library/Caches/AudioUnitCache/com.apple.audiounits.sandboxed.cache"
killall -9 AUHostingService AudioComponentRegistrar || true
