#!/usr/bin/env python3
"""Write a two-bar 48 kHz/120 BPM reference with known impulse positions."""
from pathlib import Path
import struct
import wave

path = Path(__file__).resolve().parents[1] / "build" / "alignment-120bpm.wav"
path.parent.mkdir(exist_ok=True)
samples = bytearray(192000 * 2)
for frame, value in [(12000, 8192), (60000, -8192), (132000, 4096), (180000, -4096)]:
    struct.pack_into("<h", samples, 2 * frame, value)
with wave.open(str(path), "wb") as out:
    out.setparams((1, 2, 48000, 192000, "NONE", "not compressed"))
    out.writeframes(samples)
print(path)
