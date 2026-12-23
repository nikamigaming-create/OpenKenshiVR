# SPDX-License-Identifier: GPL-3.0-or-later
"""Synthetic motion-recorder regressions; never launch a game or XR runtime."""
import contextlib
import importlib.util
import io
import json
import math
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("capture_motion", ROOT / "scripts/capture-simulator-motion.py")
motion = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(motion)


class Clock:
    def __init__(self):
        self.elapsed = 0

    def monotonic(self):
        return self.elapsed

    def sleep(self, seconds):
        self.elapsed += max(0, seconds)

    def ticks(self):
        return 100000 + round(self.elapsed * 1000)


def bmp():
    # Two-by-two, top-down, uncompressed BGRA. Independent of the recorder.
    return (struct.pack("<2sIHHI", b"BM", 70, 0, 0, 54) +
            struct.pack("<IiiHHIIIIII", 40, 2, -2, 1, 32, 0, 16, 0, 0, 0, 0) +
            bytes((1, 2, 3, 255)) * 4)


def pose(requested):
    return dict(position=[requested[key] for key in ("x", "y", "z")], orientation_xyzw=motion.quaternion(requested))


def hand_sample(requested):
    requested = dict(x=requested["posX"], y=requested["posY"], z=requested["posZ"],
                     **{key: requested[key] for key in ("yaw", "pitch", "roll")})
    sample = dict(grip_tracked=True, aim_tracked=True, grip_xr_local=pose(requested), aim_xr_local=pose(requested),
                  controller_wrist_reference_xr_local=pose(requested), solver_target_xr_local=pose(requested),
                  native_wrist_xr_local=pose(requested), trigger=0, squeeze=0, primary=0, secondary=0,
                  reach_clamp_m=0, solve_error_m=0)
    if requested["x"] < -.55:
        sample["native_wrist_xr_local"]["position"][0] = -.55
        sample["reach_clamp_m"] = -.55-requested["x"]
    return sample


def capture(frame=10, tick=99900, requested=None, hands=None):
    requested = requested or dict(x=0, y=1.7, z=0, yaw=0, pitch=0, roll=0)
    return dict(pid=7, schema=2, abi=10, frame=frame, submitted=frame,
                source_input_frame=frame, source_game_frame=frame, capture_tick_ms=tick,
                predicted_display_time=frame * 1000000, width=2, height=2,
                in_game=True, loading=False, focused=True,
                head_xr_local=dict(position=[requested[key] for key in ("x", "y", "z")],
                                   orientation_xyzw=motion.quaternion(requested)),
                hand_samples=[hand_sample(hand) for hand in (hands or [motion.neutral_hand(0), motion.neutral_hand(1)])],
                left=f"pid-7-frame-{frame}-left.bmp", right=f"pid-7-frame-{frame}-right.bmp")


class Simulator:
    def __init__(self, directory):
        self.run = directory / "run"
        self.output = directory / "output"
        self.captures = self.run / "captures"
        self.simulator = self.run / "sim-data"
        self.captures.mkdir(parents=True)
        self.simulator.mkdir()
        self.clock = Clock()
        self.frame, self.capture_requests, self.controllers = 10, 0, 0
        self.process_checks = 0
        self.cleanup_fails = False
        self.stall_after = None
        self.stale_pose_once = False
        self.stale_process_at = None
        self.manifest_changes_after = None
        self.stale_hand_once = False
        self.stale_tick_once = False
        self.invalid_wrist = False
        self.corrupt_lease_after = None
        self.neutral_actions_once = False
        self.no_clamp = False
        self.clamp_mode = None
        self.phase = None
        self.suppress_controller_acks = 0
        self.negative_controller_ack = False
        self.controller_payloads = []
        self.hands = [motion.neutral_hand(0), motion.neutral_hand(1)]
        self.requested = dict(x=0, y=1.7, z=0, yaw=0, pitch=0, roll=0)
        self.original_write = motion.write_json
        self.original_profile = motion.profile_sample
        self.process = dict(pid=7, started="2026-10-02T00:00:00Z", path=str(self.run / "kenshi_x64.exe"))
        self.original_write(self.run / "process.json", self.process)
        self.original_write(self.run / "build-manifest.json", dict(abi=10, modules=[]))
        self.publish(capture())

    def publish(self, item, latest=True):
        for eye in ("left", "right"):
            (self.captures / item[eye]).write_bytes(bmp())
        self.original_write(self.captures / f"pid-7-frame-{item['frame']}.json", item)
        if latest:
            self.original_write(self.captures / "latest.json", item)

    def write(self, path, value):
        if path.name == "controller_pose_command.json":
            self.controllers += 1
            if self.cleanup_fails and self.controllers > 2:
                raise RuntimeError("Synthetic neutralization timeout")
            self.hands[value["hand"]].update({key: number for key, number in value.items() if key not in ("hand", "sequence")})
            self.controller_payloads.append(dict(value))
            self.original_write(path, value)
            path.unlink()
            if self.suppress_controller_acks:
                self.suppress_controller_acks -= 1
                return
            self.original_write(self.simulator / "command_ack.json",
                                dict(command="controller_pose", sequence=value["sequence"], success=not self.negative_controller_ack))
        elif path.name == "head_pose_command.json":
            self.requested = dict(value)
            self.original_write(path, value)
            path.unlink()
        else:
            self.original_write(path, value)

    def request(self, directory):
        self.capture_requests += 1
        if self.stall_after is not None and self.capture_requests > self.stall_after:
            return
        self.frame += 1
        item = capture(self.frame, self.clock.ticks(), self.requested, self.hands)
        if self.stale_pose_once:
            self.stale_pose_once = False
            item["head_xr_local"]["position"][0] += .1
        if self.stale_hand_once:
            self.stale_hand_once = False
            item["hand_samples"][1]["aim_xr_local"]["position"][0] += .1
        if self.stale_tick_once:
            self.stale_tick_once = False
            item["capture_tick_ms"] -= 1
        if self.neutral_actions_once:
            self.neutral_actions_once = False
            item["hand_samples"][0]["squeeze"] = 1
        if self.invalid_wrist:
            item["hand_samples"][0]["controller_wrist_reference_xr_local"]["orientation_xyzw"] = [0, 0, 0, 0]
        if self.no_clamp:
            for hand in item["hand_samples"]:
                hand["reach_clamp_m"] = 0
        if self.clamp_mode == "right_only":
            item["hand_samples"][0]["reach_clamp_m"] = 0
            item["hand_samples"][1]["reach_clamp_m"] = .4
        elif self.clamp_mode == "left_outside_phase":
            item["hand_samples"][0]["reach_clamp_m"] = 0 if self.phase == "clamped" else .4
        self.publish(item)
        if self.capture_requests == self.corrupt_lease_after:
            # Windows byte zero is mandatorily locked. Simulate an unrelated
            # writer corrupting only the unprotected diagnostic payload.
            with (self.simulator / "capture-control.lock").open("r+b") as stream:
                stream.seek(1)
                stream.write(b'{"token":"foreign"}')
                stream.truncate()
        if self.capture_requests == self.manifest_changes_after:
            self.original_write(self.run / "build-manifest.json", dict(abi=11, modules=[]))

    def inspect(self, process, run):
        self.process_checks += 1
        if self.stale_process_at is not None and self.process_checks >= self.stale_process_at:
            raise RuntimeError("Synthetic recycled game PID")
        if process != self.process or run != self.run:
            raise RuntimeError("Synthetic process identity mismatch")
        return dict(started_tick_ms=90000)

    def profile(self, name, elapsed, seconds):
        result = self.original_profile(name, elapsed, seconds)
        self.phase = result[0]
        return result

    @contextlib.contextmanager
    def installed(self):
        with patch.object(motion.time, "monotonic", self.clock.monotonic), \
                patch.object(motion.time, "sleep", self.clock.sleep), \
                patch.object(motion, "tick_ms", self.clock.ticks), \
                patch.object(motion, "inspect_process", self.inspect), \
                patch.object(motion, "write_json", self.write), \
                patch.object(motion, "profile_sample", self.profile), \
                patch.object(motion, "request_capture", self.request), \
                contextlib.redirect_stdout(io.StringIO()):
            yield

    def report(self):
        return json.loads((self.output / "report.json").read_text())

    def samples(self):
        return json.loads((self.output / "samples.json").read_text())


class RecorderTests(unittest.TestCase):
    def fixture(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        # The recorder resolves its paths; hosted runners use a short-name TEMP.
        return Simulator(Path(directory.name).resolve())

    def test_consumed_neutral_pose_with_lost_ack_is_redelivered_with_same_sequence(self):
        simulator = self.fixture()
        simulator.suppress_controller_acks = 1
        with simulator.installed():
            commands = motion.Commands(simulator.simulator)
            try:
                ack = commands.neutral(0)
                self.assertEqual(ack["transport_attempts"], 2)
                self.assertTrue(ack["success"])
                self.assertEqual(commands.transport_retries, 1)
                self.assertEqual(simulator.controller_payloads[0], simulator.controller_payloads[1])
                self.assertLessEqual(simulator.clock.elapsed, 1.5)
                self.assertTrue(commands.last_transport["directory_lease_owned"])
            finally:
                commands.lease.close()

    def test_controller_consumption_between_exists_and_read_is_not_foreign_ownership(self):
        simulator = self.fixture()
        simulator.suppress_controller_acks = 1
        original_read = motion.read_json
        original_write = simulator.write
        race_seen = []
        def leave_pending(path, value):
            if path.name == "controller_pose_command.json" and not simulator.controller_payloads:
                simulator.original_write(path, value)
                # Runtime consumes the first command during the pending-file
                # check, before an ACK becomes visible.
                simulator.controller_payloads.append(dict(value))
                return
            original_write(path, value)
        def consume_during_read(path):
            if path.name == "controller_pose_command.json" and path.exists() and not race_seen:
                race_seen.append(True)
                path.unlink()
                return {}
            return original_read(path)
        with simulator.installed(), patch.object(motion, "write_json", side_effect=leave_pending), \
                patch.object(motion, "read_json", side_effect=consume_during_read):
            commands = motion.Commands(simulator.simulator)
            try:
                ack = commands.neutral(0)
                self.assertTrue(ack["success"])
                self.assertTrue(race_seen)
                self.assertEqual(ack["transport_attempts"], 3)
            finally:
                commands.lease.close()

    def test_missing_ack_never_replays_held_unknown_or_partial_action_commands(self):
        for mutation in (dict(grip=1), dict(trigger=1), dict(buttonA=1), dict(unknownAction=0), dict(trigger=float("nan"))):
            simulator = self.fixture()
            simulator.suppress_controller_acks = 10
            values = dict(motion.neutral_hand(0), **mutation)
            with self.subTest(mutation=mutation), simulator.installed():
                commands = motion.Commands(simulator.simulator)
                try:
                    if any(type(v) is float and not math.isfinite(v) for v in values.values()):
                        with self.assertRaises(ValueError):
                            commands.controller(0, **values)
                        self.assertEqual(commands.transport_retries, 0)
                        continue
                    with self.assertRaisesRegex(RuntimeError, "Controller acknowledgement timed out"):
                        commands.controller(0, **values)
                    self.assertEqual(simulator.controllers, 1)
                    self.assertEqual(commands.transport_retries, 0)
                    self.assertTrue(commands.last_transport["command_consumed"])
                    self.assertFalse(commands.last_transport["replay_safe"])
                    self.assertLessEqual(simulator.clock.elapsed, 1.51)
                finally:
                    commands.lease.close()
        simulator = self.fixture()
        simulator.suppress_controller_acks = 10
        values = motion.neutral_hand(0)
        del values["menu"]
        with simulator.installed():
            commands = motion.Commands(simulator.simulator)
            try:
                with self.assertRaisesRegex(RuntimeError, "Controller acknowledgement timed out"):
                    commands.controller(0, **values)
                self.assertEqual(simulator.controllers, 1)
            finally:
                commands.lease.close()

    def test_neutral_lost_ack_retries_are_bounded_and_keep_real_ack_required(self):
        simulator = self.fixture()
        simulator.suppress_controller_acks = 10
        with simulator.installed():
            commands = motion.Commands(simulator.simulator)
            try:
                with self.assertRaisesRegex(RuntimeError, "Controller acknowledgement timed out"):
                    commands.neutral(0)
                self.assertEqual(simulator.controllers, 3)
                self.assertEqual(commands.transport_retries, 2)
                self.assertEqual(len({payload["sequence"] for payload in simulator.controller_payloads}), 1)
                self.assertLessEqual(simulator.clock.elapsed, 1.51)
            finally:
                commands.lease.close()

    def test_negative_ack_is_never_replayed_as_transport_failure(self):
        simulator = self.fixture()
        simulator.negative_controller_ack = True
        with simulator.installed():
            commands = motion.Commands(simulator.simulator)
            try:
                with self.assertRaisesRegex(RuntimeError, "Controller command rejected"):
                    commands.neutral(0)
                self.assertEqual(simulator.controllers, 1)
                self.assertEqual(commands.transport_retries, 0)
            finally:
                commands.lease.close()

    def test_lost_lease_during_missing_ack_prevents_redelivery(self):
        simulator = self.fixture()
        simulator.suppress_controller_acks = 10
        with simulator.installed():
            commands = motion.Commands(simulator.simulator)
            original_sleep = simulator.clock.sleep
            def lose_lease(seconds):
                original_sleep(seconds)
                commands.lease.close()
            with patch.object(motion.time, "sleep", side_effect=lose_lease):
                with self.assertRaisesRegex(RuntimeError, "lease was lost"):
                    commands.neutral(0)
            self.assertEqual(simulator.controllers, 1)
            self.assertEqual(commands.transport_retries, 0)

    def test_recorder_reports_recovered_ack_without_weakening_applied_pose_checks(self):
        simulator = self.fixture()
        simulator.suppress_controller_acks = 1
        simulator.stale_hand_once = True
        with simulator.installed():
            report = motion.record_motion(simulator.run, simulator.output, .5, 4, encode=False)
        self.assertEqual(report["controller_transport_retries"], 1)
        self.assertEqual(report["controller_setup_acknowledgements"][0]["transport_attempts"], 2)
        self.assertEqual(report["rejected_pose_samples"], 1)
        self.assertTrue(report["recording_complete"])
        self.assertIsNone(report["failed_controller_transport"])

    def test_recording_timeout_preserves_failed_transport_before_cleanup_overwrites_ack(self):
        simulator = self.fixture()
        simulator.suppress_controller_acks = 10
        with simulator.installed(), self.assertRaisesRegex(RuntimeError, "Controller acknowledgement timed out"):
            motion.record_motion(simulator.run, simulator.output, .5, 4, encode=False)
        report = simulator.report()
        self.assertFalse(report["recording_complete"])
        self.assertEqual(simulator.samples(), [])
        failure = report["failed_controller_transport"]
        self.assertEqual(failure["attempts"], 3)
        self.assertTrue(failure["command_consumed"])
        self.assertEqual(failure["stage"], "controller_ack")
        self.assertNotEqual(failure["sequence"], report["last_controller_transport"]["sequence"])
        self.assertTrue(failure["directory_lease_owned"])

    def test_cleanup_timeout_preserves_completed_sample_index_and_metadata(self):
        simulator = self.fixture()
        simulator.cleanup_fails = True
        with simulator.installed(), self.assertRaisesRegex(RuntimeError, "evidence preserved"):
            motion.record_motion(simulator.run, simulator.output, .5, 4, encode=False)
        samples, report = simulator.samples(), simulator.report()
        self.assertEqual(len(samples), 3)
        self.assertTrue(report["recording_complete"])
        self.assertEqual(report["capture_span_seconds"], .5)
        self.assertEqual(report["cleanup_status"], "failed")
        self.assertEqual(len(report["cleanup_errors"]), 2)
        self.assertTrue((simulator.output / "frame-0002.json").exists())
        self.assertTrue((simulator.output / "build-manifest.json").exists())

    def test_capture_stall_preserves_partial_pairs_and_primary_error(self):
        simulator = self.fixture()
        simulator.stall_after = 1
        simulator.cleanup_fails = True
        with simulator.installed(), self.assertRaisesRegex(RuntimeError, "acknowledgement timed out"):
            motion.record_motion(simulator.run, simulator.output, 1, 4, encode=False)
        self.assertEqual(len(simulator.samples()), 1)
        report = simulator.report()
        self.assertFalse(report["recording_complete"])
        self.assertEqual(report["lineage_gate"], "incomplete")
        self.assertIn("acknowledgement timed out", report["recording_error"])
        self.assertEqual(len(report["cleanup_errors"]), 2)

    def test_applied_pose_lag_retries_instead_of_accepting_consumed_command(self):
        simulator = self.fixture()
        simulator.stale_pose_once = True
        with simulator.installed():
            report = motion.record_motion(simulator.run, simulator.output, .5, 4, encode=False)
        self.assertEqual(report["rejected_pose_samples"], 1)
        self.assertTrue(report["recording_complete"])
        self.assertEqual(simulator.samples()[0]["frame"], 12)
        for sample in simulator.samples():
            self.assertLessEqual(sample["applied_head_error"]["position_m"], .003)
            self.assertLessEqual(sample["applied_head_error"]["orientation_radians"], .01)

    def test_recycled_process_failure_preserves_previous_evidence(self):
        simulator = self.fixture()
        simulator.stale_process_at = 16
        with simulator.installed(), self.assertRaisesRegex(RuntimeError, "recycled game PID"):
            motion.record_motion(simulator.run, simulator.output, 1, 4, encode=False)
        self.assertEqual(len(simulator.samples()), 1)
        self.assertFalse(simulator.report()["recording_complete"])

    def test_manifest_changes_preserve_original_build_snapshot(self):
        simulator = self.fixture()
        simulator.manifest_changes_after = 1
        with simulator.installed(), self.assertRaisesRegex(RuntimeError, "manifest changed"):
            motion.record_motion(simulator.run, simulator.output, 1, 4, encode=False)
        self.assertEqual(len(simulator.samples()), 1)
        snapshot = json.loads((simulator.output / "build-manifest.json").read_text())
        self.assertEqual(snapshot["abi"], 10)

    def test_manifest_change_on_last_sample_fails_final_provenance_audit(self):
        simulator = self.fixture()
        simulator.manifest_changes_after = 3
        with simulator.installed(), self.assertRaisesRegex(RuntimeError, "manifest changed after capture"):
            motion.record_motion(simulator.run, simulator.output, .5, 4, encode=False)
        self.assertEqual(len(simulator.samples()), 3)
        self.assertTrue(simulator.report()["recording_complete"])
        self.assertEqual(simulator.report()["artifact_integrity_status"], "failed")
        self.assertEqual(simulator.report()["lineage_gate"], "incomplete")

    def test_encoding_failure_cannot_erase_recording_results(self):
        simulator = self.fixture()
        with simulator.installed(), patch.object(motion.subprocess, "run", side_effect=subprocess.CalledProcessError(1, "ffmpeg")), \
                self.assertRaisesRegex(RuntimeError, "evidence preserved"):
            motion.record_motion(simulator.run, simulator.output, .5, 4)
        self.assertEqual(len(simulator.samples()), 3)
        self.assertTrue(simulator.report()["recording_complete"])
        self.assertEqual(simulator.report()["encoding_status"], "failed")

    def test_video_durations_follow_source_clock_and_stop_at_observed_span(self):
        simulator = self.fixture()
        records = [dict(elapsed=value) for value in (0, .75, 2.1)]
        simulator.output.mkdir()
        with patch.object(motion.subprocess, "run") as encoder:
            self.assertEqual(motion.encode_eyes(simulator.output, records), "complete")
        concat = (simulator.output / "left.ffconcat").read_text()
        self.assertIn("duration 0.750000", concat)
        self.assertIn("duration 1.350000", concat)
        self.assertEqual(concat.count("duration"), 2)
        for call in encoder.call_args_list:
            arguments = call.args[0]
            self.assertEqual(arguments[arguments.index("-t") + 1], "2.100000")
        with patch.object(motion.subprocess, "run") as encoder:
            self.assertEqual(motion.encode_eyes(simulator.output, records[:1]), "insufficient_samples")
            encoder.assert_not_called()

    def test_no_encode_cli_preserves_raw_proof_run_option(self):
        with patch.object(sys, "argv", ["capture-simulator-motion.py", "--output", "synthetic", "--no-encode"]), \
                patch.object(motion, "record_motion") as recorder:
            motion.main()
        self.assertFalse(recorder.call_args.kwargs["encode"])
        simulator = self.fixture()
        with simulator.installed():
            report = motion.record_motion(simulator.run, simulator.output, .5, 4, encode=False)
        self.assertTrue(report["recording_complete"])
        self.assertEqual(report["encoding_status"], "disabled")
        self.assertEqual(report["video_artifacts"], [])

    def test_blocked_latest_falls_back_without_tight_directory_rescans(self):
        simulator = self.fixture()
        with simulator.installed(), patch.object(Path, "glob", autospec=True, wraps=Path.glob) as scans:
            reader = motion.CaptureReader(simulator.captures, 7)
            self.assertEqual(reader.newest()["frame"], 10)
            for _ in range(10):
                reader.newest()
            scans.assert_not_called()
        simulator.publish(capture(11, 100001), latest=False)
        (simulator.captures / "pid-7-frame-invalid.json").write_text("{}")
        with simulator.installed():
            simulator.clock.sleep(.3)
            self.assertEqual(reader.newest()["frame"], 11)

    def test_per_frame_filename_cannot_relabel_another_frame(self):
        simulator = self.fixture()
        simulator.original_write(simulator.captures / "pid-7-frame-99.json", capture(98, 100001))
        with simulator.installed():
            reader = motion.CaptureReader(simulator.captures, 7)
            reader.newest()
            simulator.clock.sleep(.3)
            with self.assertRaisesRegex(RuntimeError, "filename and metadata"):
                reader.newest()

    def test_late_pre_request_capture_is_rejected_and_requested_again(self):
        simulator = self.fixture()
        simulator.stale_tick_once = True
        with simulator.installed():
            report = motion.record_motion(simulator.run, simulator.output, .5, 4, encode=False)
        self.assertEqual(report["rejected_stale_source_samples"], 1)
        self.assertEqual(report["rejected_pose_samples"], 0)
        self.assertEqual(simulator.samples()[0]["frame"], 12)
        self.assertTrue(all(sample["source"]["capture_tick_ms"] >= sample["capture_requested_tick_ms"]
                            for sample in simulator.samples()))

    def test_independent_hand_aim_lag_and_non_neutral_input_retry(self):
        for field in ("stale_hand_once", "neutral_actions_once"):
            simulator = self.fixture()
            setattr(simulator, field, True)
            with self.subTest(field=field), simulator.installed():
                report = motion.record_motion(simulator.run, simulator.output, 1, 4, encode=False, profile="arms")
            self.assertEqual(report["rejected_pose_samples"], 1)
            self.assertEqual(simulator.samples()[0]["frame"], 12)
            self.assertTrue(all(len(sample["applied_hand_errors"]) == 2 for sample in simulator.samples()))

    def test_wrist_profile_records_all_phases_and_observed_clamp(self):
        simulator = self.fixture()
        with simulator.installed():
            report = motion.record_motion(simulator.run, simulator.output, 30, 4, encode=False, profile="wrist")
        self.assertEqual(set(report["observed_phases"]), set(motion.PROFILE_PHASES["wrist"]))
        self.assertGreater(report["maximum_observed_reach_clamp_m"], .3)
        self.assertEqual(report["motion_profile_gate"], "passed")
        self.assertGreater(report["wrist_clamped_phase_left_clamped_samples"], 10)
        self.assertEqual(report["lineage_gate"], "passed")
        self.assertEqual(report["capture_span_seconds"], 30)
        self.assertEqual(report["motion_duration_gate"], "passed")
        self.assertTrue(all(count >= 3 for count in report["phase_sample_counts"].values()))
        clamped = [sample for sample in simulator.samples() if sample["phase"] == "clamped"]
        self.assertGreater(len(clamped), 10)
        self.assertTrue(all(sample["source"]["hand_samples"][0]["reach_clamp_m"] > .3 for sample in clamped))
        self.assertFalse(report["physical_headset_validated"])
        self.assertEqual(report["visual_acceptance"], "requires review")

    def test_missing_wrist_publication_fails_before_accepting_pair(self):
        simulator = self.fixture()
        simulator.invalid_wrist = True
        with simulator.installed(), self.assertRaisesRegex(RuntimeError, "unit quaternion"):
            motion.record_motion(simulator.run, simulator.output, 1, 4, encode=False, profile="wrist")
        self.assertEqual(simulator.samples(), [])
        self.assertFalse(simulator.report()["recording_complete"])

    def test_requested_clamp_intent_without_observed_clamp_is_unproven(self):
        simulator = self.fixture()
        simulator.no_clamp = True
        with simulator.installed():
            report = motion.record_motion(simulator.run, simulator.output, 30, 1, encode=False, profile="wrist")
        self.assertTrue(report["recording_complete"])
        self.assertEqual(set(report["observed_phases"]), set(motion.PROFILE_PHASES["wrist"]))
        self.assertEqual(report["motion_profile_gate"], "unproven")
        self.assertEqual(report["maximum_observed_reach_clamp_m"], 0)
        self.assertEqual(report["motion_duration_gate"], "passed")
        self.assertTrue(all(count >= 3 for count in report["phase_sample_counts"].values()))

    def test_unrelated_hand_or_wrong_phase_clamp_cannot_pass_wrist_motion_gate(self):
        for mode in ("right_only", "left_outside_phase"):
            simulator = self.fixture()
            simulator.clamp_mode = mode
            with self.subTest(mode=mode), simulator.installed():
                report = motion.record_motion(simulator.run, simulator.output, 30, 1, encode=False, profile="wrist")
            self.assertTrue(report["recording_complete"])
            self.assertEqual(report["motion_duration_gate"], "passed")
            self.assertEqual(set(report["observed_phases"]), set(motion.PROFILE_PHASES["wrist"]))
            self.assertTrue(all(count >= 3 for count in report["phase_sample_counts"].values()))
            self.assertEqual(report["maximum_observed_reach_clamp_m"], .4)
            self.assertEqual(report["wrist_clamped_phase_left_maximum_reach_clamp_m"], 0)
            self.assertEqual(report["wrist_clamped_phase_left_clamped_samples"], 0)
            self.assertEqual(report["motion_profile_gate"], "unproven")

    def test_competing_directory_owner_cannot_command_request_or_cleanup(self):
        simulator = self.fixture()
        lease = motion.ControlLease(simulator.simulator, {"operator": "other"})
        self.addCleanup(lease.close)
        lease.stream.seek(1)
        original = lease.stream.read()
        with simulator.installed(), self.assertRaisesRegex(RuntimeError, "already owned"):
            motion.record_motion(simulator.run, simulator.output, .5, 4, encode=False)
        self.assertEqual(simulator.controllers, 0)
        self.assertEqual(simulator.capture_requests, 0)
        lease.stream.seek(1)
        self.assertEqual(lease.stream.read(), original)
        simulator.output = simulator.output.with_name("other-output")
        with simulator.installed(), self.assertRaisesRegex(RuntimeError, "already owned"):
            motion.record_motion(simulator.run, simulator.output, .5, 4, encode=False)
        self.assertEqual(simulator.controllers, 0)

    def test_foreign_pending_command_is_preserved_and_exception_releases_lease(self):
        simulator = self.fixture()
        foreign = simulator.simulator / "head_pose_command.json"
        foreign.write_text('{"x":99}')
        with simulator.installed(), self.assertRaisesRegex(RuntimeError, "Foreign pending"):
            motion.record_motion(simulator.run, simulator.output, .5, 4, encode=False)
        self.assertEqual(foreign.read_text(), '{"x":99}')
        self.assertEqual(simulator.controllers, 0)
        lease = motion.ControlLease(simulator.simulator)
        lease.assert_owned()
        lease.close()

    def test_lost_ownership_skips_cleanup_and_preserves_foreign_owner(self):
        simulator = self.fixture()
        simulator.corrupt_lease_after = 2
        with simulator.installed(), self.assertRaisesRegex(RuntimeError, "ownership changed"):
            motion.record_motion(simulator.run, simulator.output, 1, 4, encode=False)
        report = simulator.report()
        self.assertEqual(len(simulator.samples()), 1)
        self.assertEqual(simulator.controllers, 2)
        self.assertEqual(report["control_ownership_status"], "lost_or_session_changed")
        self.assertIn("Neutralization skipped", report["cleanup_errors"][0])
        self.assertEqual(json.loads((simulator.simulator / "capture-control.lock").read_bytes()[1:])["token"], "foreign")

    def test_hardlinked_source_rewrite_during_encoding_fails_integrity_gate(self):
        simulator = self.fixture()
        def rewrite(*args):
            samples = simulator.samples()
            source = simulator.captures / samples[0]["source"]["left"]
            source.write_bytes(bmp()[:-1]+b"\x00")
            return "complete"
        with simulator.installed(), patch.object(motion, "encode_eyes", side_effect=rewrite), \
                self.assertRaisesRegex(RuntimeError, "eye hash changed"):
            motion.record_motion(simulator.run, simulator.output, .5, 4, hardlink_eyes=True)
        report = simulator.report()
        self.assertTrue(report["recording_complete"])
        self.assertEqual(report["artifact_integrity_status"], "failed")
        self.assertEqual(report["lineage_gate"], "incomplete")
        self.assertTrue((simulator.captures / simulator.samples()[0]["source"]["left"]).exists())

    def test_staged_module_bytes_must_match_manifest_before_commands(self):
        simulator = self.fixture()
        (simulator.run / "host.dll").write_bytes(b"actual")
        simulator.original_write(simulator.run / "build-manifest.json",
                                 dict(abi=10, modules=[dict(file="host.dll", sha256=hashlib.sha256(b"other").hexdigest())]))
        with simulator.installed(), self.assertRaisesRegex(RuntimeError, "hash does not match"):
            motion.record_motion(simulator.run, simulator.output, .5, 4, encode=False)
        self.assertEqual(simulator.controllers, 0)
        self.assertEqual(simulator.capture_requests, 0)

    def test_staged_module_mutation_during_encoding_fails_final_hash_audit(self):
        simulator = self.fixture()
        module = simulator.run / "host.dll"
        module.write_bytes(b"actual")
        simulator.original_write(simulator.run / "build-manifest.json",
                                 dict(abi=10, modules=[dict(file="host.dll", sha256=hashlib.sha256(b"actual").hexdigest())]))
        def mutate(*args):
            module.write_bytes(b"edited")
            return "complete"
        with simulator.installed(), patch.object(motion, "encode_eyes", side_effect=mutate), \
                self.assertRaisesRegex(RuntimeError, "hash does not match"):
            motion.record_motion(simulator.run, simulator.output, .5, 4)
        self.assertTrue(simulator.report()["recording_complete"])
        self.assertEqual(simulator.report()["artifact_integrity_status"], "failed")
        self.assertFalse(simulator.report()["loaded_module_hashes_verified"])

    def test_profile_cli_and_default_head_are_explicit(self):
        with patch.object(sys, "argv", ["capture-simulator-motion.py", "--output", "synthetic", "--profile", "wrist", "--hardlink-eyes"]), \
                patch.object(motion, "record_motion") as recorder:
            motion.main()
        self.assertEqual(recorder.call_args.kwargs["profile"], "wrist")
        self.assertTrue(recorder.call_args.kwargs["hardlink_eyes"])
        simulator = self.fixture()
        with simulator.installed():
            report = motion.record_motion(simulator.run, simulator.output, .5, 4, encode=False)
        self.assertEqual(report["profile"], "head")
        self.assertEqual(report["motion_duration_gate"], "unproven")
        self.assertEqual(report["motion_profile_gate"], "unproven")
        for sample in simulator.samples():
            self.assertEqual(sample["requested_hands"], [motion.neutral_hand(0), motion.neutral_hand(1)])
            self.assertEqual(sample["controller_acknowledgements"], [])
        self.assertEqual(simulator.controllers, 4)  # Setup and cleanup only.


class ProvenanceTests(unittest.TestCase):
    def test_profiles_move_hands_independently_and_preserve_neutral_actions(self):
        left_phase, left_head, left = motion.profile_sample("arms", 1.25, 30)
        right_phase, right_head, right = motion.profile_sample("arms", 11.25, 30)
        opposing, head, both = motion.profile_sample("arms", 20.625, 30)
        self.assertEqual((left_phase, right_phase, opposing), ("left_only", "right_only", "opposing_head_hands"))
        self.assertNotEqual(left[0], motion.neutral_hand(0))
        self.assertEqual(left[1], motion.neutral_hand(1))
        self.assertEqual(right[0], motion.neutral_hand(0))
        self.assertNotEqual(right[1], motion.neutral_hand(1))
        self.assertEqual(left_head, right_head)
        self.assertLess(head["yaw"] * both[1]["yaw"], 0)
        for profile in motion.PROFILE_PHASES:
            for elapsed in (.1, 7.7, 14.1, 22.3, 28.9):
                _, head, hands = motion.profile_sample(profile, elapsed, 30)
                self.assertTrue(all(math.isfinite(value) for value in head.values()))
                for hand in hands:
                    self.assertEqual(hand["space"], "local")
                    for field in ("trigger", "grip", "primary", "secondary", "menu", "thumbstickClick", "thumbstickX", "thumbstickY"):
                        self.assertEqual(hand[field], 0)

    def test_applied_hands_reject_missing_tracking_invalid_numeric_and_wrist_source(self):
        hands = [motion.neutral_hand(0), motion.neutral_hand(1)]
        mutations = [lambda hand: hand.update(grip_tracked=False), lambda hand: hand.update(aim_tracked=False),
                     lambda hand: hand.update(squeeze=float("nan")), lambda hand: hand.update(trigger=2),
                     lambda hand: hand.update(reach_clamp_m=-1), lambda hand: hand.update(solve_error_m=float("inf")),
                     lambda hand: hand.update(native_wrist_xr_local={}),
                     lambda hand: hand.update(solver_target_xr_local={})]
        for mutation in mutations:
            item = capture()
            mutation(item["hand_samples"][0])
            with self.subTest(mutation=mutation), self.assertRaises(RuntimeError):
                motion.applied_hands(hands, item, native_wrist=True)

    def test_hardlinks_are_explicit_verified_and_fall_back_to_independent_copy(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            source = directory / "source.bmp"
            source.write_bytes(bmp())
            linked = directory / "linked.bmp"
            result = motion.copy_eye(source, linked, 2, 2, hardlink=True)
            self.assertEqual(result["storage"], "hardlink")
            self.assertTrue(os.path.samefile(source, linked))
            with self.assertRaises(FileExistsError):
                motion.copy_eye(source, linked, 2, 2, hardlink=True)
            fallback = directory / "fallback.bmp"
            with patch.object(motion.os, "link", side_effect=OSError("different volume or denied")):
                copied = motion.copy_eye(source, fallback, 2, 2, hardlink=True)
            self.assertEqual(copied["storage"], "copy")
            self.assertFalse(os.path.samefile(source, fallback))
            self.assertEqual(result["sha256"], copied["sha256"])
            source.write_bytes(bmp()[:-1]+b"\x00")
            self.assertNotEqual(linked.read_bytes(), fallback.read_bytes())
            motion.verify_eyes(directory, directory, [dict(eyes={"left": copied})])
            with self.assertRaisesRegex(RuntimeError, "eye hash changed"):
                motion.verify_eyes(directory, directory, [dict(eyes={"left": result})])

    def test_module_manifest_cannot_escape_its_staged_directory(self):
        with tempfile.TemporaryDirectory() as temporary:
            run = Path(temporary)
            for name in ("../host.dll", "nested/host.dll", "nested\\host.dll", ""):
                with self.subTest(name=name), self.assertRaisesRegex(RuntimeError, "leaves"):
                    motion.verify_modules(run, dict(modules=[dict(file=name, sha256="0"*64)]))

    def test_process_frame_tick_eye_and_submission_join_fail_closed(self):
        valid = capture(11, 100100)
        identity = dict(started_tick_ms=90000)
        previous = capture(10, 99900)
        mutations = {
            "pid": 8, "source_game_frame": 10, "source_input_frame": 10,
            "frame": True, "capture_tick_ms": 89999, "submitted": 10,
            "predicted_display_time": previous["predicted_display_time"],
            "right": valid["left"], "left": "../outside.bmp", "abi": 8,
            "in_game": False, "loading": True,
        }
        motion.validate_capture(valid, 7, 10, identity, 100200, previous, 100000)
        for key, value in mutations.items():
            with self.subTest(key=key), self.assertRaises(RuntimeError):
                motion.validate_capture(dict(valid, **{key: value}), 7, 10, identity, 100200, previous, 100000)
        for tick in (99999, 100500):
            with self.subTest(tick=tick), self.assertRaises(RuntimeError):
                motion.validate_capture(dict(valid, capture_tick_ms=tick), 7, 10, identity, 100200, previous, 100000)

    def test_pose_comparison_handles_quaternion_sign_and_off_axis_rotation(self):
        requested = dict(x=.2, y=1.7, z=-.1, yaw=math.pi/2, pitch=0, roll=0)
        observed = dict(position=[.2, 1.7, -.1], orientation_xyzw=[0, -math.sqrt(.5), 0, -math.sqrt(.5)])
        error = motion.pose_error(requested, observed)
        self.assertAlmostEqual(error["position_m"], 0)
        self.assertAlmostEqual(error["orientation_radians"], 0)
        observed["orientation_xyzw"] = [0, 0, 0, 1]
        self.assertAlmostEqual(motion.pose_error(requested, observed)["orientation_radians"], math.pi/2)
        for orientation in ([0, 0, 0, 0], [0, 0, 0, float("nan")]):
            with self.assertRaises(RuntimeError):
                motion.pose_error(requested, dict(observed, orientation_xyzw=orientation))

    def test_incomplete_or_wrong_bmp_is_rejected_before_it_is_indexed(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            source = directory / "source.bmp"
            source.write_bytes(bmp())
            result = motion.copy_eye(source, directory / "valid.bmp", 2, 2)
            self.assertEqual(result["bytes"], 70)
            self.assertEqual(len(result["sha256"]), 64)
            with self.assertRaisesRegex(RuntimeError, "extent/format/size"):
                motion.copy_eye(source, directory / "wrong.bmp", 4, 2)
            source.write_bytes(bmp()[:-1])
            with self.assertRaisesRegex(RuntimeError, "extent/format/size"):
                motion.copy_eye(source, directory / "truncated.bmp", 2, 2)

    def test_non_dictionary_and_non_finite_json_are_not_capture_records(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "sample.json"
            for value in ("[]", "1", '{"frame":NaN}', '{"pose":Infinity}', '{"pose":1e999}'):
                path.write_text(value)
                self.assertEqual(motion.read_json(path), {})


if __name__ == "__main__":
    unittest.main()
