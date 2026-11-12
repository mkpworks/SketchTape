#!/bin/bash
set -euo pipefail

# This interrupts all Audio Units using these hosting processes.
# Save the Logic project and stop recording/playback before running it.
/usr/bin/killall -9 AUHostingService AudioComponentRegistrar || true
