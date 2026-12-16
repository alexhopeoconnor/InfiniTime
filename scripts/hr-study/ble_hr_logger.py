#!/usr/bin/env python3
"""Record temporary ElixirTime HR-study indications from a paired PineTime.

The program has no network listener, does not scan or pair, and does not alter
watch settings. It uses an existing BlueZ device object, asks the temporary
study service to start one bounded session, and reconnects after normal range
loss. The watch buffers records while disconnected and flushes them as BLE
indications after a new subscription is established.
"""

from __future__ import annotations

import argparse
import asyncio
import contextlib
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import struct
import sys
from time import monotonic
from typing import Any, Callable

from bleak import BleakClient
from bleak.backends.device import BLEDevice


STUDY_SERVICE = "b1e3c2d0-6f14-4d72-9b91-48c4d1a0e401"
STUDY_CONTROL = "b1e3c2d0-6f14-4d72-9b91-48c4d1a0e402"
STUDY_RECORD = "b1e3c2d0-6f14-4d72-9b91-48c4d1a0e403"
STUDY_START = 0x01
STUDY_STOP = b"\x02"
STUDY_FLUSH = b"\x03"
STUDY_ACKNOWLEDGE = b"\x04"
STUDY_START_STRUCT = struct.Struct("<BH")
RECONNECT_DELAY_SECONDS = 15.0
DEFAULT_RETURN_GRACE_SECONDS = 15 * 60
MAX_STUDY_CAPTURE_SECONDS = 45 * 60
DRAIN_QUIESCENCE_SECONDS = 1.0
DRAIN_TIMEOUT_SECONDS = 20.0
RECORD_STRUCT = struct.Struct("<IIHHHBBBBBB")
ACK_STRUCT = struct.Struct("<BI")
SCHEMA_VERSION = 3

OUTCOMES = {
    1: "accepted",
    2: "not_enough_data",
    3: "signal_unstable",
    4: "ambient_light",
    5: "no_touch",
    6: "sensor_error",
    7: "interrupted",
}


def utc_now() -> str:
  return datetime.now(timezone.utc).isoformat(timespec="milliseconds")


class JsonlWriter:
  def __init__(self, path: Path) -> None:
    descriptor = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    self._file = os.fdopen(descriptor, "wb", buffering=0)
    self._failed = False

  def write(self, event: dict[str, Any]) -> None:
    timestamp = utc_now()
    event["host_time_utc"] = timestamp
    if event.get("event") == "measurement":
      event["arrival_utc"] = timestamp
    if self._failed:
      raise OSError("Recording cannot continue after a failed write rollback")
    payload = memoryview((json.dumps(event, separators=(",", ":"), sort_keys=True) + "\n").encode("utf-8"))
    offset = self._file.tell()
    try:
      while payload:
        written = self._file.write(payload)
        if not written:
          raise OSError("Recording write made no progress")
        payload = payload[written:]
      # ACK is permitted only after the whole row reaches durable storage.
      os.fsync(self._file.fileno())
    except OSError:
      # A partial write or failed fsync may have left a row in the file. Undo
      # it before retrying so the retained watch record cannot be counted twice.
      try:
        self._file.seek(offset)
        self._file.truncate()
        os.fsync(self._file.fileno())
      except OSError:
        self._failed = True
      raise

  def close(self) -> None:
    self._file.close()


def bluez_device(address: str, adapter: str) -> BLEDevice:
  """Use BlueZ's existing paired-device object instead of starting a scan."""
  object_path = f"/org/bluez/{adapter}/dev_{address.replace(':', '_')}"
  return BLEDevice(address, address, {"path": object_path}, -127)


def decode_record(packet: bytearray) -> dict[str, int | str | bool]:
  if len(packet) != RECORD_STRUCT.size:
    raise ValueError(f"study record must be {RECORD_STRUCT.size} bytes, got {len(packet)}: {packet.hex()}")

  sequence, watch_tick, ppg_mean, ppg_range, motion_level, bpm, outcome, flags, step_delta, ambient, profile_drive = (
      RECORD_STRUCT.unpack(packet)
  )
  return {
      "sequence": sequence,
      "watch_tick": watch_tick,
      "ppg_mean": ppg_mean,
      "ppg_range": ppg_range,
      "motion_level": motion_level,
      "bpm": bpm,
      "outcome_code": outcome,
      "outcome": OUTCOMES.get(outcome, f"unknown_{outcome}"),
      "background_measurement": bool(flags & 0x01),
      "foreground_measurement": bool(flags & 0x02),
      "power_present": bool(flags & 0x04),
      "step_delta": step_delta,
      "ambient_level": ambient,
      "algorithm_profile": profile_drive & 0x03,
      "sensor_drive": profile_drive >> 2,
      "packet_hex": packet.hex(),
  }


def make_study_start(duration_seconds: int) -> bytes:
  """Encode the temporary service's bounded on-watch capture lease."""
  if not 0 < duration_seconds <= MAX_STUDY_CAPTURE_SECONDS:
    raise ValueError(f"study duration must be between 1 and {MAX_STUDY_CAPTURE_SECONDS} seconds")
  return STUDY_START_STRUCT.pack(STUDY_START, duration_seconds)


def make_disconnect_callback(
    attempt: int,
    intentional: dict[str, bool],
    loss_logged: dict[str, bool],
    disconnected: asyncio.Event,
    writer: JsonlWriter,
    on_loss: Callable[[], None],
) -> Callable[[BleakClient], None]:
  """Bind every reconnect attempt to its own callback state.

  A previous logger captured loop variables that could be reassigned before a
  late BlueZ disconnect callback ran. This factory prevents a loss from one
  connection being attributed to the next attempt.
  """

  loop = asyncio.get_running_loop()

  def on_disconnect(_: BleakClient) -> None:
    if intentional["value"] or loss_logged["value"]:
      return
    loss_logged["value"] = True
    on_loss()
    writer.write({"event": "connection_lost", "attempt": attempt})
    loop.call_soon_threadsafe(disconnected.set)

  return on_disconnect


async def acknowledge_records(
    client: BleakClient,
    acknowledgements: asyncio.Queue[int],
    writer: JsonlWriter,
    attempt: int,
    disconnected: asyncio.Event,
    acknowledgement_failed: asyncio.Event,
) -> None:
  """Acknowledge only records that have been synchronously flushed to JSONL."""

  while True:
    sequence = await acknowledgements.get()
    try:
      await client.write_gatt_char(STUDY_CONTROL, ACK_STRUCT.pack(STUDY_ACKNOWLEDGE[0], sequence), response=True)
      writer.write({"event": "record_acknowledged", "attempt": attempt, "sequence": sequence})
    except asyncio.CancelledError:
      raise
    except Exception as error:
      writer.write(
          {
              "event": "record_ack_error",
              "attempt": attempt,
              "sequence": sequence,
              "error": f"{type(error).__name__}: {error}",
          }
      )
      # An empty queue is not evidence of a durable acknowledgement. Keep the
      # watch FIFO intact, then let the reconnect path FLUSH this front record
      # again rather than allowing the session-end STOP to discard it.
      acknowledgement_failed.set()
      disconnected.set()
      return
    finally:
      acknowledgements.task_done()


async def wait_for_durable_drain(
    acknowledgements: asyncio.Queue[int],
    last_record_at: dict[str, float],
    acknowledgement_failed: asyncio.Event,
) -> bool:
  """Wait until acknowledgements are durable and no flushed record arrives.

  A study FLUSH releases one indication at a time; the watch sends the next
  only after its predecessor is acknowledged. A short quiet period after the
  ACK queue drains therefore proves the currently buffered FIFO has emptied
  without inventing a second protocol message solely for test-session stop.
  """

  deadline = monotonic() + DRAIN_TIMEOUT_SECONDS
  while monotonic() < deadline:
    if acknowledgement_failed.is_set():
      return False
    try:
      await asyncio.wait_for(acknowledgements.join(), timeout=0.25)
    except asyncio.TimeoutError:
      continue
    if monotonic() - last_record_at["value"] >= DRAIN_QUIESCENCE_SECONDS:
      return True
    await asyncio.sleep(0.05)
  return False


async def record(
    address: str,
    adapter: str,
    duration_seconds: int,
    return_grace_seconds: int,
    output: Path,
    label: str,
    algorithm: str,
    provenance: dict | None = None,
) -> int:
  output.parent.mkdir(parents=True, exist_ok=True)
  writer = JsonlWriter(output)
  started = monotonic()
  collection_deadline = started + duration_seconds
  recovery_deadline = collection_deadline + return_grace_seconds
  connection_attempts = 0
  connection_losses = 0
  ever_connected = False
  study_started = False
  received_records = 0
  accepted_records = 0
  recovered_records = 0
  duplicate_records = 0
  seen_sequences: set[int] = set()
  collection_complete = False
  target_elapsed_logged = False

  def mark_target_elapsed(stage: str) -> None:
    nonlocal target_elapsed_logged
    if target_elapsed_logged:
      return
    target_elapsed_logged = True
    writer.write(
        {
            "event": "collection_target_elapsed",
            "stage": stage,
            "target_duration_seconds": duration_seconds,
            "return_grace_seconds": return_grace_seconds,
        }
    )

  try:
    writer.write(
        {
            "event": "session_start",
            "schema_version": SCHEMA_VERSION,
            "address": address,
            "adapter": adapter,
            "duration_seconds": duration_seconds,
            "watch_capture_lease_seconds": duration_seconds,
            "watch_capture_lease_max_seconds": MAX_STUDY_CAPTURE_SECONDS,
            "return_grace_seconds": return_grace_seconds,
            "label": label,
            "algorithm": algorithm,
            "acquisition_policy": provenance["acquisition_policy"] if provenance else "unrecorded",
            "candidate_source": provenance["source"]["head"] if provenance else None,
            "candidate_version": provenance["source"]["version"] if provenance else None,
            "watch_tick_hz": 1024,
            "study_service": STUDY_SERVICE,
            "record_characteristic": STUDY_RECORD,
        }
    )

    while (remaining_recovery_seconds := recovery_deadline - monotonic()) > 0:
      connection_attempts += 1
      attempt = connection_attempts
      target_elapsed = monotonic() >= collection_deadline
      if target_elapsed:
        mark_target_elapsed("awaiting_reconnect")
      disconnected = asyncio.Event()
      intentional = {"value": False}
      loss_logged = {"value": False}
      connected = False
      subscribed = False
      client: BleakClient | None = None
      acknowledgements: asyncio.Queue[int] = asyncio.Queue()
      acknowledgement_failed = asyncio.Event()
      acknowledgement_task: asyncio.Task[None] | None = None
      recovered_connection = ever_connected
      last_record_at = {"value": monotonic()}

      def on_loss() -> None:
        nonlocal connection_losses
        connection_losses += 1

      def on_record(_: int, packet: bytearray) -> None:
        nonlocal received_records, accepted_records, recovered_records, duplicate_records
        last_record_at["value"] = monotonic()
        try:
          decoded = decode_record(packet)
          sequence = int(decoded["sequence"])
          if sequence in seen_sequences:
            duplicate_records += 1
            writer.write({"event": "duplicate_record", "attempt": attempt, **decoded})
            # The original JSONL write completed in an earlier connection; an
            # ACK may have been lost with that link, so acknowledge the retry.
            acknowledgements.put_nowait(sequence)
            return
          writer.write(
              {
                  "event": "measurement",
                  "attempt": attempt,
                  "recovered_after_disconnect": recovered_connection,
                  "algorithm": algorithm,
                  **decoded,
              }
          )
          seen_sequences.add(sequence)
          received_records += 1
          if decoded["outcome"] == "accepted":
            accepted_records += 1
          if recovered_connection:
            recovered_records += 1
          # JsonlWriter.write() fsyncs before this queue entry is visible to
          # the ACK worker. The watch will keep the front record until this
          # write-with-response succeeds.
          acknowledgements.put_nowait(sequence)
        except OSError:
          # Retain the FIFO front on a write/fsync failure. Retry the link and
          # durably write this sequence before treating it as a duplicate.
          acknowledgement_failed.set()
          disconnected.set()
        except Exception as error:  # Do not let a malformed test packet kill BlueZ callbacks.
          writer.write({"event": "decode_error", "attempt": attempt, "packet_hex": packet.hex(), "error": str(error)})

      try:
        writer.write({"event": "connect_attempt", "attempt": attempt})
        client = BleakClient(
            bluez_device(address, adapter),
            disconnected_callback=make_disconnect_callback(attempt, intentional, loss_logged, disconnected, writer, on_loss),
        )
        await client.connect(timeout=min(20.0, remaining_recovery_seconds))
        connected = True
        ever_connected = True
        writer.write({"event": "connected", "attempt": attempt})
        revision = bytes(await client.read_gatt_char("00002a26-0000-1000-8000-00805f9b34fb")).decode().rstrip("\x00")
        writer.write({"event": "firmware_revision", "revision": revision, "attempt": attempt})
        if revision == "1.16.14" and not provenance:
          writer.write({"event": "missing_candidate_provenance", "revision": revision})
          return 1
        if provenance and revision != provenance["source"]["version"]:
          writer.write({"event": "candidate_version_mismatch", "revision": revision})
          return 1

        acknowledgement_task = asyncio.create_task(
            acknowledge_records(client, acknowledgements, writer, attempt, disconnected, acknowledgement_failed)
        )

        await client.start_notify(STUDY_RECORD, on_record)
        subscribed = True
        writer.write({"event": "indications_subscribed", "attempt": attempt})

        target_elapsed = monotonic() >= collection_deadline
        if not study_started:
          if target_elapsed:
            mark_target_elapsed("collection_never_started")
            return 1
          await client.write_gatt_char(STUDY_CONTROL, make_study_start(duration_seconds), response=True)
          study_started = True
          writer.write({"event": "study_started", "attempt": attempt})
        else:
          # The watch intentionally does not drain merely because BlueZ
          # updated the CCCD. This request happens only after the callback and
          # durable-ACK worker are ready for recovered indications.
          await client.write_gatt_char(STUDY_CONTROL, STUDY_FLUSH, response=True)
          # A FLUSH can be the first operation after a slow reconnect.  The
          # quiet period must begin at this acknowledged request, not at the
          # start of the connection attempt, otherwise the host can decide
          # that an already-buffered FIFO is empty before its first indication
          # reaches the callback.
          last_record_at["value"] = monotonic()
          writer.write({"event": "study_flush_requested", "attempt": attempt})

        if target_elapsed:
          mark_target_elapsed("reconnected_for_drain")
          drained = await wait_for_durable_drain(acknowledgements, last_record_at, acknowledgement_failed)
          writer.write({"event": "soft_end_drain", "attempt": attempt, "drained": drained})
          if drained:
            await client.write_gatt_char(STUDY_CONTROL, STUDY_STOP, response=True)
            study_started = False
            collection_complete = True
            writer.write({"event": "study_stopped", "attempt": attempt})
            return 0
          # Keep the study active. The finally block releases this damaged
          # connection and the next attempt will subscribe and FLUSH again.
          continue

        try:
          await asyncio.wait_for(disconnected.wait(), timeout=max(0.0, collection_deadline - monotonic()))
        except asyncio.TimeoutError:
          mark_target_elapsed("connected_at_target")
          drained = await wait_for_durable_drain(acknowledgements, last_record_at, acknowledgement_failed)
          writer.write({"event": "soft_end_drain", "attempt": attempt, "drained": drained})
          if drained:
            await client.write_gatt_char(STUDY_CONTROL, STUDY_STOP, response=True)
            study_started = False
            collection_complete = True
            writer.write({"event": "study_stopped", "attempt": attempt})
            return 0
      except Exception as error:
        event = "subscribe_error" if connected else "connect_error"
        writer.write({"event": event, "attempt": attempt, "error": f"{type(error).__name__}: {error}"})
      finally:
        intentional["value"] = True
        if client is not None and client.is_connected:
          if subscribed:
            try:
              await client.stop_notify(STUDY_RECORD)
              with contextlib.suppress(OSError):
                writer.write({"event": "indications_unsubscribed", "attempt": attempt})
            except Exception as error:
              with contextlib.suppress(OSError):
                writer.write({"event": "stop_notify_error", "attempt": attempt, "error": f"{type(error).__name__}: {error}"})
          try:
            await client.disconnect()
            with contextlib.suppress(OSError):
              writer.write({"event": "disconnected", "attempt": attempt})
          except Exception as error:
            with contextlib.suppress(OSError):
              writer.write({"event": "disconnect_error", "attempt": attempt, "error": f"{type(error).__name__}: {error}"})
        if acknowledgement_task is not None:
          acknowledgement_task.cancel()
          with contextlib.suppress(asyncio.CancelledError):
            await acknowledgement_task

      remaining_recovery_seconds = recovery_deadline - monotonic()
      if remaining_recovery_seconds > 0:
        retry_delay = min(RECONNECT_DELAY_SECONDS, remaining_recovery_seconds)
        writer.write({"event": "reconnect_wait", "seconds": round(retry_delay, 3)})
        await asyncio.sleep(retry_delay)
    return 0 if collection_complete else 1
  finally:
    try:
      writer.write(
          {
              "event": "session_end",
              "elapsed_seconds": round(monotonic() - started, 3),
              "received_records": received_records,
              "accepted_records": accepted_records,
              "recovered_records": recovered_records,
              "duplicate_records": duplicate_records,
              "connection_attempts": connection_attempts,
              "connection_losses": connection_losses,
              "target_duration_seconds": duration_seconds,
              "return_grace_seconds": return_grace_seconds,
              "collection_complete": collection_complete,
              "recovery_grace_expired": not collection_complete and monotonic() >= recovery_deadline,
          }
      )
    finally:
      writer.close()


def parse_args() -> argparse.Namespace:
  parser = argparse.ArgumentParser(description=__doc__)
  subcommands = parser.add_subparsers(dest="command", required=True)
  record_parser = subcommands.add_parser("record", help="record one bounded temporary study session")
  record_parser.add_argument("--address", required=True, help="existing BlueZ-paired device address")
  record_parser.add_argument("--adapter", default="hci0", help="BlueZ adapter that owns the paired device")
  record_parser.add_argument("--duration", type=int, required=True, help="bounded recording duration in seconds")
  record_parser.add_argument(
      "--return-grace",
      type=int,
      default=DEFAULT_RETURN_GRACE_SECONDS,
      help="seconds to keep reconnecting after the target duration (default: 900)",
  )
  record_parser.add_argument("--out", type=Path, required=True, help="new JSONL output path")
  record_parser.add_argument("--label", required=True, help="human-readable session label")
  record_parser.add_argument("--algorithm", required=True, choices=("baseline", "ppgv2"), help="firmware estimator under test")
  record_parser.add_argument("--study-provenance", type=Path, help="verified study build provenance")
  return parser.parse_args()


def main() -> int:
  args = parse_args()
  if not 0 < args.duration <= MAX_STUDY_CAPTURE_SECONDS:
    print(f"--duration must be between 1 and {MAX_STUDY_CAPTURE_SECONDS} seconds", file=sys.stderr)
    return 2
  if args.return_grace < 0:
    print("--return-grace must be zero or positive", file=sys.stderr)
    return 2
  provenance = None
  if args.study_provenance:
    provenance = json.loads(args.study_provenance.read_text())
    if (provenance.get("profile") != "study" or args.algorithm != "baseline" or
        provenance.get("acquisition_policy") != "baseline-fresh3-v1" or
        not provenance.get("source", {}).get("head") or not provenance["source"].get("version")):
      raise SystemExit("Expected baseline study candidate provenance with source identity and acquisition policy.")
  return asyncio.run(
      record(args.address, args.adapter, args.duration, args.return_grace, args.out, args.label, args.algorithm, provenance)
  )


if __name__ == "__main__":
  raise SystemExit(main())
