# SPDX-License-Identifier: GPL-3.0-or-later
"""Record submitted eyes using the isolated simulator's semantic pose protocol.

No desktop input, focus change, window capture or game asset modification occurs.
This is simulator evidence, not physical-headset or full-game acceptance.
"""
import argparse
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import time

if os.name == "nt":
    import ctypes
    import msvcrt
    _kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    _kernel.CreateFileW.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32,
                                   ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p]
    _kernel.CreateFileW.restype = ctypes.c_void_p


def read_json(path):
    try:
        if os.name == "nt":
            # The producer atomically replaces latest.json/command_ack.json.
            # Ordinary Python opens deny FILE_SHARE_DELETE on Windows, causing
            # intermittent publication failures during tight polling.
            handle = _kernel.CreateFileW(str(path), 0x80000000, 7, None, 3, 0x80, None)
            if handle == ctypes.c_void_p(-1).value:
                return {}
            with os.fdopen(msvcrt.open_osfhandle(handle, os.O_RDONLY), "r", encoding="utf-8-sig") as stream:
                return json.load(stream)
        return json.loads(path.read_text(encoding="utf-8-sig"))
    except (OSError, ValueError):
        return {}


def write_json(path, value):
    temporary = path.with_suffix(".pending")
    temporary.write_text(json.dumps(value, separators=(",", ":")), encoding="ascii")
    temporary.replace(path)


def wait_for(predicate, timeout=10):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = predicate()
        if result:
            return result
        time.sleep(.01)
    raise RuntimeError("Simulator/capture acknowledgement timed out")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", type=Path, default=Path("local/game-run"))
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--seconds", type=float, default=30)
    parser.add_argument("--fps", type=float, default=4)
    args = parser.parse_args()
    if not (30 <= args.seconds <= 120 and 1 <= args.fps <= 10):
        parser.error("Motion acceptance requires 30–120 seconds and 1–10 samples/sec")
    run = args.run.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    process = read_json(run / "process.json")
    pid = process.get("pid")
    capture = run / "captures"
    simulator = run / "sim-data"
    latest = read_json(capture / "latest.json")
    if not pid or latest.get("pid") != pid or not latest.get("in_game") or latest.get("loading"):
        raise RuntimeError("Request a current loaded-game eye capture before recording")
    sequence = int(time.time() * 1000)

    def newest_capture():
        # Per-frame records are immutable once published and survive a blocked
        # latest.json replacement by an external Windows file watcher.
        candidates = capture.glob(f"pid-{pid}-frame-*.json")
        newest = max(candidates, key=lambda p: int(p.stem.rsplit("-", 1)[1]), default=None)
        return read_json(newest) if newest else {}

    def controller(hand, **values):
        nonlocal sequence
        sequence += 1
        write_json(simulator / "controller_pose_command.json", dict(sequence=sequence, hand=hand, **values))
        wait_for(lambda: read_json(simulator / "command_ack.json").get("sequence") == sequence)
        ack = read_json(simulator / "command_ack.json")
        if not ack.get("success"):
            raise RuntimeError(f"Controller command rejected: {ack}")

    def head(values):
        path = simulator / "head_pose_command.json"
        write_json(path, values)
        wait_for(lambda: not path.exists())

    def neutral(hand):
        controller(hand, space="local", posX=.25 if hand else -.25, posY=1.4,
                   posZ=-.45, yaw=0, pitch=-.25, roll=0, trigger=0, grip=0,
                   primary=0, secondary=0, menu=0, thumbstickClick=0,
                   thumbstickX=0, thumbstickY=0)

    for hand in (0, 1):
        neutral(hand)
    start = time.monotonic()
    records = []
    try:
        while True:
            elapsed = time.monotonic() - start
            if records and records[-1]["elapsed"] - records[0]["elapsed"] >= args.seconds:
                break
            wave = elapsed * 2 * math.pi / 15
            requested = dict(x=.12 * math.sin(wave), y=1.7 + .07 * math.sin(wave * .7),
                             z=.10 * math.sin(wave * .5), yaw=.7 * math.sin(wave),
                             pitch=.22 * math.sin(wave * .8), roll=.06 * math.sin(wave * .6))
            head(requested)
            before = newest_capture().get("frame", 0)
            (capture / "capture-request.txt").write_text("", encoding="ascii")

            def fresh_capture():
                item = newest_capture()
                return item if item.get("pid") == pid and item.get("frame", 0) > before else None

            item = wait_for(fresh_capture)
            if not item.get("in_game") or item.get("loading"):
                raise RuntimeError("Game left the loaded scene during capture")
            if item["source_input_frame"] != item["frame"] or item["source_game_frame"] != item["frame"]:
                raise RuntimeError("Submitted-eye frame provenance does not join")
            index = len(records)
            for eye in ("left", "right"):
                source = (capture / item[eye]).resolve()
                if source.parent != capture.resolve():
                    raise RuntimeError("Capture filename leaves its directory")
                shutil.copyfile(source, output / f"{eye}-{index:04}.bmp")
            (output / f"frame-{index:04}.json").write_text(json.dumps(item, indent=2), encoding="utf-8")
            records.append(dict(index=index, elapsed=time.monotonic() - start,
                                frame=item["frame"], requested_head=requested))
            if index % 20 == 0:
                print(f"{records[-1]['elapsed']:.1f}s: {len(records)} joined eye pairs", flush=True)
            time.sleep(max(0, start + len(records) / args.fps - time.monotonic()))
        elapsed = time.monotonic() - start
    finally:
        for hand in (0, 1):
            neutral(hand)
        head(dict(x=0, y=1.7, z=0, yaw=0, pitch=0, roll=0))
        (output / "samples.json").write_text(json.dumps(records, indent=2), encoding="utf-8")
        manifest = run / "build-manifest.json"
        if manifest.exists():
            shutil.copyfile(manifest, output / manifest.name)
    # Concat timestamps retain actual sampling delays, including capture cost.
    for eye in ("left", "right"):
        concat = []
        for index, record in enumerate(records):
            end = records[index + 1]["elapsed"] if index + 1 < len(records) else elapsed
            concat += [f"file '{eye}-{index:04}.bmp'", f"duration {max(.001, end - record['elapsed']):.6f}"]
        concat += [f"file '{eye}-{len(records)-1:04}.bmp'"]
        listing = output / f"{eye}.ffconcat"
        listing.write_text("\n".join(concat) + "\n", encoding="ascii")
        subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "concat",
                        "-safe", "1", "-i", str(listing), "-fps_mode", "vfr", "-c:v", "libx264",
                        "-crf", "18", "-pix_fmt", "yuv420p", str(output / f"{eye}.mp4")], check=True)
    report = dict(kind="simulator-final-eye-motion", pid=pid, wall_seconds=elapsed,
                  capture_span_seconds=records[-1]["elapsed"]-records[0]["elapsed"],
                  frames=len(records), physical_headset_validated=False, visual_acceptance="requires review")
    (output / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(json.dumps(report), flush=True)


if __name__ == "__main__":
    main()
