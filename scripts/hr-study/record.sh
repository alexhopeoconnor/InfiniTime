#!/usr/bin/env bash
# Start one bounded ElixirTime HR-study recording session.
set -euo pipefail

readonly script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
readonly repository_root="$(cd -- "$script_dir/../.." && pwd)"
readonly image="elixir-hr-study:local"
readonly default_duration=720
readonly default_return_grace=900
readonly max_capture_duration=2700
readonly itd_config_source="$repository_root/doc/itd-dfu-only.toml"

# shellcheck source=../local-env.sh
source "$repository_root/scripts/local-env.sh"

address=""
address_from_cli=false
duration="$default_duration"
return_grace="$default_return_grace"
label=""
algorithm="baseline"
provenance=""
provenance_mount=()
provenance_args=()
synchronize_time=true
itd_pid=""
itd_socket_settled=false

usage() {
  cat <<'EOF'
Usage: record.sh --label NAME [--algorithm baseline|ppgv2] [--address BLE_ADDRESS]
                 [--study-provenance FILE] [--duration SECONDS] [--return-grace SECONDS] [--no-sync-time]

Records one bounded temporary HR-study session from an already-paired PineTime.
It neither scans nor pairs and it never opens a network listener. By default it
performs one explicit clock sync through the DFU-only temporary itd daemon,
stops that daemon, then starts the Docker-only BLE logger.

Supply the paired watch address with --address or ELIXIR_HR_ADDRESS. Keep the
actual device address in your local environment, outside version control.
Command-line options override the inherited environment, which overrides the
ignored repository-root .env.local file; see .env.example. That file is literal
KEY=VALUE data and is never executed. The address is validated before any
Bluetooth operation.

Recordings default to $HOME/Documents/dev-share/pinetime/study-sessions.
Set ELIXIR_HR_DATA_DIR to use another private output directory. The launcher
checks this directory before connecting or synchronising the watch clock.

The requested duration is an on-watch capture lease, capped at 2700 seconds
(45 minutes) to protect the 128-record RAM FIFO. If the watch is out of range
when that lease ends, it retains the completed records but stops adding more.
The logger keeps retrying for its return-grace window (default: 900 seconds),
then flushes and stops the retained study when the watch returns.
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --address)
      address="$2"
      address_from_cli=true
      shift 2
      ;;
    --duration)
      duration="$2"
      shift 2
      ;;
    --return-grace)
      return_grace="$2"
      shift 2
      ;;
    --label)
      label="$2"
      shift 2
      ;;
    --study-provenance)
      provenance="$2"
      shift 2
      ;;
    --algorithm)
      algorithm="$2"
      shift 2
      ;;
    --no-sync-time)
      synchronize_time=false
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      usage >&2
      exit 2
      ;;
  esac
done

[[ "$duration" =~ ^[1-9][0-9]*$ ]] || { echo "duration must be a positive integer" >&2; exit 2; }
(( duration <= max_capture_duration )) || { echo "duration must be at most $max_capture_duration seconds (45 minutes)" >&2; exit 2; }
[[ "$return_grace" =~ ^[0-9]+$ ]] || { echo "return-grace must be zero or a positive integer" >&2; exit 2; }
[[ "$label" =~ ^[A-Za-z0-9][A-Za-z0-9._-]*$ ]] || { echo "label must use letters, numbers, dots, underscores, or hyphens" >&2; exit 2; }
[[ "$algorithm" == "baseline" || "$algorithm" == "ppgv2" ]] || { echo "algorithm must be baseline or ppgv2" >&2; exit 2; }

if ! elixir_load_local_env "$repository_root"; then
  exit 1
fi
if [[ "$address_from_cli" == false ]]; then
  address="${ELIXIR_HR_ADDRESS:-}"
fi
readonly itd_run_dir="${ELIXIR_ITD_RUN_DIR:-/tmp/elixir-itd}"
readonly itd_config_dir="${ELIXIR_ITD_CONFIG_DIR:-/tmp/elixir-itd-config}"
readonly itd_bin="$itd_run_dir/itd"
readonly itctl_bin="$itd_run_dir/itctl"
readonly itd_socket="$itd_run_dir/itd.sock"

[[ "$address" =~ ^([[:xdigit:]]{2}:){5}[[:xdigit:]]{2}$ ]] || { echo "address must be a Bluetooth MAC address" >&2; exit 2; }

ensure_private_directory() {
  local directory="$1"
  mkdir -p -m 700 -- "$directory"
  [[ -O "$directory" && "$(stat -Lc '%a' -- "$directory")" == 700 ]] || {
    echo "Study directories must be owned by the current user with mode 0700. Choose a private ELIXIR_HR_DATA_DIR: $directory" >&2
    exit 1
  }
}

prepare_data_directory() {
  local pinetime_dir="$HOME/Documents/dev-share/pinetime"
  local probe
  data_dir="${ELIXIR_HR_DATA_DIR:-$pinetime_dir/study-sessions}"
  umask 077

  # Docker --mount uses CSV fields; reject names it cannot represent here.
  [[ "$data_dir" != *[,$'\n\r"']* ]] || {
    echo "Study output paths cannot contain commas, double quotes, or newlines." >&2
    exit 2
  }
  if [[ -z "${ELIXIR_HR_DATA_DIR:-}" ]]; then
    ensure_private_directory "$pinetime_dir"
  fi
  ensure_private_directory "$data_dir"
  data_dir="$(cd -- "$data_dir" && pwd -P)"
  [[ "$data_dir" != *[,$'\n\r"']* ]] || {
    echo "The resolved study output path cannot contain commas, double quotes, or newlines." >&2
    exit 2
  }
  # A real write also catches read-only mounts before the watch clock changes.
  probe="$(mktemp "$data_dir/.write-check.XXXXXX")"
  rm -- "$probe"
  readonly data_dir
}

stop_time_sync_daemon() {
  if [[ -n "$itd_pid" ]] && kill -0 "$itd_pid" 2>/dev/null; then
    kill -INT "$itd_pid" 2>/dev/null || true
    wait "$itd_pid" 2>/dev/null || true
  fi
  itd_pid=""
  rm -f "$itd_socket"
}

synchronize_watch_time() {
  [[ -x "$itd_bin" && -x "$itctl_bin" ]] || {
    echo "Missing vetted itd/itctl binaries in $itd_run_dir. Run scripts/hr-study/prepare-helper.sh; if the cache is missing, run scripts/itd/build.sh first." >&2
    exit 1
  }
  [[ -f "$itd_config_source" ]] || {
    echo "Missing DFU-only itd configuration: $itd_config_source" >&2
    exit 1
  }

  mkdir -p "$itd_run_dir" "$itd_config_dir/itd"
  cp "$itd_config_source" "$itd_config_dir/itd/itd.toml"
  rm -f "$itd_socket"

  echo "Synchronising PineTime clock, then releasing itd before the recorder connects."
  ELIXIR_DFU_ONLY=1 XDG_CONFIG_HOME="$itd_config_dir" "$itd_bin" >"$itd_run_dir/hr-study-itd.log" 2>&1 &
  itd_pid=$!

  for _ in {1..60}; do
    if [[ -S "$itd_socket" && "$itd_socket_settled" == false ]]; then
      # ITD creates its local socket before the peripheral's GATT discovery
      # finishes. Probing Device Information immediately can make this
      # one-shot DFU-only daemon exit with a missing-characteristic error.
      sleep 3
      itd_socket_settled=true
    fi
    if [[ -S "$itd_socket" ]] && XDG_CONFIG_HOME="$itd_config_dir" "$itctl_bin" --socket-path "$itd_socket" firmware version; then
      XDG_CONFIG_HOME="$itd_config_dir" "$itctl_bin" --socket-path "$itd_socket" set time now
      stop_time_sync_daemon
      return
    fi
    if ! kill -0 "$itd_pid" 2>/dev/null; then
      echo "DFU-only itd stopped before the PineTime connected; see $itd_run_dir/hr-study-itd.log" >&2
      exit 1
    fi
    sleep 0.5
  done

  echo "Timed out waiting for the paired PineTime; see $itd_run_dir/hr-study-itd.log" >&2
  exit 1
}

if [[ -n "$provenance" ]]; then
  provenance="$(realpath -e -- "$provenance")"
  [[ -f "$provenance" && -r "$provenance" && "$provenance" != *[,$'\n\r"']* ]] || { echo "Invalid study provenance path" >&2; exit 2; }
  provenance_mount=(--mount "type=bind,src=$provenance,dst=/candidate.json,readonly")
  provenance_args=(--study-provenance /candidate.json)
fi
prepare_data_directory

trap stop_time_sync_daemon EXIT INT TERM

if [[ "$synchronize_time" == true ]]; then
  synchronize_watch_time
fi

if ! docker image inspect "$image" >/dev/null 2>&1; then
  echo "Building $image. Dependencies download only during this explicit image build; runtime networking is disabled."
  docker build --tag "$image" "$script_dir"
fi

output="$data_dir/${label}-$(date -u +%Y%m%dT%H%M%SZ).jsonl"

if ! docker run --rm --init \
  --network=none \
  --read-only \
  --cap-drop=ALL \
  --security-opt=no-new-privileges \
  --security-opt=apparmor=unconfined \
  --user "$(id -u):$(id -g)" \
  --tmpfs /tmp:rw,noexec,nosuid,nodev,size=16m \
  --mount type=bind,src=/run/dbus/system_bus_socket,dst=/run/dbus/system_bus_socket,readonly \
  --mount type=bind,src="$data_dir",dst=/out \
  --mount type=bind,src="$script_dir/ble_hr_logger.py",dst=/app/ble_hr_logger.py,readonly \
  "${provenance_mount[@]}" \
  "$image" record \
  "${provenance_args[@]}" \
  --address "$address" \
  --duration "$duration" \
  --return-grace "$return_grace" \
  --out "/out/$(basename -- "$output")" \
  --label "$label" \
  --algorithm "$algorithm"; then
  echo "Study did not reconnect and stop within its return-grace window. Data: $output" >&2
  exit 1
fi

echo "Study data: $output"
