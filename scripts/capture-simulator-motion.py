# SPDX-License-Identifier: GPL-3.0-or-later
"""Record joined submitted eyes through the simulator's semantic pose protocol.

This is sparse simulator evidence. Visual review and physical-headset testing
remain separate gates; no desktop input or focus change is generated.

For a 30-second reachable/clamped wrist and independent head/arm take:
  python scripts/capture-simulator-motion.py --output local/reviews/wrist-motion \
      --profile wrist --seconds 30 --fps 4 --ffmpeg PATH_TO_FFMPEG
The default profile is the original head sweep with neutral controllers.
Pause other semantic command writers before recording. The control-directory
lease is cooperative; unrelated writers must honor it. --hardlink-eyes avoids
duplicate BMP storage but shares the source files and audits their hashes; use
the default copies when evidence must survive later source rewrites.
"""
import argparse
from datetime import datetime
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import time
import uuid

if os.name == "nt":
    import ctypes
    import msvcrt
    _kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    _kernel.CreateFileW.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32,
                                   ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p]
    _kernel.CreateFileW.restype = ctypes.c_void_p
    _kernel.OpenProcess.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_uint32]
    _kernel.OpenProcess.restype = ctypes.c_void_p
    _kernel.CloseHandle.argtypes = [ctypes.c_void_p]
    _kernel.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    _kernel.WaitForSingleObject.restype = ctypes.c_uint32
    _kernel.GetProcessTimes.argtypes = [ctypes.c_void_p] + [ctypes.POINTER(ctypes.c_uint64)] * 4
    _kernel.QueryFullProcessImageNameW.argtypes = [ctypes.c_void_p, ctypes.c_uint32,
                                                ctypes.c_wchar_p, ctypes.POINTER(ctypes.c_uint32)]
    _kernel.GetTickCount64.restype = ctypes.c_uint64


def reject_constant(value):
    raise ValueError(f"Non-finite JSON number: {value}")


def finite_json_float(value):
    number = float(value)
    if not math.isfinite(number):
        raise ValueError("Non-finite JSON number")
    return number


def read_json(path):
    try:
        if os.name == "nt":
            # Allow replacement while reading atomically published metadata.
            handle = _kernel.CreateFileW(str(path), 0x80000000, 7, None, 3, 0x80, None)
            if handle == ctypes.c_void_p(-1).value:
                return {}
            try:
                descriptor = msvcrt.open_osfhandle(handle, os.O_RDONLY)
            except OSError:
                _kernel.CloseHandle(handle)
                raise
            with os.fdopen(descriptor, "r", encoding="utf-8-sig") as stream:
                value = json.load(stream, parse_constant=reject_constant, parse_float=finite_json_float)
        else:
            value = json.loads(path.read_text(encoding="utf-8-sig"), parse_constant=reject_constant, parse_float=finite_json_float)
        return value if isinstance(value, dict) else {}
    except (OSError, ValueError):
        return {}


def write_json(path, value):
    temporary = path.with_suffix(".pending")
    temporary.write_text(json.dumps(value, separators=(",", ":"), allow_nan=False), encoding="ascii")
    temporary.replace(path)


class AcknowledgementTimeout(RuntimeError):
    pass


def wait_for(predicate, timeout=10):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = predicate()
        if result:
            return result
        time.sleep(.01)
    raise AcknowledgementTimeout("Simulator/capture acknowledgement timed out")


def tick_ms():
    if os.name != "nt":
        raise RuntimeError("Native motion recording requires Windows")
    return _kernel.GetTickCount64()


def inspect_process(process, run):
    """Reject stale launch metadata, terminated processes and recycled PIDs."""
    pid = process.get("pid")
    if type(pid) is not int or pid <= 0 or os.name != "nt":
        raise RuntimeError("A live Windows game process is required")
    expected = (run / "kenshi_x64.exe").resolve()
    if str(Path(process.get("path", "")).resolve()).casefold() != str(expected).casefold():
        raise RuntimeError("Launch metadata does not name the isolated game")
    try:
        started = datetime.fromisoformat(process["started"].replace("Z", "+00:00"))
        if started.tzinfo is None:
            raise ValueError("Process start time has no timezone")
        started = started.timestamp()
    except (KeyError, TypeError, ValueError) as error:
        raise RuntimeError("Launch metadata has no valid process start time") from error
    handle = _kernel.OpenProcess(0x1000 | 0x100000, False, pid)
    if not handle:
        raise RuntimeError("Recorded game process is unavailable")
    try:
        if _kernel.WaitForSingleObject(handle, 0) != 258:
            raise RuntimeError("Recorded game process has exited")
        creation, exit_time, kernel_time, user_time = (ctypes.c_uint64() for _ in range(4))
        if not _kernel.GetProcessTimes(handle, creation, exit_time, kernel_time, user_time):
            raise RuntimeError("Cannot inspect game process creation time")
        actual_start = creation.value / 10000000 - 11644473600
        if abs(actual_start - started) > .02:
            raise RuntimeError("Game PID was recycled or launch metadata is stale")
        buffer = ctypes.create_unicode_buffer(32768)
        length = ctypes.c_uint32(len(buffer))
        if not _kernel.QueryFullProcessImageNameW(handle, 0, buffer, length):
            raise RuntimeError("Cannot inspect game executable path")
        if str(Path(buffer.value).resolve()).casefold() != str(expected).casefold():
            raise RuntimeError("Recorded PID belongs to another executable")
        return dict(started_tick_ms=tick_ms() - (time.time() - actual_start) * 1000,
                    creation_filetime_ticks=str(creation.value), executable_path=buffer.value)
    finally:
        _kernel.CloseHandle(handle)


def integer(value, minimum=1):
    return type(value) is int and value >= minimum


def validate_capture(item, pid, abi, identity, now_tick, previous=None):
    if (not all(integer(item.get(field)) for field in ("pid", "schema", "abi", "source_input_frame", "source_game_frame")) or
            item.get("pid") != pid or item.get("schema") != 2 or item.get("abi") != abi):
        raise RuntimeError("Capture process/schema/ABI provenance does not join")
    for field in ("frame", "submitted", "capture_tick_ms", "predicted_display_time", "width", "height"):
        if not integer(item.get(field)):
            raise RuntimeError(f"Capture has an invalid {field}")
    frame = item["frame"]
    if item.get("source_input_frame") != frame or item.get("source_game_frame") != frame:
        raise RuntimeError("Submitted-eye input/game/image frame provenance does not join")
    if item.get("in_game") is not True or item.get("loading") is not False:
        raise RuntimeError("Game left the loaded scene during capture")
    captured = item["capture_tick_ms"]
    if captured < identity["started_tick_ms"] or captured > now_tick + 100:
        raise RuntimeError("Capture timestamp is outside this process lifetime")
    if previous and any(item[field] <= previous[field] for field in
                        ("frame", "submitted", "capture_tick_ms", "predicted_display_time")):
        raise RuntimeError("Capture frame, submission and clocks must advance")
    if item["width"] > 8192 or item["height"] > 8192:
        raise RuntimeError("Unsupported capture extent")
    for eye in ("left", "right"):
        if item.get(eye) != f"pid-{pid}-frame-{frame}-{eye}.bmp":
            raise RuntimeError("Eye filenames do not identify the same process/frame/eye")


def quaternion(requested):
    # Runtime convention: q_yaw(+Y) * q_pitch(+X) * q_roll(+Z), radians.
    cy, sy = math.cos(requested["yaw"] / 2), math.sin(requested["yaw"] / 2)
    cp, sp = math.cos(requested["pitch"] / 2), math.sin(requested["pitch"] / 2)
    cr, sr = math.cos(requested["roll"] / 2), math.sin(requested["roll"] / 2)
    return [cy * sp * cr + sy * cp * sr, sy * cp * cr - cy * sp * sr,
            -sy * sp * cr + cy * cp * sr, cy * cp * cr + sy * sp * sr]


def pose_error(requested, observed):
    if not isinstance(observed, dict):
        raise RuntimeError("Capture has no applied pose")
    position, orientation = observed.get("position"), observed.get("orientation_xyzw")
    if not isinstance(position, list) or len(position) != 3 or not isinstance(orientation, list) or len(orientation) != 4:
        raise RuntimeError("Capture has no complete applied pose")
    if any(type(v) not in (float, int) or not math.isfinite(v) for v in position + orientation):
        raise RuntimeError("Applied pose contains non-finite numbers")
    norm = math.sqrt(sum(v * v for v in orientation))
    if abs(norm - 1) > .01:
        raise RuntimeError("Applied orientation is not a unit quaternion")
    distance = math.sqrt(sum((position[i] - requested[key]) ** 2 for i, key in enumerate(("x", "y", "z"))))
    dot = abs(sum(a * b / norm for a, b in zip(quaternion(requested), orientation)))
    angle = 2 * math.acos(min(1, dot))
    return dict(position_m=distance, orientation_radians=angle)


def pose_matches(error):
    return error["position_m"] <= .003 and error["orientation_radians"] <= .01


def neutral_hand(hand):
    return dict(space="local", posX=.25 if hand else -.25, posY=1.4, posZ=-.45,
                yaw=0, pitch=-.25, roll=0, trigger=0, grip=0, primary=0, secondary=0,
                menu=0, thumbstickClick=0, thumbstickX=0, thumbstickY=0)


PROFILE_PHASES = {
    "head": ["head_sweep"],
    "arms": ["left_only", "right_only", "opposing_head_hands"],
    "wrist": ["reachable", "reaching_out", "clamped", "returning", "independent_motion"],
}


def profile_sample(profile, elapsed, seconds):
    """Deterministic local-space poses; phases describe intent, not acceptance."""
    phases = PROFILE_PHASES[profile]
    progress = min(max(elapsed / seconds, 0), 1)
    phase_index = min(int(progress * len(phases)), len(phases) - 1)
    fraction = min(max(progress * len(phases) - phase_index, 0), 1)
    wave = elapsed * 2 * math.pi / 15
    head = dict(x=.12*math.sin(wave), y=1.7+.07*math.sin(wave*.7), z=.10*math.sin(wave*.5),
                yaw=.7*math.sin(wave), pitch=.22*math.sin(wave*.8), roll=.06*math.sin(wave*.6))
    hands = [neutral_hand(hand) for hand in (0, 1)]
    if profile == "arms":
        # Two sweeps per ten-second solo phase, four in the opposing phase.
        cycle = fraction * 2 * math.pi * (4 if phase_index == 2 else 2)
        head = dict(x=0, y=1.7, z=0, yaw=0, pitch=-.6, roll=0)
        for hand in (0, 1):
            if phase_index == hand or phase_index == 2:
                sign = -1 if hand == 0 else 1
                hands[hand].update(posX=hands[hand]["posX"]+sign*.15*math.sin(cycle),
                                   posY=1.4+.10*math.sin(cycle), posZ=-.45-.06*(1-math.cos(cycle)),
                                   yaw=sign*.6*math.sin(cycle), pitch=-.25+.3*math.sin(cycle),
                                   roll=sign*.5*math.sin(cycle))
        if phase_index == 2:
            head.update(x=.10*math.sin(cycle), yaw=-.5*math.sin(cycle), pitch=-.6+.15*math.sin(cycle))
    elif profile == "wrist":
        cycle = fraction * 4 * math.pi
        smooth = fraction * fraction * (3 - 2*fraction)
        head = dict(x=0, y=1.7, z=0, yaw=.15, pitch=-.3, roll=0)
        hands[0].update(posX=-.05, posY=1.5, posZ=-.4, yaw=-math.pi/2, pitch=0, roll=-math.pi/2)
        if phase_index == 0:
            hands[0].update(posX=-.05+.08*math.sin(cycle), posY=1.5+.07*math.sin(cycle),
                            posZ=-.4-.03*(1-math.cos(cycle)), yaw=-math.pi/2+.25*math.sin(cycle),
                            pitch=.2*math.sin(cycle))
        elif phase_index in (1, 3):
            reach = smooth if phase_index == 1 else 1-smooth
            hands[0]["posX"] = -.05-.90*reach
            head["yaw"] = .15+.5*reach
        elif phase_index == 2:
            hands[0].update(posX=-.95, posY=1.5+.05*math.sin(cycle),
                            yaw=-math.pi/2+.3*math.sin(cycle), pitch=.25*math.sin(cycle))
            head["yaw"] = .65+.2*math.sin(cycle)
        else:
            hands[0].update(posX=-.05+.12*math.sin(cycle), posY=1.5+.08*math.sin(cycle),
                            yaw=-math.pi/2+.5*math.sin(cycle), pitch=.3*math.sin(cycle))
            hands[1].update(posX=.25-.15*math.sin(cycle), posY=1.4-.08*math.sin(cycle),
                            yaw=-.5*math.sin(cycle), roll=.4*math.sin(cycle))
            head.update(x=.10*math.sin(cycle), yaw=-.5*math.sin(cycle), pitch=-.3+.15*math.sin(cycle))
    return phases[phase_index], head, hands


def applied_hands(requested, item, native_wrist=False):
    samples = item.get("hand_samples")
    if not isinstance(samples, list) or len(samples) != 2:
        raise RuntimeError("Capture has no paired applied hand samples")
    errors, mismatched = [], False
    for hand, sample in enumerate(samples):
        if not isinstance(sample, dict) or sample.get("grip_tracked") is not True or sample.get("aim_tracked") is not True:
            raise RuntimeError(f"Hand {hand} lacks tracked grip/aim evidence")
        pose = dict(x=requested[hand]["posX"], y=requested[hand]["posY"], z=requested[hand]["posZ"],
                    **{key: requested[hand][key] for key in ("yaw", "pitch", "roll")})
        error = {space: pose_error(pose, sample.get(f"{space}_xr_local")) for space in ("grip", "aim")}
        mismatched |= not all(map(pose_matches, error.values()))
        for field in ("trigger", "squeeze", "primary", "secondary"):
            value = sample.get(field)
            if type(value) not in (float, int) or not math.isfinite(value) or not 0 <= value <= 1:
                raise RuntimeError(f"Hand {hand} has invalid {field}")
            mismatched |= abs(value) > .001
        for field in ("reach_clamp_m", "solve_error_m"):
            value = sample.get(field)
            if type(value) not in (float, int) or not math.isfinite(value) or value < 0:
                raise RuntimeError(f"Hand {hand} has invalid native {field}")
        if native_wrist:
            for field in ("controller_wrist_reference_xr_local", "solver_target_xr_local", "native_wrist_xr_local"):
                # Valid unit poses are required even when reach clamping clears hands_ready.
                pose_error(pose, sample.get(field))
        errors.append(error)
    return errors, mismatched


class ControlLease:
    """OS-held cooperative lease shared by all output folders for one runtime."""
    def __init__(self, directory, owner=None):
        self.path = directory.resolve() / "capture-control.lock"
        self.stream = self.path.open("a+b")
        self.token = str(uuid.uuid4())
        self.closed = False
        try:
            self.stream.seek(0)
            if os.name == "nt":
                msvcrt.locking(self.stream.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(self.stream.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            self.stat = os.fstat(self.stream.fileno())
            self.stream.seek(0)
            self.stream.truncate()
            self.stream.write(b" " + json.dumps(dict(token=self.token, operator_pid=os.getpid(), owner=owner)).encode("ascii"))
            self.stream.flush()
        except BaseException:
            self.stream.close()
            self.closed = True
            raise RuntimeError("Simulator control directory is already owned or cannot be leased")

    def assert_owned(self):
        if self.closed or self.stream.closed:
            raise RuntimeError("Simulator control lease was lost")
        current = self.path.stat()
        if (current.st_dev, current.st_ino) != (self.stat.st_dev, self.stat.st_ino):
            raise RuntimeError("Simulator control lease file was replaced")
        self.stream.seek(1)
        if json.loads(self.stream.read()).get("token") != self.token:
            raise RuntimeError("Simulator control lease ownership changed")

    def close(self):
        if not self.closed:
            self.stream.close()  # OS releases the lock, including on process exit.
            self.closed = True

    def __del__(self):
        if hasattr(self, "closed"):
            self.close()


class CaptureReader:
    def __init__(self, directory, pid):
        self.directory, self.pid = directory, pid
        self.cached, self.next_scan = {}, 0

    def newest(self):
        latest = read_json(self.directory / "latest.json")
        if latest.get("pid") == self.pid and integer(latest.get("frame")):
            if latest["frame"] > self.cached.get("frame", 0):
                self.cached = latest
                self.next_scan = time.monotonic() + .25
        # Per-frame fallback survives blocked latest.json replacement. Avoid
        # rescanning an ever-growing capture directory on every 10 ms poll.
        if time.monotonic() >= self.next_scan:
            self.next_scan = time.monotonic() + .25
            candidates = []
            for path in self.directory.glob(f"pid-{self.pid}-frame-*.json"):
                suffix = path.stem.rsplit("-", 1)[1]
                if suffix.isdigit() and int(suffix) > self.cached.get("frame", 0):
                    candidates.append((int(suffix), path))
            for frame, path in sorted(candidates, reverse=True):
                item = read_json(path)
                if item and (item.get("pid") != self.pid or item.get("frame") != frame):
                    raise RuntimeError("Per-frame record filename and metadata provenance disagree")
                if item.get("pid") == self.pid and item.get("frame") == frame:
                    self.cached = item
                    break
        return self.cached


NEUTRAL_FIELDS = ("trigger", "grip", "primary", "secondary", "menu", "thumbstickClick", "thumbstickX", "thumbstickY")
POSE_FIELDS = ("posX", "posY", "posZ", "yaw", "pitch", "roll")


def is_neutral_pose(values):
    """True when a command may safely be delivered twice.

    The runtime consumes the file before publishing to its single shared ACK
    slot, and that publication can fail or be overwritten. A complete absolute
    pose with neutral actions can be repeated; button presses and partial
    commands are never replayed.
    """
    def number(field):
        return type(values.get(field)) in (int, float) and math.isfinite(values[field])
    return (set(values) == {"space", *NEUTRAL_FIELDS, *POSE_FIELDS} and values["space"] == "local" and
            all(number(field) and values[field] == 0 for field in NEUTRAL_FIELDS) and all(map(number, POSE_FIELDS)))


class Commands:
    def __init__(self, directory, lease=None, guard=None):
        self.directory = directory
        self.controller_path = directory / "controller_pose_command.json"
        self.lease = lease if lease is not None else ControlLease(directory)
        self.guard = guard
        ack = read_json(directory / "command_ack.json")
        prior = ack.get("sequence", 0)
        self.sequence = max(time.time_ns() // 1000, prior if integer(prior, 0) else 0)
        self.transport_retries = 0
        self.last_transport = None

    def assert_owned(self):
        self.lease.assert_owned()
        if self.guard:
            self.guard()

    def controller(self, hand, timeout=10, **values):
        self.assert_owned()
        self._await_consumption(hand, timeout)
        self.sequence += 1
        payload = dict(sequence=self.sequence, hand=hand, **values)
        replay_safe = is_neutral_pose(values)
        attempts = 1
        sent = time.monotonic()
        deadline = sent + min(timeout, 1.5)
        write_json(self.controller_path, payload)
        while time.monotonic() < deadline:
            self.assert_owned()
            ack = read_json(self.directory / "command_ack.json")
            pending = self.controller_path.exists()
            self.last_transport = dict(hand=hand, sequence=self.sequence, attempts=attempts,
                                       command_pending=pending, command_consumed=not pending, last_ack=ack,
                                       replay_safe=replay_safe, directory_lease_owned=True, stage="controller_ack")
            if self._acknowledged(ack):
                return dict(ack, transport_attempts=attempts)
            if pending:
                self._reject_foreign_pending()
            elif replay_safe and attempts < 3 and time.monotonic() - sent >= .5:
                self.assert_owned()
                attempts += 1
                self.transport_retries += 1
                self.last_transport["attempts"] = attempts
                sent = time.monotonic()
                write_json(self.controller_path, payload)
            time.sleep(.01)
        raise RuntimeError(f"Controller acknowledgement timed out: {self.last_transport}")

    def _await_consumption(self, hand, timeout):
        def ready():
            self.assert_owned()
            if self.controller_path.exists():
                self._reject_foreign_pending()
            return not self.controller_path.exists()
        try:
            wait_for(ready, timeout)
        except AcknowledgementTimeout as failure:
            raise RuntimeError(f"Controller command-consumption wait timed out: hand={hand} sequence={self.sequence}") from failure

    def _reject_foreign_pending(self):
        # Consumption can delete the file between exists() and read_json().
        # An empty/transient read is not evidence of a foreign sequence.
        pending = read_json(self.controller_path)
        if pending and pending.get("sequence") != self.sequence:
            raise RuntimeError("Foreign pending controller command during ownership")

    def _acknowledged(self, ack):
        if ack.get("command") != "controller_pose":
            return False
        sequence = ack.get("sequence")
        if sequence == self.sequence:
            if ack.get("success") is not True:
                raise RuntimeError(f"Controller command rejected: {ack}")
            return True
        if integer(sequence, 0) and sequence > self.sequence:
            raise RuntimeError("Foreign controller acknowledgement during ownership")
        return False

    def head(self, values, timeout=10):
        self.assert_owned()
        path = self.directory / "head_pose_command.json"
        if path.exists():
            raise RuntimeError("Foreign pending head command during ownership")

        def consumed():
            self.assert_owned()
            return not path.exists()
        write_json(path, values)
        wait_for(consumed, timeout)

    def neutral(self, hand, timeout=10):
        return self.controller(hand, timeout, **neutral_hand(hand))


def request_capture(directory):
    path = directory / "capture-request.txt"
    if not path.exists():
        path.write_text("", encoding="ascii")


def file_fingerprint(stat):
    return (stat.st_dev, stat.st_ino, stat.st_size, stat.st_mtime_ns)


def hash_file(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def verify_modules(run, manifest):
    """Hash files presently staged on disk; this does not inspect loaded DLLs."""
    modules = manifest.get("modules", [])
    if not isinstance(modules, list):
        raise RuntimeError("Build manifest has no valid module list")
    verified = []
    for module in modules:
        if not isinstance(module, dict):
            raise RuntimeError("Build manifest module is invalid")
        name, expected = module.get("file"), module.get("sha256")
        if not isinstance(name, str) or Path(name).name != name or not name or name == ".." or any(c in name for c in "/\\:"):
            raise RuntimeError("Build manifest module leaves the staged directory")
        if not isinstance(expected, str) or len(expected) != 64 or any(c not in "0123456789abcdefABCDEF" for c in expected):
            raise RuntimeError("Build manifest module hash is invalid")
        path = run / name
        before = file_fingerprint(path.stat())
        actual = hash_file(path)
        if before != file_fingerprint(path.stat()) or actual.casefold() != expected.casefold():
            raise RuntimeError(f"Staged module hash does not match manifest: {name}")
        verified.append(dict(file=name, sha256=actual, fingerprint=before))
    return verified


def copy_eye(source, destination, width, height, hardlink=False):
    # Linking is explicit because the capture writer has no filesystem-level
    # immutability contract. Copies survive a later in-place source rewrite.
    before = file_fingerprint(source.stat())
    storage = "copy"
    if hardlink:
        try:
            os.link(source, destination)
            storage = "hardlink"
        except FileExistsError:
            raise
        except OSError:
            pass  # Cross-volume or unsupported filesystem: preserve a copy.
    digest = hashlib.sha256()
    outgoing = None
    with source.open("rb") as incoming:
        if storage == "copy":
            outgoing = destination.open("xb")
        try:
            header = incoming.read(54)
            if len(header) != 54 or header[:2] != b"BM":
                raise RuntimeError("Capture eye is not a complete BMP")
            size, offset = struct.unpack_from("<I4xI", header, 2)
            info_size, actual_width, actual_height, planes, bits, compression = struct.unpack_from("<IiiHHI", header, 14)
            if (offset != 54 or info_size != 40 or actual_width != width or actual_height != -height or
                    planes != 1 or bits != 32 or compression != 0 or size != 54 + width * height * 4 or
                    source.stat().st_size != size):
                raise RuntimeError("Capture BMP extent/format/size does not match metadata")
            if outgoing:
                outgoing.write(header)
            digest.update(header)
            copied = len(header)
            for chunk in iter(lambda: incoming.read(1024 * 1024), b""):
                if outgoing:
                    outgoing.write(chunk)
                digest.update(chunk)
                copied += len(chunk)
            if copied != size or before != file_fingerprint(source.stat()):
                raise RuntimeError("Capture BMP changed while preserving it")
            if storage == "hardlink" and file_fingerprint(destination.stat()) != before:
                raise RuntimeError("Capture source was replaced while linking it")
        finally:
            if outgoing:
                outgoing.close()
    return dict(file=destination.name, bytes=copied, sha256=digest.hexdigest(), storage=storage,
                source_file=source.name, source_fingerprint=before)


def verify_eyes(output, capture, records):
    for record in records:
        for eye in record["eyes"].values():
            destination = output / eye["file"]
            if destination.stat().st_size != eye["bytes"] or hash_file(destination) != eye["sha256"]:
                raise RuntimeError("Preserved eye hash changed after capture")
            if eye["storage"] == "hardlink":
                source = capture / eye["source_file"]
                if file_fingerprint(source.stat()) != tuple(eye["source_fingerprint"]):
                    raise RuntimeError("Hardlinked capture source changed after capture")


def encode_eyes(output, records, ffmpeg="ffmpeg"):
    span = records[-1]["elapsed"] - records[0]["elapsed"] if len(records) > 1 else 0
    if span <= 0:
        return "insufficient_samples"
    for eye in ("left", "right"):
        concat = []
        for index, record in enumerate(records[:-1]):
            interval = records[index + 1]["elapsed"] - record["elapsed"]
            concat += [f"file '{eye}-{index:04}.bmp'", f"duration {interval:.6f}"]
        concat += [f"file '{eye}-{len(records)-1:04}.bmp'"]
        listing = output / f"{eye}.ffconcat"
        listing.write_text("\n".join(concat) + "\n", encoding="ascii")
        subprocess.run([str(ffmpeg), "-hide_banner", "-loglevel", "error", "-y", "-f", "concat",
                        "-safe", "1", "-i", str(listing), "-t", f"{span:.6f}",
                        "-fps_mode", "vfr", "-c:v", "libx264", "-crf", "18",
                        "-pix_fmt", "yuv420p", str(output / f"{eye}.mp4")], check=True)
    return "complete"


PENDING_COMMANDS = tuple(f"{part}_pose_command.{suffix}" for part in ("head", "controller") for suffix in ("json", "pending"))
NEUTRAL_HEAD = dict(x=0, y=1.7, z=0, yaw=0, pitch=0, roll=0)


class Recording:
    """One bounded take: prepare, sample until done, release control, audit."""

    def __init__(self, run, output, seconds, fps, profile, hardlink_eyes):
        self.run, self.output = run.resolve(), output.resolve()
        self.seconds, self.fps, self.profile, self.hardlink_eyes = seconds, fps, profile, hardlink_eyes
        self.capture, self.simulator = self.run / "captures", self.run / "sim-data"
        self.output.mkdir(parents=True, exist_ok=False)
        self.process = read_json(self.run / "process.json")
        self.manifest = read_json(self.run / "build-manifest.json")
        self.identity = self.lease = self.commands = self.reader = self.baseline = None
        self.records, self.modules, self.setup_acks, self.cleanup_errors = [], [], [], []
        self.error = self.encoding_error = self.failed_transport = None
        self.pose_retries = self.stale_sources = self.missed_deadlines = 0
        self.started = self.ended = time.monotonic()
        self.completed = False
        self.cleanup_status = self.integrity = self.encoding = "pending"
        self.ownership = "not_acquired"

    # ------------------------------------------------------------- evidence
    def phase_report(self):
        counts = {phase: 0 for phase in PROFILE_PHASES[self.profile]}
        for sample in self.records:
            counts[sample["phase"]] += 1
        clamps = [hand.get("reach_clamp_m", 0) for sample in self.records for hand in sample["source"].get("hand_samples", [])]
        left_clamps = [sample["source"]["hand_samples"][0]["reach_clamp_m"]
                       for sample in self.records if sample["phase"] == "clamped"]
        clamped = sum(value > .05 for value in left_clamps)
        long_enough = self.span() >= 30 and self.ended - self.started >= 30
        proven = (self.completed and long_enough and all(count >= 3 for count in counts.values()) and
                  (self.profile != "wrist" or clamped >= 3))
        return dict(profile=self.profile, planned_phases=PROFILE_PHASES[self.profile],
                    observed_phases=sorted(phase for phase, count in counts.items() if count), phase_sample_counts=counts,
                    phase_clock="operator monotonic seconds from completed controller setup",
                    motion_duration_gate="passed" if long_enough else "unproven",
                    motion_profile_gate="passed" if proven else "unproven",
                    maximum_observed_reach_clamp_m=max(clamps, default=0),
                    wrist_clamped_phase_left_maximum_reach_clamp_m=max(left_clamps, default=0),
                    wrist_clamped_phase_left_clamped_samples=clamped)

    def span(self):
        return self.records[-1]["elapsed"] if self.records else 0

    def report(self):
        span = self.span()
        gaps = [b["elapsed"] - a["elapsed"] for a, b in zip(self.records, self.records[1:])]
        commands = self.commands
        return dict(self.phase_report(),
                    kind="simulator-final-eye-motion", process=self.process, process_identity=self.identity,
                    pid=self.process.get("pid"),
                    motion_scope="head pose sweep; controllers held neutral" if self.profile == "head" else
                    "independent local head/hand motion; all controller actions neutral",
                    build_manifest_available=bool(self.manifest), staged_module_hashes=self.modules,
                    loaded_module_hashes_verified=False,
                    control_ownership_status=self.ownership, control_ownership="cooperative OS directory lease",
                    artifact_integrity_status=self.integrity,
                    eye_storage="shared source hardlinks with copy fallback" if self.hardlink_eyes else "independent copies",
                    source_captures_retained=True, source_capture_directory=str(self.capture),
                    requested_seconds=self.seconds, requested_fps=self.fps, wall_seconds=self.ended - self.started,
                    capture_span_seconds=span, frames=len(self.records), recording_complete=self.completed,
                    recording_error=str(self.error) if self.error else None,
                    cleanup_errors=self.cleanup_errors, cleanup_status=self.cleanup_status,
                    encoding_status=self.encoding, encoding_error=self.encoding_error,
                    video_artifacts=[name for name in ("left.mp4", "right.mp4") if (self.output / name).exists()],
                    observed_samples_per_second=(len(self.records) - 1) / span if span else None,
                    maximum_sample_gap_seconds=max(gaps, default=0),
                    missed_sampling_deadlines=self.missed_deadlines, rejected_pose_samples=self.pose_retries,
                    rejected_stale_source_samples=self.stale_sources,
                    compositor_dropped_frames=None, audio_recorded=False,
                    controller_setup_acknowledgements=self.setup_acks,
                    controller_transport_retries=commands.transport_retries if commands else 0,
                    last_controller_transport=commands.last_transport if commands else None,
                    failed_controller_transport=self.failed_transport,
                    lineage_gate="passed" if self.completed and self.integrity == "passed" else "incomplete",
                    physical_headset_validated=False, visual_acceptance="requires review")

    def checkpoint(self):
        report = self.report()
        write_json(self.output / "samples.json", self.records)
        write_json(self.output / "report.json", report)
        return report

    # -------------------------------------------------------------- guards
    def assert_same_session(self):
        if read_json(self.run / "process.json") != self.process:
            raise RuntimeError("Game launch metadata changed during recording")
        inspect_process(self.process, self.run)

    def assert_same_build(self):
        if read_json(self.run / "build-manifest.json") != self.manifest:
            raise RuntimeError("Staged build manifest changed during recording")
        if any(file_fingerprint((self.run / module["file"]).stat()) != tuple(module["fingerprint"]) for module in self.modules):
            raise RuntimeError("Staged module changed during recording")

    # --------------------------------------------------------------- phases
    def prepare(self):
        self.identity = inspect_process(self.process, self.run)
        self.reader = CaptureReader(self.capture, self.process["pid"])
        self.baseline = self.reader.newest()
        if not integer(self.baseline.get("abi")):
            raise RuntimeError("Request a current loaded-game eye capture before recording")
        self.validate(self.baseline)
        if self.manifest:
            if self.manifest.get("abi") != self.baseline["abi"]:
                raise RuntimeError("Staged build manifest and capture ABI disagree")
            write_json(self.output / "build-manifest.json", self.manifest)
        self.modules = verify_modules(self.run, self.manifest)
        self.lease = ControlLease(self.simulator, dict(process=self.process, profile=self.profile, output=str(self.output)))
        self.ownership = "held"
        if (any((self.simulator / name).exists() for name in PENDING_COMMANDS) or
                (self.capture / "capture-request.txt").exists()):
            raise RuntimeError("Foreign pending simulator command/capture request; quiesce its owner first")
        self.commands = Commands(self.simulator, lease=self.lease, guard=self.assert_same_session)
        for hand in (0, 1):
            self.setup_acks.append(self.commands.neutral(hand))

    def validate(self, item, previous=None):
        validate_capture(item, self.process["pid"], self.baseline["abi"], self.identity, tick_ms(), previous=previous)

    def sample_until_done(self):
        self.started = next_due = time.monotonic()
        while not self.records or self.span() < self.seconds:
            self.commands.assert_owned()
            self.assert_same_build()
            time.sleep(max(0, next_due - time.monotonic()))
            self.sample()
            self.ended = time.monotonic()
            self.checkpoint()
            if len(self.records) % 20 == 1:
                print(f"{self.span():.1f}s: {len(self.records)} joined eye pairs", flush=True)
            next_due += 1 / self.fps
            if next_due < time.monotonic():
                missed = math.floor((time.monotonic() - next_due) * self.fps) + 1
                self.missed_deadlines += missed
                next_due += missed / self.fps
        self.completed = True

    def sample(self):
        planned_elapsed = time.monotonic() - self.started
        phase, head, hands = profile_sample(self.profile, planned_elapsed, self.seconds)
        before = self.reader.newest().get("frame", 0)
        acks = [] if self.profile == "head" else [self.commands.controller(hand, **hands[hand]) for hand in (0, 1)]
        self.commands.head(head)
        consumed_tick = tick_ms()
        item, applied = self.await_applied(before, head, hands)
        self.commands.assert_owned()
        index = len(self.records)
        eyes = {eye: self.preserve_eye(eye, index, item) for eye in ("left", "right")}
        write_json(self.output / f"frame-{index:04}.json", item)
        first_tick = self.records[0]["source"]["capture_tick_ms"] if self.records else item["capture_tick_ms"]
        self.records.append(dict(index=index, elapsed=(item["capture_tick_ms"] - first_tick) / 1000,
                                 received_elapsed=time.monotonic() - self.started, frame=item["frame"],
                                 head_command_consumed_tick_ms=consumed_tick, requested_head=head, phase=phase,
                                 planned_elapsed=planned_elapsed, requested_hands=hands,
                                 controller_acknowledgements=acks, eyes=eyes, source=item, **applied))

    def request(self):
        self.commands.assert_owned()
        requested = tick_ms()
        request_capture(self.capture)
        return requested

    def await_applied(self, before, head, hands):
        """The first capture taken after the request that shows the requested poses."""
        requested = self.request()

        def matching_capture():
            nonlocal before, requested
            self.commands.assert_owned()
            item = self.reader.newest()
            if item.get("frame", 0) <= before:
                return None
            self.validate(item, previous=self.records[-1]["source"] if self.records else self.baseline)
            if item["capture_tick_ms"] < requested or tick_ms() - item["capture_tick_ms"] > 5000:
                self.stale_sources += 1
            else:
                head_error = pose_error(head, item.get("head_xr_local", {}))
                hand_errors, hands_mismatch = applied_hands(hands, item, native_wrist=self.profile == "wrist")
                if not hands_mismatch and pose_matches(head_error):
                    return item, dict(applied_head_error=head_error, applied_hand_errors=hand_errors,
                                      capture_requested_tick_ms=requested)
                self.pose_retries += 1
            before = item["frame"]
            requested = self.request()
            return None
        return wait_for(matching_capture)

    def preserve_eye(self, eye, index, item):
        source = (self.capture / item[eye]).resolve()
        if source.parent != self.capture.resolve():
            raise RuntimeError("Capture eye leaves its directory")
        return copy_eye(source, self.output / f"{eye}-{index:04}.bmp", item["width"], item["height"], hardlink=self.hardlink_eyes)

    def note_failure(self, failure):
        """Keep the first error, and what the controller transport last saw."""
        self.error = self.error or failure
        if self.commands and self.commands.last_transport:
            self.failed_transport = dict(self.commands.last_transport)
            try:
                self.lease.assert_owned()
            except Exception:
                self.failed_transport["directory_lease_owned"] = False

    def release(self):
        self.ended = time.monotonic()
        # Evidence reaches disk before any operation that can hang or fail
        # during cleanup. Every accepted pair was checkpointed already.
        try:
            self.checkpoint()
        except Exception as failure:
            # A disk/report failure must still release controller ownership.
            self.error = self.error or failure
        if self.commands:
            self.neutralize()
        if self.lease:
            self.lease.close()
            if self.ownership == "held":
                self.ownership = "released"
        self.cleanup_status = "failed" if self.cleanup_errors else "complete"

    def neutralize(self):
        try:
            self.commands.assert_owned()
        except Exception as failure:
            self.ownership = "lost_or_session_changed"
            self.cleanup_errors.append(f"Neutralization skipped: {failure}")
            return
        for label, restore in (("hand 0", lambda: self.commands.neutral(0, timeout=2)),
                               ("hand 1", lambda: self.commands.neutral(1, timeout=2)),
                               ("head", lambda: self.commands.head(NEUTRAL_HEAD, timeout=2))):
            try:
                restore()
            except Exception as failure:
                self.cleanup_errors.append(f"Neutral {label}: {failure}")

    def encode(self, ffmpeg):
        try:
            self.encoding = encode_eyes(self.output, self.records, ffmpeg)
        except Exception as failure:
            self.encoding, self.encoding_error = "failed", str(failure)

    def audit(self):
        try:
            verify_eyes(self.output, self.capture, self.records)
            if read_json(self.run / "process.json") != self.process:
                raise RuntimeError("Game launch metadata changed after capture")
            if read_json(self.run / "build-manifest.json") != self.manifest:
                raise RuntimeError("Staged build manifest changed after capture")
            if verify_modules(self.run, self.manifest) != self.modules:
                raise RuntimeError("Staged module identity changed after capture")
            self.integrity = "passed"
        except Exception as failure:
            self.integrity = "failed"
            self.error = self.error or failure


def record_motion(run, output, seconds, fps, encode=True, ffmpeg="ffmpeg", profile="head", hardlink_eyes=False):
    if not math.isfinite(seconds) or not math.isfinite(fps) or seconds <= 0 or fps <= 0:
        raise ValueError("Motion duration and cadence must be finite and positive")
    if profile not in PROFILE_PHASES:
        raise ValueError("Unknown motion profile")
    take = Recording(run, output, seconds, fps, profile, hardlink_eyes)
    take.checkpoint()
    try:
        take.prepare()
        take.sample_until_done()
    except BaseException as failure:
        take.note_failure(failure)
    finally:
        take.release()
    if encode:
        take.encode(ffmpeg)
    else:
        take.encoding = "disabled"
    take.audit()
    report = take.checkpoint()
    print(json.dumps(report), flush=True)
    if take.error:
        raise take.error
    if take.cleanup_errors or take.encoding_error:
        raise RuntimeError("Recording evidence preserved; cleanup or encoding needs attention (see report.json)")
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", type=Path, default=Path("local/game-run"))
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--seconds", type=float, default=30)
    parser.add_argument("--fps", type=float, default=4)
    parser.add_argument("--profile", choices=tuple(PROFILE_PHASES), default="head",
                        help="head: neutral-hand sweep; arms: solo/opposing hands; wrist: reachable/reach/clamp/return/independent")
    parser.add_argument("--hardlink-eyes", action="store_true",
                        help="Share per-frame source BMP storage when supported; audited hashes detect later source rewrites")
    parser.add_argument("--no-encode", action="store_true", help="Keep raw paired BMPs and metadata without producing videos")
    parser.add_argument("--ffmpeg", type=Path, default=Path("ffmpeg"), help="Optional path to the ffmpeg executable")
    args = parser.parse_args()
    if not (30 <= args.seconds <= 120 and 1 <= args.fps <= 10):
        parser.error("Motion acceptance requires 30–120 seconds and 1–10 samples/sec")
    record_motion(args.run, args.output, args.seconds, args.fps, encode=not args.no_encode, ffmpeg=args.ffmpeg,
                  profile=args.profile, hardlink_eyes=args.hardlink_eyes)


if __name__ == "__main__":
    main()
