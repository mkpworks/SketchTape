#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
component="${1:?Pass the compiled AU component bundle path}"

# Sign the finished bundle before the installer verifies and atomically swaps it.
codesign --force --sign - --timestamp=none "$component"
./scripts/install-local.sh "$component"

# Keep AudioUnitCache/Logs and remove only the generated registration caches.
rm -f "$HOME/Library/Caches/AudioUnitCache/com.apple.audiounits.cache" \
      "$HOME/Library/Caches/AudioUnitCache/com.apple.audiounits.sandboxed.cache"
killall -9 AUHostingService AudioComponentRegistrar || true
