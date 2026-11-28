from __future__ import annotations

from datetime import datetime, timedelta, timezone
import importlib.util
import io
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True

REPO_ROOT = Path(__file__).resolve().parents[2]
MANUAL_COUNT = REPO_ROOT / "scripts" / "hr-study" / "manual-count.py"
SPEC = importlib.util.spec_from_file_location("elixir_manual_count", MANUAL_COUNT)
assert SPEC is not None and SPEC.loader is not None
manual = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = manual
SPEC.loader.exec_module(manual)


class FakeClock:
  def __init__(self, start: float = 100.0, overshoot: float = 0.05):
    self.now = start
    self.overshoot = overshoot
    self.sleeps: list[float] = []

  def __call__(self) -> float:
    return self.now

  def sleep(self, seconds: float) -> None:
    self.sleeps.append(seconds)
    self.now += seconds + self.overshoot


class ManualCountTimingTests(unittest.TestCase):
  def test_actual_end_is_measured_not_the_deadline(self):
    clock = FakeClock()
    utc_values = iter(
        [
            datetime(2026, 11, 28, 1, 2, 3, tzinfo=timezone.utc),
            datetime(2026, 11, 28, 1, 2, 9, 500000, tzinfo=timezone.utc),
        ]
    )
    interval = manual.countdown(
        2.0,
        clock=clock,
        sleep=clock.sleep,
        utc_now=lambda: next(utc_values),
        say=lambda _: None,
    )
    self.assertEqual(interval.status, "completed")
    self.assertGreater(interval.ended_monotonic, 102.0)
    self.assertEqual(interval.elapsed_seconds, round(clock.now - 100.0, 6))
    self.assertEqual(interval.ended_utc, datetime(2026, 11, 28, 1, 2, 9, 500000, tzinfo=timezone.utc))
    self.assertGreater(interval.ended_utc, interval.started_utc + timedelta(seconds=2))

  def test_countdown_emits_start_stop_and_remaining_cues(self):
    messages: list[str] = []
    clock = FakeClock(overshoot=0.0)
    interval = manual.countdown(
        1.0, clock=clock, sleep=clock.sleep, say=messages.append
    )
    self.assertEqual(interval.status, "completed")
    self.assertTrue(any(message.startswith("START:") for message in messages))
    self.assertTrue(any("1s remaining" in message for message in messages))
    self.assertTrue(any(message.startswith("STOP:") for message in messages))

  def test_beats_to_bpm_uses_actual_elapsed(self):
    self.assertEqual(manual.beats_to_bpm(38, 30.0), 76.0)
    self.assertEqual(manual.beats_to_bpm(38, 30.5), 74.75)
    with self.assertRaises(manual.ManualCountError):
      manual.beats_to_bpm(38, 0)

  def test_skip_and_cancel_are_measured_surrenders(self):
    clock = FakeClock()
    for command in ("skip", "cancel"):
      calls = {"count": 0}

      def poll(value=command):
        calls["count"] += 1
        return value if calls["count"] == 1 else None

      interval = manual.countdown(
          30, clock=clock, sleep=clock.sleep, poll=poll, say=lambda _: None
      )
      self.assertEqual(interval.status, "skipped" if command == "skip" else "cancelled")
      self.assertLess(interval.elapsed_seconds, 30)

  def test_blank_beat_answer_marks_interval_skipped(self):
    with tempfile.TemporaryDirectory() as directory:
      recording = Path(directory) / "session.jsonl"
      recording.write_text("{}\n", encoding="utf-8")
      clock = FakeClock(overshoot=0.0)
      utc = iter(
          [
              datetime(2026, 11, 28, 0, 0, 0, tzinfo=timezone.utc),
              datetime(2026, 11, 28, 0, 0, 1, tzinfo=timezone.utc),
          ]
      )
      rc = manual.run_session(
          recording,
          1.0,
          1,
          stream=io.StringIO("\n"),
          say=lambda _: None,
          clock=clock,
          sleep=clock.sleep,
          utc_now=lambda: next(utc),
      )
      self.assertEqual(rc, 0)
      count = json.loads(manual.sidecar_path(recording).read_text(encoding="utf-8"))["counts"][0]
      self.assertEqual(count["status"], "skipped")
      self.assertIsNone(count["beats"])
      self.assertIsNone(count["bpm"])

  def test_post_count_cancel_keeps_cancelled_status(self):
    with tempfile.TemporaryDirectory() as directory:
      recording = Path(directory) / "session.jsonl"
      recording.write_text("{}\n", encoding="utf-8")
      clock = FakeClock(overshoot=0.0)
      utc = iter(
          [
              datetime(2026, 11, 28, 0, 0, 0, tzinfo=timezone.utc),
              datetime(2026, 11, 28, 0, 0, 1, tzinfo=timezone.utc),
          ]
      )
      rc = manual.run_session(
          recording,
          1.0,
          1,
          stream=io.StringIO("c\n"),
          say=lambda _: None,
          clock=clock,
          sleep=clock.sleep,
          utc_now=lambda: next(utc),
      )
      self.assertEqual(rc, 0)
      count = json.loads(manual.sidecar_path(recording).read_text(encoding="utf-8"))["counts"][0]
      self.assertEqual(count["status"], "cancelled")
      self.assertIsNone(count["beats"])
      self.assertIsNone(count["bpm"])

  def test_session_writes_actual_interval_and_preserves_prior_counts(self):
    with tempfile.TemporaryDirectory() as directory:
      recording = Path(directory) / "session.jsonl"
      recording.write_text("{}\n", encoding="utf-8")
      clock = FakeClock(500.0, overshoot=0.0)
      stream = io.StringIO("38\n")
      utc = iter(
          [
              datetime(2026, 11, 28, 0, 0, 0, tzinfo=timezone.utc),
              datetime(2026, 11, 28, 0, 0, 30, tzinfo=timezone.utc),
          ]
      )
      rc = manual.run_session(
          recording,
          30.0,
          1,
          stream=stream,
          say=lambda _: None,
          clock=clock,
          sleep=clock.sleep,
          utc_now=lambda: next(utc),
      )
      self.assertEqual(rc, 0)
      sidecar = manual.sidecar_path(recording)
      first = json.loads(sidecar.read_text(encoding="utf-8"))
      self.assertEqual(first["counts"][0]["beats"], 38)
      self.assertEqual(first["counts"][0]["bpm"], 76.0)
      self.assertEqual(first["counts"][0]["status"], "completed")
      self.assertGreaterEqual(first["counts"][0]["elapsed_seconds"], 30.0)
      self.assertEqual(first["counts"][0]["started_utc"], "2026-11-28T00:00:00.000000Z")
      self.assertEqual(first["counts"][0]["ended_utc"], "2026-11-28T00:00:30.000000Z")

      # A second session appends and keeps the first count byte-for-byte.
      clock2 = FakeClock(900.0, overshoot=0.0)
      utc2 = iter(
          [
              datetime(2026, 11, 28, 1, 0, 0, tzinfo=timezone.utc),
              datetime(2026, 11, 28, 1, 0, 30, tzinfo=timezone.utc),
          ]
      )
      manual.run_session(
          recording,
          30.0,
          1,
          stream=io.StringIO("40\n"),
          say=lambda _: None,
          clock=clock2,
          sleep=clock2.sleep,
          utc_now=lambda: next(utc2),
      )
      second = json.loads(sidecar.read_text(encoding="utf-8"))
      self.assertEqual([entry["sequence"] for entry in second["counts"]], [1, 2])
      self.assertEqual(second["counts"][0], first["counts"][0])
      self.assertEqual(second["counts"][1]["beats"], 40)
      self.assertEqual(second["counts"][1]["bpm"], 80.0)
      self.assertEqual(stat.S_IMODE(sidecar.stat().st_mode), 0o600)
      self.assertEqual(list(Path(directory).glob("*.tmp")), [])


class ManualCountSidecarTests(unittest.TestCase):
  def setUp(self):
    self.temp = tempfile.TemporaryDirectory()
    self.root = Path(self.temp.name)
    self.recording = self.root / "session.jsonl"
    self.recording.write_text("{}\n", encoding="utf-8")
    self.sidecar = manual.sidecar_path(self.recording)

  def tearDown(self):
    self.temp.cleanup()

  def entry(self, sequence: int, beats: int = 35) -> dict:
    return {
        "sequence": sequence,
        "started_utc": "2026-11-28T00:00:00.000000Z",
        "ended_utc": "2026-11-28T00:00:30.000000Z",
        "elapsed_seconds": 30.0,
        "scheduled_seconds": 30.0,
        "status": "completed",
        "beats": beats,
        "bpm": round(beats * 60.0 / 30.0, 2),
    }

  def test_collision_preserves_existing_bytes_and_refuses_replacement(self):
    manual.write_sidecar(self.sidecar, self.recording, [self.entry(1)])
    original = self.sidecar.read_bytes()
    with self.assertRaises(manual.ManualCountError):
      manual.write_sidecar(self.sidecar, self.recording, [self.entry(1, beats=49), self.entry(2)])
    self.assertEqual(self.sidecar.read_bytes(), original)

  def test_duplicate_sequence_is_refused(self):
    manual.write_sidecar(self.sidecar, self.recording, [self.entry(1)])
    with self.assertRaises(manual.ManualCountError):
      manual.write_sidecar(self.sidecar, self.recording, [self.entry(1), self.entry(1)])

  def test_unrelated_or_malformed_sidecar_is_not_overwritten(self):
    self.sidecar.write_text('{"schema":"other"}\n', encoding="utf-8")
    original = self.sidecar.read_bytes()
    with self.assertRaises(manual.ManualCountError):
      manual.write_sidecar(self.sidecar, self.recording, [self.entry(1)])
    self.assertEqual(self.sidecar.read_bytes(), original)

    other = self.root / "other.jsonl"
    other.write_text("{}\n", encoding="utf-8")
    manual.write_sidecar(manual.sidecar_path(other), other, [self.entry(1)])
    with self.assertRaises(manual.ManualCountError):
      manual.write_sidecar(manual.sidecar_path(other), self.recording, [self.entry(2)])

  def test_sidecar_for_another_recording_is_refused(self):
    other = self.root / "other.jsonl"
    other.write_text("{}\n", encoding="utf-8")
    manual.write_sidecar(self.sidecar, self.recording, [self.entry(1)])
    with self.assertRaises(manual.ManualCountError):
      manual.load_sidecar(self.sidecar, other.resolve())


class ManualCountCliTests(unittest.TestCase):
  def run_cli(self, *args: str, input_text: str = "") -> subprocess.CompletedProcess:
    return subprocess.run(
        [sys.executable, "-B", str(MANUAL_COUNT), *args],
        input=input_text,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        check=False,
    )

  def test_help_documents_timing_and_sidecar_rules(self):
    result = self.run_cli("--help")
    self.assertEqual(result.returncode, 0)
    combined = result.stdout + result.stderr
    for phrase in ("monotonic", "ended_utc", "exclusive", "never the intended deadline"):
      self.assertIn(phrase, combined)

  def test_invalid_inputs_fail_without_touching_bluetooth(self):
    self.assertEqual(self.run_cli("--seconds", "0").returncode, 2)
    with tempfile.TemporaryDirectory() as directory:
      result = self.run_cli("--recording", directory)
      self.assertEqual(result.returncode, 1)
      self.assertIn("not a regular file", result.stderr)
      missing = self.run_cli("--recording", str(Path(directory) / "missing.jsonl"))
      self.assertEqual(missing.returncode, 1)
      self.assertIn("does not exist", missing.stderr)

  def test_real_cli_writes_measured_sidecar(self):
    with tempfile.TemporaryDirectory() as directory:
      recording = Path(directory) / "session.jsonl"
      recording.write_text("{}\n", encoding="utf-8")
      result = self.run_cli(
          "--recording",
          str(recording),
          "--seconds",
          "0.05",
          "--counts",
          "1",
          input_text="64\n",
      )
      self.assertEqual(result.returncode, 0, result.stderr)
      sidecar = json.loads(manual.sidecar_path(recording).read_text(encoding="utf-8"))
      count = sidecar["counts"][0]
      self.assertEqual(count["beats"], 64)
      self.assertEqual(count["status"], "completed")
      self.assertEqual(count["bpm"], manual.beats_to_bpm(64, count["elapsed_seconds"]))
      self.assertGreaterEqual(count["elapsed_seconds"], 0.05)
      self.assertRegex(count["started_utc"], r"^\d{4}-\d{2}-\d{2}T.*Z$")
      self.assertRegex(count["ended_utc"], r"^\d{4}-\d{2}-\d{2}T.*Z$")


if __name__ == "__main__":
  unittest.main()
