#!/usr/bin/env python3
"""Recreate the peak pyramid of a finalized Sketch Tape recording."""
import argparse
import array
from contextlib import ExitStack
import json
from pathlib import Path
import struct
import tempfile


def rebuild(folder):
    meta = json.loads((folder / "recording.json").read_text())
    if not meta["final"]:
        raise ValueError("An active or interrupted recording must be opened from its checkpoint")
    channels = meta["channels"]
    if channels not in (1, 2):
        raise ValueError("Unsupported channel count")
    with tempfile.TemporaryDirectory(dir=folder) as stage, ExitStack() as files:
        levels, previous = [], []
        audio = files.enter_context((folder / "audio.caf").open("rb"))
        audio.seek(68)
        for _ in range(meta["frames"] // 256):
            block = array.array("f")
            block.fromfile(audio, 256 * channels)
            peak = min(0.0, min(block)), max(0.0, max(block))
            level = 0
            while True:
                if level == len(levels):
                    levels.append(files.enter_context((Path(stage) / f"waveform.{level}").open("wb")))
                    previous.append(None)
                levels[level].write(struct.pack("<ff", *peak))
                if previous[level] is None:
                    previous[level] = peak
                    break
                low, high = previous[level]
                peak = min(low, peak[0]), max(high, peak[1])
                previous[level] = None
                level += 1
        for output in levels:
            output.flush()
            src = Path(output.name)
            src.replace(folder / src.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    rebuild(parser.parse_args().folder)
