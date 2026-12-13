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
  async def capture(self, expected, fail_once=False):
    writes = []
    class Client:
      def __init__(self, *args, **kwargs):
        self.is_connected = False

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
        raise OSError("test disk-write failure")
      original(writer, event)

    with tempfile.TemporaryDirectory() as out, patch.object(logger, "BleakClient", Client), \
        patch.object(logger.JsonlWriter, "write", write), patch.object(logger, "RECONNECT_DELAY_SECONDS", 0.001), \
        patch.object(logger, "DRAIN_QUIESCENCE_SECONDS", 0):
      file = Path(out) / "records"
      result = await logger.record("test", "test", 1, 2, file, "test", "baseline", provenance)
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
