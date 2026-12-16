"""Exercise candidate context and retained-record delivery without a radio."""
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import types
import unittest
from unittest.mock import patch

PATH = Path(__file__).resolve().parents[2] / "scripts/hr-study/ble_hr_logger.py"
spec = importlib.util.spec_from_file_location("logger_under_test", PATH)
logger = importlib.util.module_from_spec(spec)
bleak = types.ModuleType("bleak")
device = types.ModuleType("bleak.backends.device")
bleak.BleakClient = object
device.BLEDevice = lambda *args: object()
with patch.dict(sys.modules, {"bleak": bleak, "bleak.backends.device": device}):
  spec.loader.exec_module(logger)


class StudyTests(unittest.IsolatedAsyncioTestCase):
  async def capture(self, expected, fail_once=False, rollback_fails=False):
    clients = []
    writes = []
    class Client:
      def __init__(self, *args, **kwargs):
        self.is_connected = False
        clients.append(self)

      async def connect(self, **kwargs):
        self.is_connected = True

      async def disconnect(self):
        self.is_connected = False

      async def read_gatt_char(self, characteristic):
        return b"1.16.14"

      async def start_notify(self, characteristic, callback):
        self.receive = callback

      async def stop_notify(self, characteristic):
        pass

      async def write_gatt_char(self, characteristic, data, response):
        writes.append(bytes(data))
        if data[0] in (logger.STUDY_START, logger.STUDY_FLUSH[0]):
          self.receive(0, logger.RECORD_STRUCT.pack(12, 100, 0, 0, 0, 79, 1, 1, 0, 0, 0))

    provenance = {"acquisition_policy": "baseline-fresh3-v1", "source": {"head": "a" * 40, "version": expected}} if expected else None
    original = logger.JsonlWriter.write
    def write(writer, event):
      nonlocal fail_once
      if event["event"] == "measurement" and fail_once:
        fail_once = False
        # Fail after the row has reached the file, not before writing it.
        failures = OSError("test fsync failure") if rollback_fails else [OSError("test fsync failure"), None]
        with patch.object(logger.os, "fsync", side_effect=failures):
          original(writer, event)
        return
      original(writer, event)

    with tempfile.TemporaryDirectory() as out, patch.object(logger, "BleakClient", Client), \
        patch.object(logger.JsonlWriter, "write", write), patch.object(logger, "RECONNECT_DELAY_SECONDS", 0.001), \
        patch.object(logger, "DRAIN_QUIESCENCE_SECONDS", 0):
      file = Path(out) / "records"
      try:
        result = await logger.record("test", "test", 1, 2, file, "test", "baseline", provenance)
      except OSError:
        if not rollback_fails:
          raise
        result = 1
      self.assertTrue(all(not client.is_connected for client in clients))
      return result, [json.loads(line) for line in file.read_text().splitlines()], writes

  async def test_missing_or_mismatched_candidate_cannot_start_capture(self):
    for expected in (None, "1.16.13"):
      result, events, writes = await self.capture(expected)
      self.assertEqual(result, 1)
      self.assertEqual(writes, [])
      self.assertIn("firmware_revision", [e["event"] for e in events])

  async def test_retry_persists_record_before_acknowledgement(self):
    result, events, writes = await self.capture("1.16.14", fail_once=True)
    self.assertEqual(result, 0)
    self.assertEqual(events[0]["acquisition_policy"], "baseline-fresh3-v1")
    names = [e["event"] for e in events]
    self.assertEqual(names.count("measurement"), 1)
    self.assertLess(names.index("measurement"), names.index("record_acknowledged"))
    self.assertEqual(writes[-1], logger.STUDY_STOP)


  async def test_failed_rollback_disconnects_without_acknowledging(self):
    result, events, writes = await self.capture("1.16.14", fail_once=True, rollback_fails=True)
    self.assertEqual(result, 1)
    self.assertFalse(any(data.startswith(logger.STUDY_ACKNOWLEDGE) for data in writes))
    self.assertNotIn(logger.STUDY_STOP, writes)
    self.assertNotIn("measurement", [event["event"] for event in events])


class WriterTests(unittest.TestCase):
  def test_partial_write_failure_is_removed_before_retry(self):
    with tempfile.TemporaryDirectory() as out:
      path = Path(out) / "records"
      writer = logger.JsonlWriter(path)
      writer.write({"event": "session_start"})
      real = writer._file

      class PartialFile:
        calls = 0

        def __getattr__(self, name):
          return getattr(real, name)

        def write(self, payload):
          self.calls += 1
          if self.calls == 1:
            return real.write(payload[:7])
          raise OSError("test disk full after partial row")

      try:
        with patch.object(writer, "_file", PartialFile()), self.assertRaises(OSError):
          writer.write({"event": "measurement", "sequence": 1})
        writer.write({"event": "measurement", "sequence": 1})
      finally:
        writer.close()
      events = [json.loads(line) for line in path.read_text().splitlines()]
      self.assertEqual([event["event"] for event in events], ["session_start", "measurement"])

  def test_short_writes_complete_before_fsync(self):
    with tempfile.TemporaryDirectory() as out:
      path = Path(out) / "records"
      writer = logger.JsonlWriter(path)
      real = writer._file

      class ShortFile:
        def __getattr__(self, name):
          return getattr(real, name)

        def write(self, payload):
          return real.write(payload[:7])

      try:
        with patch.object(writer, "_file", ShortFile()), patch.object(logger.os, "fsync", wraps=logger.os.fsync) as sync:
          writer.write({"event": "measurement", "sequence": 1})
          sync.assert_called_once()
      finally:
        writer.close()
      self.assertEqual(json.loads(path.read_text())["sequence"], 1)


class SummaryTests(unittest.TestCase):
  def test_watch_tick_rollover_keeps_elapsed_time_positive(self):
    spec = importlib.util.spec_from_file_location("study_summary", PATH.with_name("summarize.py"))
    summary = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(summary)
    events = [
        {"event": "session_start", "watch_tick_hz": 1024},
        {"event": "measurement", "sequence": 0, "watch_tick": 2**32 - 1024, "bpm": 0, "outcome": "signal_unstable"},
        {"event": "measurement", "sequence": 1, "watch_tick": 1024, "bpm": 79, "outcome": "accepted"},
    ]
    with tempfile.TemporaryDirectory() as out:
      path = Path(out) / "records"
      path.write_text("\n".join(json.dumps(event) for event in events))
      self.assertEqual(summary.summary(path)["first_accepted_after_first_record_seconds"], 2.0)
