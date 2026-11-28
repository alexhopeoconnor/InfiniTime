#!/usr/bin/env python3
"""Record manual pulse counts and real interval timing beside one recording.

This is a host-side note-taking helper. It does not import a Bluetooth stack,
open a device, or inspect the recording's payload. Durations use a monotonic
clock; the UTC timestamps are read separately from the host wall clock.

Each attempted interval is appended to <recording>.manual-counts.json. The
sidecar is written through an exclusive lock and an atomic same-directory
replace, so an existing count list is preserved and a malformed or unrelated
sidecar is never overwritten.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
from datetime import datetime, timedelta, timezone
import fcntl
import json
import math
import os
from pathlib import Path
import select
import sys
import tempfile
import time
from typing import Callable, TextIO


SIDECAR_SUFFIX = ".manual-counts.json"
SCHEMA = "elixirtime-manual-counts"
SCHEMA_VERSION = 1
MAX_BEATS = 1000


class ManualCountError(Exception):
  """A user-facing failure that must not be hidden by a traceback."""


@dataclass(frozen=True)
class Interval:
  started_utc: datetime
  ended_utc: datetime
  started_monotonic: float
  ended_monotonic: float
  scheduled_seconds: float
  status: str

  @property
  def elapsed_seconds(self) -> float:
    return round(self.ended_monotonic - self.started_monotonic, 6)


def utc_text(value: datetime) -> str:
  return value.astimezone(timezone.utc).isoformat(timespec="microseconds").replace("+00:00", "Z")


def countdown(
    seconds: float,
    *,
    clock: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
    utc_now: Callable[[], datetime] = lambda: datetime.now(timezone.utc),
    poll: Callable[[], str | None] | None = None,
    say: Callable[[str], None] = print,
) -> Interval:
  """Run one countdown and return the measured interval.

  ``poll`` may return ``"skip"`` or ``"cancel"``. The end is always read from
  the clock after the loop; it is never copied from the intended deadline.
  """
  started_monotonic = clock()
  started_utc = utc_now()
  deadline = started_monotonic + seconds
  status = "completed"
  say(f"START: count beats for {seconds:g}s now.")
  last_whole_second: int | None = None

  while True:
    now = clock()
    remaining = deadline - now
    if remaining <= 0:
      break
    whole_second = int(math.ceil(remaining))
    if whole_second != last_whole_second:
      say(f"{whole_second:2d}s remaining")
      last_whole_second = whole_second
    command = poll() if poll is not None else None
    if command == "skip":
      status = "skipped"
      break
    if command == "cancel":
      status = "cancelled"
      break
    sleep(min(0.1, remaining))

  ended_monotonic = clock()
  ended_utc = utc_now()
  elapsed = round(ended_monotonic - started_monotonic, 6)
  say(f"STOP: {status} after {elapsed:.3f}s actual elapsed.")
  return Interval(
      started_utc=started_utc,
      ended_utc=ended_utc,
      started_monotonic=started_monotonic,
      ended_monotonic=ended_monotonic,
      scheduled_seconds=float(seconds),
      status=status,
  )


class KeyboardPoller:
  """Non-blocking line poller for the countdown.

  Input is only polled for an interactive terminal so a piped answer intended
  for the post-count prompt is not consumed early.
  """

  def __init__(self, stream: TextIO):
    self.stream = stream
    self.enabled = bool(getattr(stream, "isatty", lambda: False)())

  def __call__(self) -> str | None:
    if not self.enabled:
      return None
    readable, _, _ = select.select([self.stream], [], [], 0)
    if not readable:
      return None
    line = self.stream.readline()
    if line == "":
      return "cancel"
    command = line.strip().lower()
    if command in {"s", "skip"}:
      return "skip"
    if command in {"c", "cancel", "q", "quit"}:
      return "cancel"
    return None


def parse_seconds(value: str) -> float:
  try:
    seconds = float(value)
  except ValueError as error:
    raise argparse.ArgumentTypeError("seconds must be a number") from error
  if not (0 < seconds <= 24 * 60 * 60):
    raise argparse.ArgumentTypeError("seconds must be greater than 0 and at most 86400")
  return seconds


def parse_counts(value: str) -> int:
  try:
    counts = int(value, 10)
  except ValueError as error:
    raise argparse.ArgumentTypeError("counts must be an integer") from error
  if counts < 1:
    raise argparse.ArgumentTypeError("counts must be at least 1")
  return counts


def resolve_recording(value: str) -> Path:
  path = Path(value).expanduser()
  try:
    path = path.resolve(strict=True)
  except OSError as error:
    raise ManualCountError(f"recording does not exist: {value}") from error
  if not path.is_file():
    raise ManualCountError(f"recording is not a regular file: {path}")
  try:
    with path.open("rb"):
      pass
  except OSError as error:
    raise ManualCountError(f"recording is not readable: {path}: {error}") from error
  return path


def sidecar_path(recording: Path) -> Path:
  return recording.with_name(recording.name + SIDECAR_SUFFIX)


def empty_sidecar(recording: Path) -> dict:
  return {
      "schema": SCHEMA,
      "schema_version": SCHEMA_VERSION,
      "recording": str(recording),
      "counts": [],
  }


def load_sidecar(path: Path, recording: Path) -> dict:
  if not path.exists():
    return empty_sidecar(recording)
  try:
    data = json.loads(path.read_text(encoding="utf-8"))
  except (OSError, UnicodeError, json.JSONDecodeError) as error:
    raise ManualCountError(f"refusing unreadable sidecar {path}: {error}") from error
  if not isinstance(data, dict):
    raise ManualCountError(f"refusing sidecar without an object root: {path}")
  if data.get("schema") != SCHEMA or data.get("schema_version") != SCHEMA_VERSION:
    raise ManualCountError(f"refusing sidecar with an unknown schema: {path}")
  if data.get("recording") != str(recording):
    raise ManualCountError(
        f"refusing sidecar for a different recording: {path}\n"
        f"  sidecar: {data.get('recording')!r}\n  requested: {str(recording)!r}"
    )
  counts = data.get("counts")
  if not isinstance(counts, list):
    raise ManualCountError(f"refusing sidecar without a counts list: {path}")
  sequences: set[int] = set()
  for entry in counts:
    if not isinstance(entry, dict):
      raise ManualCountError(f"refusing sidecar with a non-object count: {path}")
    sequence = entry.get("sequence")
    if not isinstance(sequence, int) or sequence < 1 or sequence in sequences:
      raise ManualCountError(f"refusing sidecar with an invalid or duplicate sequence: {path}")
    sequences.add(sequence)
  return data


def write_sidecar(path: Path, recording: Path, counts: list[dict]) -> None:
  """Append under an exclusive lock, then atomically replace the sidecar."""
  path.parent.mkdir(parents=True, exist_ok=True)
  lock_path = path.with_name(path.name + ".lock")
  lock_fd = os.open(lock_path, os.O_RDWR | os.O_CREAT, 0o600)
  try:
    try:
      fcntl.flock(lock_fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError as error:
      raise ManualCountError(f"another manual count is writing {path}") from error

    current = load_sidecar(path, recording)
    current_counts = current["counts"]
    if counts[: len(current_counts)] != current_counts:
      raise ManualCountError("refusing to replace sidecar data that changed while counting")

    merged = list(current_counts)
    known = {entry["sequence"] for entry in merged}
    for entry in counts[len(current_counts) :]:
      if entry["sequence"] in known:
        raise ManualCountError(f"refusing duplicate count sequence {entry['sequence']}")
      merged.append(entry)
      known.add(entry["sequence"])

    document = {
        "schema": SCHEMA,
        "schema_version": SCHEMA_VERSION,
        "recording": str(recording),
        "counts": merged,
    }
    payload = json.dumps(document, indent=2, sort_keys=True) + "\n"
    fd, temporary = tempfile.mkstemp(
        prefix=f".{path.name}.", suffix=".tmp", dir=str(path.parent)
    )
    try:
      os.fchmod(fd, 0o600)
      with os.fdopen(fd, "w", encoding="utf-8") as stream:
        stream.write(payload)
        stream.flush()
        os.fsync(stream.fileno())
      os.replace(temporary, path)
      directory_fd = os.open(path.parent, os.O_RDONLY)
      try:
        os.fsync(directory_fd)
      finally:
        os.close(directory_fd)
    except BaseException:
      try:
        os.unlink(temporary)
      except FileNotFoundError:
        pass
      raise
  finally:
    os.close(lock_fd)


def beats_to_bpm(beats: int, elapsed_seconds: float) -> float:
  if elapsed_seconds <= 0:
    raise ManualCountError("cannot compute BPM from a non-positive interval")
  return round(beats * 60.0 / elapsed_seconds, 2)


def ask_beats(
    stream: TextIO, say: Callable[[str], None], elapsed_seconds: float
) -> tuple[int | None, str]:
  while True:
    say(
        f"Beats counted over {elapsed_seconds:.3f}s "
        "(integer, blank to skip, c to cancel):"
    )
    line = stream.readline()
    if line == "":
      return None, "cancelled"
    text = line.strip()
    if text == "":
      return None, "skipped"
    if text.lower() in {"c", "cancel", "q", "quit"}:
      return None, "cancelled"
    try:
      value = int(text, 10)
    except ValueError:
      say("Enter a whole-number beat count, blank, or c.")
      continue
    if not (0 < value <= MAX_BEATS):
      say(f"Enter a beat count between 1 and {MAX_BEATS}, blank, or c.")
      continue
    return value, "completed"


def record_interval(
    recording: Path,
    sequence: int,
    interval: Interval,
    beats: int | None,
    bpm: float | None,
    session_counts: list[dict],
    prior_counts: list[dict],
    *,
    status: str | None = None,
) -> dict:
  entry = {
      "sequence": sequence,
      "started_utc": utc_text(interval.started_utc),
      "ended_utc": utc_text(interval.ended_utc),
      "elapsed_seconds": interval.elapsed_seconds,
      "scheduled_seconds": interval.scheduled_seconds,
      "status": status or interval.status,
      "beats": beats,
      "bpm": bpm,
  }
  session_counts.append(entry)
  write_sidecar(sidecar_path(recording), recording, prior_counts + session_counts)
  return entry


def run_session(
    recording: Path,
    seconds: float,
    counts: int,
    *,
    stream: TextIO = sys.stdin,
    say: Callable[[str], None] = print,
    clock: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
    utc_now: Callable[[], datetime] = lambda: datetime.now(timezone.utc),
) -> int:
  path = sidecar_path(recording)
  # Validate before prompting or starting a countdown.
  existing = load_sidecar(path, recording)
  prior_counts = existing["counts"]
  next_sequence = max((entry["sequence"] for entry in prior_counts), default=0) + 1
  session_counts: list[dict] = []
  poller = KeyboardPoller(stream)

  say(f"Recording: {recording}")
  say(f"Sidecar:   {path}")
  say(f"Intervals: {counts} x {seconds:g}s")
  say("Count raw beats, not BPM. BPM is computed from the measured interval.")
  say("During a countdown type s and Enter to skip, or c and Enter to cancel.")
  say("Timing note: durations are monotonic; UTC start/end are separate host clock reads.")
  interactive_start = bool(getattr(stream, "isatty", lambda: False)())

  completed = 0
  try:
    for index in range(1, counts + 1):
      if interactive_start:
        say(f"Count {index}/{counts} ready. Press Enter to start, c and Enter to cancel.")
        line = stream.readline()
        if line == "" or line.strip().lower() in {"c", "cancel", "q", "quit"}:
          say("Session cancelled before the countdown started.")
          break
      say(f"Count {index}/{counts}: counting now.")
      interval = countdown(
          seconds, clock=clock, sleep=sleep, utc_now=utc_now, poll=poller, say=say
      )
      if interval.status == "cancelled":
        record_interval(
            recording, next_sequence, interval, None, None, session_counts, prior_counts
        )
        say("Count cancelled; partial interval recorded.")
        break

      beats: int | None = None
      bpm: float | None = None
      status = interval.status
      if status == "completed":
        beats, status = ask_beats(stream, say, interval.elapsed_seconds)
        if status == "completed" and beats is not None:
          bpm = beats_to_bpm(beats, interval.elapsed_seconds)
      if status == "cancelled":
        record_interval(
            recording,
            next_sequence,
            interval,
            None,
            None,
            session_counts,
            prior_counts,
            status=status,
        )
        say("Count cancelled; interval recorded without a beat count.")
        break

      entry = record_interval(
          recording,
          next_sequence,
          interval,
          beats,
          bpm,
          session_counts,
          prior_counts,
          status=status,
      )
      next_sequence += 1
      if status == "skipped":
        say(f"Interval {index} skipped; actual interval {entry['elapsed_seconds']:.3f}s recorded.")
      else:
        completed += 1
        say(
            f"Interval {index}: {beats} beats over {entry['elapsed_seconds']:.3f}s "
            f"= {bpm:.2f} bpm (actual elapsed)."
        )
  except KeyboardInterrupt:
    say("Cancelled by keyboard interrupt.")
    return 1

  say(f"Recorded {len(session_counts)} interval(s); {completed} with a beat count.")
  say(f"Sidecar: {path}")
  return 0


def build_parser() -> argparse.ArgumentParser:
  parser = argparse.ArgumentParser(
      description=(
          "Record manual raw-beat counts beside an existing HR-study recording. "
          "This tool never accesses Bluetooth and never reads the recording payload. "
          "BPM is computed as beats * 60 / actual monotonic interval."
      ),
      epilog=(
          "TIMING AND CANCELLATION\n"
          "  * Countdown duration is measured with time.monotonic(), so a host clock\n"
          "    adjustment cannot change how long the interval runs.\n"
          "  * started_utc and ended_utc are separate datetime.now(timezone.utc)\n"
          "    reads. The UTC pair and the monotonic pair are sampled at slightly\n"
          "    different instants, so their alignment has a small, unmeasured\n"
          "    sampling uncertainty. A host clock jump also makes UTC intervals\n"
          "    disagree with the monotonic elapsed_seconds; the latter is the\n"
          "    measured duration used for comparison.\n"
          "  * ended_utc is measured when the countdown or cancellation is processed,\n"
          "    never the intended deadline. Scheduling delay, a skipped interval, a\n"
          "    cancel, or a terminal keypress can all make it later or earlier than\n"
          "    started_utc + scheduled_seconds; both fields are recorded as observed.\n"
          "  * Skipped and cancelled intervals are retained with status, beats=null,\n"
          "    and bpm=null.\n\n"
          "SIDECAR\n"
          "  Counts are appended to <recording>.manual-counts.json through an\n"
          "  exclusive lock and an atomic replace. Prior counts are preserved; an\n"
          "  unreadable, unrelated, or malformed sidecar is refused, not replaced.\n"
      ),
      formatter_class=argparse.RawDescriptionHelpFormatter,
  )
  parser.add_argument("--recording", required=True, help="existing HR-study JSONL recording")
  parser.add_argument(
      "--seconds",
      type=parse_seconds,
      default=30.0,
      help="duration of each interval in seconds (default: 30)",
  )
  parser.add_argument(
      "--counts",
      type=parse_counts,
      default=1,
      help="number of intervals to count in this invocation (default: 1)",
  )
  return parser


def main(argv: list[str] | None = None) -> int:
  parser = build_parser()
  args = parser.parse_args(argv)
  try:
    recording = resolve_recording(args.recording)
    return run_session(recording, args.seconds, args.counts)
  except ManualCountError as error:
    print(f"manual-count: {error}", file=sys.stderr)
    return 1


if __name__ == "__main__":
  raise SystemExit(main())
