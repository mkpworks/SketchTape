#!/usr/bin/env python3
"""Optional capture-agent IPC and real AVFoundation export test; needs ffmpeg/ffprobe."""
import array
import json
import math
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import uuid

APP = pathlib.Path(sys.argv[1]).resolve()
FFMPEG = shutil.which("ffmpeg")
FFPROBE = shutil.which("ffprobe")
if not FFMPEG or not FFPROBE:
    sys.exit("Install ffmpeg (including ffprobe) to run the optional capture export fixture.")


def write_json(path, obj):
    temp = path.with_suffix(".tmp")
    temp.write_text(json.dumps(obj))
    temp.replace(path)


def wait_for(check, agent, timeout=35):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        if agent.poll() is not None:
            raise RuntimeError(f"Capture app exited ({agent.returncode})")
        try:
            if result := check():
                return result
        except (FileNotFoundError, json.JSONDecodeError):
            pass
        time.sleep(.1)
    raise RuntimeError("Timed out waiting for capture app")


def fixture(tape, heartbeat):
    rate = 48000
    media = tape / "Media"
    media.mkdir(parents=True)
    session = str(uuid.uuid4())
    write_json(tape / "recording.json", {
        "version": 1, "recording": session, "rate": rate, "channels": 1,
        "frames": 6 * rate, "final": True, "clockBoot": heartbeat["boot"],
    })
    base = heartbeat["hostTime"] - 10
    # Six seconds of audio, with a one-second hole in wall time after audio second 3.
    (tape / "clock.map").write_text("".join(
        f"{i * rate} {round((base + i + (i >= 3)) * 1e9)} 1 {int(i in (0, 3))} "
        f"{round((base + i + (i > 3)) * 1e9)}\n" for i in range(6)
    ))
    samples = array.array("f", (math.sin(i * 2 * math.pi * 440 / rate) * .7 if rate * 2 <= i < rate * 2.25 else 0
                                for i in range(6 * rate)))
    with (tape / "audio.caf").open("wb") as f:
        f.write(b"caff\0\1\0\0desc" + struct.pack(">Qd4sIIIII", 32, rate, b"lpcm", 3, 4, 1, 1, 32)
                + b"data" + struct.pack(">QI", (1 << 64) - 1, 0))
        samples.tofile(f)
    for kind, begin, duration, color in [("screen", 1.0, 5, "red"), ("camera", 1.5, 3, "blue")]:
        ident = str(uuid.uuid4())
        filename = ident + ".mov"
        generator = f"color={color}:size=640x360:rate=30:duration={duration}"
        # The screen flashes green exactly at audio second 2 / source second 1.
        args = ["-vf", "drawbox=x=0:y=0:w=iw:h=ih:color=lime:t=fill:enable='between(t,1,1.22)',drawbox=x=0:y=0:w=iw:h=ih:color=white:t=fill:enable='between(t,3,3.22)'"] if kind == "screen" else []
        subprocess.run([FFMPEG, "-v", "error", "-f", "lavfi", "-i", generator, *args,
                        "-an", "-c:v", "libx264", "-pix_fmt", "yuv420p", str(media / filename)], check=True)
        last = duration - 1 / 30
        write_json(media / (ident + ".json"), {
            "version": 1, "id": ident, "session": session, "boot": heartbeat["boot"], "kind": kind,
            "file": filename, "firstHost": base + begin, "lastHost": base + begin + last, "mediaLast": last,
        })
    return session


def probe(export, layout):
    streams = json.loads(subprocess.check_output([FFPROBE, "-v", "error", "-show_streams", "-of", "json", export]))["streams"]
    audio = next(x for x in streams if x["codec_type"] == "audio")
    video = next(x for x in streams if x["codec_type"] == "video")
    assert abs(float(audio["duration"]) - 4) < .05 and abs(float(video["duration"]) - 4) < .05
    pcm = subprocess.check_output([FFMPEG, "-v", "error", "-i", export, "-vn", "-ar", "48000",
                                   "-ac", "1", "-f", "f32le", "-"])
    samples = array.array("f", pcm)
    onset = next(i for i, sample in enumerate(samples) if abs(sample) > .1) / 48000
    assert abs(onset - 1.5) < .02, f"Audio onset shifted to {onset:.4f} s"

    def pixels(at, x, y):
        frame = subprocess.check_output([FFMPEG, "-v", "error", "-ss", str(at), "-i", export, "-an", "-frames:v", "1",
                                         "-vf", f"crop=2:2:{x}:{y}", "-pix_fmt", "rgb24", "-f", "rawvideo", "-"])
        return frame[:3]

    assert max(pixels(.2, 300, 540)) < 30, "Missing lead-in must be black"
    red, green, blue = pixels(1.6, 300, 540)
    assert green > 150 and max(red, blue) < 60, f"Flash is missing at the expected time: {(red, green, blue)}"
    red, green, blue = pixels(1.6, 1620 if layout == "pip" else 1400, 880 if layout == "pip" else 540)
    assert blue > 140 and max(red, green) < 65, f"Camera layer missing in {layout}: {(red, green, blue)}"
    assert min(pixels(2.6, 300, 540)) > 170, "Video did not cut over the uncaptured audio pause"
    return onset


with tempfile.TemporaryDirectory(prefix="sketch-capture-test-") as scratch:
    work = pathlib.Path(scratch)
    root = work / "IPC"
    agent = subprocess.Popen([str(APP / "Contents/MacOS/SketchTapeCapture"), "--test-root", str(root)])
    try:
        status = root / "status.json"
        owner = str(uuid.uuid4())
        response = root / (owner + ".json")
        heartbeat = wait_for(lambda: json.loads(status.read_text()), agent)
        assert heartbeat["version"] == 1 and heartbeat["recordingOwner"] == ""

        def request(command, **params):
            ident = str(uuid.uuid4())
            fresh = json.loads(status.read_text())
            write_json(root / "Requests" / (ident + ".json"), dict(
                id=ident, owner=owner, command=command, version=1, boot=fresh["boot"],
                hostTime=fresh["hostTime"], **params,
            ))

            def finished():
                result = json.loads(response.read_text())
                return result if result["id"] == ident and not result.get("exporting") else None

            return wait_for(finished, agent)

        sources = request("sources")
        assert sources["message"] == "Capture ready" and isinstance(sources["cameras"], list)
        assert request("start")["message"] == "Select a tape first."
        tape = work / "fixture"
        session = fixture(tape, heartbeat)
        for layout in ("pip", "side"):
            export = str(work / f"{layout}.mp4")
            result = request("export", session=session, path=str(tape), first=24000, end=216000,
                             layout=layout, destination=export)
            assert result.get("output") == export, result
            onset = probe(export, layout)
            print(f"{layout}: playable 4 s export, audio onset {onset:.4f} s, expected flash and camera pixels")
        missing = request("export", session=session, path=str(tape), first=0, end=20000,
                          layout="pip", destination=str(work / "missing.mp4"))
        assert missing["message"] == "No synchronized video covers the selected audio range.", missing
        print("Capture agent launched, versioned request/response passed, missing video reported")
    finally:
        agent.terminate()
        agent.wait(timeout=10)
