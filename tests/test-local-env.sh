#!/usr/bin/env bash
# Offline checks for the literal repository-root .env.local loader, entrypoint
# precedence, temporary helper directories, build identity, and private-file
# ignore guards. No Docker, Bluetooth, network, or real .env.local is used.
set -euo pipefail

readonly script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
readonly repo_root="$(cd -- "$script_dir/.." && pwd)"
readonly loader="$repo_root/scripts/local-env.sh"
readonly record_script="$repo_root/scripts/hr-study/record.sh"
readonly prepare_script="$repo_root/scripts/hr-study/prepare-helper.sh"
readonly prepared_script="$repo_root/scripts/hr-study/record-prepared.sh"
readonly itd_build_script="$repo_root/scripts/itd/build.sh"

readonly tmp_root="$(mktemp -d "${TMPDIR:-/tmp}/elixir-local-env.XXXXXX")"
readonly test_home="$tmp_root/home"
readonly fake_bin="$tmp_root/bin"
readonly marker="$tmp_root/executed-marker"
mkdir -p "$test_home" "$fake_bin"

cleanup() {
  rm -rf -- "$tmp_root"
}
trap cleanup EXIT

fail() {
  printf 'test-local-env: %s\n' "$*" >&2
  exit 1
}

expect_contains() {
  local file="$1" needle="$2"
  grep -Fq -- "$needle" "$file" || fail "missing '$needle' in $file"
}

expect_not_contains() {
  local file="$1" needle="$2"
  if grep -Fq -- "$needle" "$file"; then
    fail "unexpected '$needle' in $file"
  fi
}

expect_file_mode() {
  local path="$1" mode="$2"
  [[ -e "$path" ]] || fail "missing $path"
  [[ "$(stat -Lc '%a' -- "$path")" == "$mode" ]] || fail "$path is not mode $mode"
}

write_env() {
  local root="$1"
  shift
  printf '%s\n' "$@" >"$root/.env.local"
  chmod 600 "$root/.env.local"
}

readonly probe_script="$tmp_root/probe.sh"
cat >"$probe_script" <<'PROBE'
set -euo pipefail
source "$1"
elixir_load_local_env "$2"
for key in \
  ELIXIR_HR_ADDRESS \
  ELIXIR_HR_DATA_DIR \
  ELIXIR_ITD_CACHE_DIR \
  ELIXIR_ITD_CONFIG_DIR \
  ELIXIR_ITD_RUN_DIR; do
  if [[ -n "${!key+x}" ]]; then
    printf '%s=<%s>\n' "$key" "${!key}"
  else
    printf '%s=<unset>\n' "$key"
  fi
done
bash -c 'printf "exported=<%s>\n" "${ELIXIR_HR_DATA_DIR-}"'
PROBE

loader_probe() {
  local root="$1"
  shift
  env -i PATH="$PATH" HOME="$test_home" TMPDIR="$tmp_root" "$@" \
    bash "$probe_script" "$loader" "$root"
}

run_expect_failure() {
  local out="$1" err="$2"
  shift 2
  if "$@" >"$out" 2>"$err"; then
    fail "command unexpectedly succeeded: $*"
  fi
}

make_fake_repo() {
  local root="$1"
  mkdir -p "$root/scripts/hr-study" "$root/scripts/itd" "$root/doc"
  cp "$loader" "$root/scripts/local-env.sh"
  cp "$record_script" "$root/scripts/hr-study/record.sh"
  cp "$prepare_script" "$root/scripts/hr-study/prepare-helper.sh"
  cp "$prepared_script" "$root/scripts/hr-study/record-prepared.sh"
  cp "$repo_root/scripts/itd/source.lock" "$root/scripts/itd/source.lock"
  cp "$itd_build_script" "$root/scripts/itd/build.sh"
  cp "$repo_root/doc/itd-dfu-only.toml" "$root/doc/itd-dfu-only.toml"
}

make_fake_cache() {
  local cache="$1"
  mkdir -p "$cache/builds/test/bin"
  printf '#!/bin/sh\nexit 0\n' >"$cache/builds/test/bin/itd"
  printf '#!/bin/sh\nexit 0\n' >"$cache/builds/test/bin/itctl"
  chmod 700 "$cache/builds/test/bin/itd" "$cache/builds/test/bin/itctl"
  cp "$repo_root/scripts/itd/source.lock" "$cache/builds/test/source.lock"
  (
    cd "$cache/builds/test"
    sha256sum bin/itd bin/itctl source.lock >SHA256SUMS
  )
  ln -s builds/test "$cache/current"
}

test_missing_file_is_a_noop() {
  local root="$tmp_root/no-file" out
  mkdir -p "$root"
  out="$(loader_probe "$root")"
  expect_contains <(printf '%s\n' "$out") 'ELIXIR_HR_ADDRESS=<unset>'
  expect_contains <(printf '%s\n' "$out") 'exported=<>'
  printf 'ok: missing .env.local is a no-op\n'
}

test_literal_values_and_quoting() {
  local root="$tmp_root/quoting" out
  mkdir -p "$root"
  printf '%s\r\n' \
    '# full-line comment' \
    '' \
    "export ELIXIR_HR_ADDRESS='AA:BB:CC:DD:EE:FF'" \
    'ELIXIR_HR_DATA_DIR="/tmp/study data/with spaces"' \
    "ELIXIR_ITD_RUN_DIR='/tmp/itd run'" \
    'ELIXIR_ITD_CONFIG_DIR=/tmp/itd config' \
    'ELIXIR_ITD_CACHE_DIR=/tmp/itd cache#literal' \
    >"$root/.env.local"
  out="$(loader_probe "$root")"
  expect_contains <(printf '%s\n' "$out") 'ELIXIR_HR_ADDRESS=<AA:BB:CC:DD:EE:FF>'
  expect_contains <(printf '%s\n' "$out") 'ELIXIR_HR_DATA_DIR=</tmp/study data/with spaces>'
  expect_contains <(printf '%s\n' "$out") 'ELIXIR_ITD_RUN_DIR=</tmp/itd run>'
  expect_contains <(printf '%s\n' "$out") 'ELIXIR_ITD_CONFIG_DIR=</tmp/itd config>'
  expect_contains <(printf '%s\n' "$out") 'ELIXIR_ITD_CACHE_DIR=</tmp/itd cache#literal>'
  expect_contains <(printf '%s\n' "$out") 'exported=</tmp/study data/with spaces>'
  printf 'ok: literal values, quotes, spaces, CRLF, and export\n'
}

test_environment_wins_over_file() {
  local root="$tmp_root/precedence" out
  mkdir -p "$root"
  write_env "$root" \
    'ELIXIR_HR_ADDRESS=not-a-mac-from-file' \
    'ELIXIR_HR_DATA_DIR=/file/data'
  out="$(loader_probe "$root" \
    ELIXIR_HR_ADDRESS=AA:BB:CC:DD:EE:11 \
    ELIXIR_HR_DATA_DIR=/env/data)"
  expect_contains <(printf '%s\n' "$out") 'ELIXIR_HR_ADDRESS=<AA:BB:CC:DD:EE:11>'
  expect_contains <(printf '%s\n' "$out") 'ELIXIR_HR_DATA_DIR=</env/data>'
  expect_contains <(printf '%s\n' "$out") 'exported=</env/data>'
  printf 'ok: inherited environment wins over the file\n'
}

test_invalid_config_fails_without_leaking_values() {
  local root out err
  local -a cases=(
    'ELIXIR_HR_ADDRESS'
    '1BAD=value'
    "ELIXIR_HR_ADDRESS='unterminated"
    'ELIXIR_BUILDER_IMAGE_ID=supersecret'
    'PATH=/supersecret'
  )
  local case_text
  for case_text in "${cases[@]}"; do
    root="$tmp_root/invalid-$RANDOM"
    mkdir -p "$root"
    printf '%s\n' "$case_text" >"$root/.env.local"
    out="$tmp_root/invalid.out"
    err="$tmp_root/invalid.err"
    run_expect_failure "$out" "$err" loader_probe "$root"
    expect_not_contains "$err" 'supersecret'
    expect_not_contains "$out" 'supersecret'
  done

  root="$tmp_root/invalid-duplicate"
  mkdir -p "$root"
  write_env "$root" 'ELIXIR_HR_ADDRESS=AA:BB:CC:DD:EE:01' 'ELIXIR_HR_ADDRESS=AA:BB:CC:DD:EE:02'
  run_expect_failure "$out" "$err" loader_probe "$root"
  expect_contains "$err" 'duplicate variable: ELIXIR_HR_ADDRESS'

  root="$tmp_root/invalid-directory"
  mkdir -p "$root/.env.local"
  run_expect_failure "$out" "$err" loader_probe "$root"
  expect_contains "$err" 'not a regular file'
  printf 'ok: invalid and unsupported entries fail without leaking values\n'
}

test_malicious_values_are_literal() {
  local root out
  root="$tmp_root/malicious"
  mkdir -p "$root"
  write_env "$root" \
    "ELIXIR_HR_DATA_DIR=\$(touch $marker)" \
    "ELIXIR_ITD_RUN_DIR=\`touch $marker\`" \
    "ELIXIR_HR_ADDRESS=AA:BB:CC:DD:EE:FF; touch $marker" \
    'ELIXIR_ITD_CACHE_DIR=${HOME}'
  out="$(loader_probe "$root")"
  expect_contains <(printf '%s\n' "$out") "ELIXIR_HR_DATA_DIR=<\$(touch $marker)>"
  expect_contains <(printf '%s\n' "$out") 'ELIXIR_ITD_CACHE_DIR=<${HOME}>'
  [[ ! -e "$marker" ]] || fail 'a .env.local value was executed'
  printf 'ok: command substitutions and shell syntax remain literal\n'
}

test_helpers_ignore_the_local_file() {
  local root out err
  root="$tmp_root/help with invalid env"
  make_fake_repo "$root"
  printf '%s\n' 'ELIXIR_HR_ADDRESS' >"$root/.env.local"

  out="$tmp_root/help.out"
  err="$tmp_root/help.err"
  (
    cd "$tmp_root"
    bash "$root/scripts/hr-study/record.sh" --help
    bash "$root/scripts/hr-study/prepare-helper.sh" --help
    bash "$root/scripts/hr-study/record-prepared.sh" --help
    bash "$root/scripts/itd/build.sh" --help
  ) >"$out" 2>"$err"
  expect_contains "$out" 'Usage: record.sh'
  expect_contains "$out" 'Usage: prepare-helper.sh'
  expect_contains "$out" 'Usage: build.sh'
  expect_not_contains "$err" 'local-env:'

  run_expect_failure "$out" "$err" env -i PATH="$PATH" HOME="$test_home" TMPDIR="$tmp_root" \
    bash "$root/scripts/hr-study/record.sh" --label test --algorithm baseline
  expect_contains "$err" 'expected KEY=VALUE'
  printf 'ok: help works from another cwd and does not load an invalid file\n'
}

test_record_precedence_and_paths() {
  local root out err valid env_data file_data data
  valid='AA:BB:CC:DD:EE:22'
  root="$tmp_root/record repo"
  make_fake_repo "$root"
  env_data="$tmp_root/env data/with spaces"
  file_data="$tmp_root/file data/with spaces"

  write_env "$root" \
    'ELIXIR_HR_ADDRESS=not-a-mac-from-file' \
    "ELIXIR_HR_DATA_DIR=$file_data"

  out="$tmp_root/record.out"
  err="$tmp_root/record.err"

  # Inherited environment wins over the file for both address and data dir.
  run_expect_failure "$out" "$err" env -i PATH="$PATH" HOME="$test_home" TMPDIR="$tmp_root" \
    ELIXIR_HR_ADDRESS="$valid" ELIXIR_HR_DATA_DIR="$env_data" \
    ELIXIR_ITD_RUN_DIR="$tmp_root/missing itd" \
    bash "$root/scripts/hr-study/record.sh" --label test --algorithm baseline
  expect_contains "$err" 'Missing vetted itd/itctl binaries'
  expect_not_contains "$err" 'address must be a Bluetooth MAC address'
  [[ -d "$env_data" ]] || fail 'environment data directory was not used'
  [[ ! -e "$file_data" ]] || fail 'file data directory incorrectly won'
  data="$env_data"

  # Command-line address wins over an invalid inherited value and file value.
  write_env "$root" 'ELIXIR_HR_ADDRESS=not-a-mac-from-file'
  run_expect_failure "$out" "$err" env -i PATH="$PATH" HOME="$test_home" TMPDIR="$tmp_root" \
    ELIXIR_HR_ADDRESS=not-a-mac-from-env ELIXIR_HR_DATA_DIR="$env_data" \
    ELIXIR_ITD_RUN_DIR="$tmp_root/missing itd" \
    bash "$root/scripts/hr-study/record.sh" --label test --algorithm baseline --address "$valid"
  expect_contains "$err" 'Missing vetted itd/itctl binaries'
  expect_not_contains "$err" 'address must be a Bluetooth MAC address'

  # File values are used when neither CLI nor the environment supplies them.
  write_env "$root" "ELIXIR_HR_ADDRESS=$valid" "ELIXIR_HR_DATA_DIR=\"$env_data\""
  run_expect_failure "$out" "$err" env -i PATH="$PATH" HOME="$test_home" TMPDIR="$tmp_root" \
    ELIXIR_ITD_RUN_DIR="$tmp_root/missing itd" \
    bash "$root/scripts/hr-study/record.sh" --label test --algorithm baseline
  expect_contains "$err" 'Missing vetted itd/itctl binaries'
  [[ -d "$env_data" ]] || fail 'file data directory was not used'
  if find "$env_data" -maxdepth 1 -name '.write-check.*' -print | grep -q .; then
    fail 'write-check probe was not cleaned up'
  fi

  # A missing address fails before creating the private data directory.
  write_env "$root" "ELIXIR_HR_DATA_DIR=$file_data"
  rm -rf -- "$file_data"
  run_expect_failure "$out" "$err" env -i PATH="$PATH" HOME="$test_home" TMPDIR="$tmp_root" \
    ELIXIR_ITD_RUN_DIR="$tmp_root/missing itd" \
    bash "$root/scripts/hr-study/record.sh" --label test --algorithm baseline
  expect_contains "$err" 'address must be a Bluetooth MAC address'
  [[ ! -e "$file_data" ]] || fail 'data directory was created before address validation'

  # A malicious address value is literal, rejected, and never printed.
  write_env "$root" "ELIXIR_HR_ADDRESS=\$(touch $marker)"
  run_expect_failure "$out" "$err" env -i PATH="$PATH" HOME="$test_home" TMPDIR="$tmp_root" \
    ELIXIR_ITD_RUN_DIR="$tmp_root/missing itd" \
    bash "$root/scripts/hr-study/record.sh" --label test --algorithm baseline
  expect_contains "$err" 'address must be a Bluetooth MAC address'
  expect_not_contains "$err" "$marker"
  [[ ! -e "$marker" ]] || fail 'a malicious address value was executed'
  printf 'ok: CLI > environment > file, spaces, validation, and no execution\n'
}

test_prepare_helper_honors_directories() {
  local root cache run_dir config_dir out err
  root="$tmp_root/prepare repo"
  make_fake_repo "$root"
  cache="$tmp_root/cache with spaces"
  run_dir="$tmp_root/run with spaces"
  config_dir="$tmp_root/config with spaces"
  make_fake_cache "$cache"
  write_env "$root" \
    "ELIXIR_ITD_CACHE_DIR=\"$cache\"" \
    "ELIXIR_ITD_RUN_DIR=\"$run_dir\"" \
    "ELIXIR_ITD_CONFIG_DIR=\"$config_dir\""

  printf '#!/bin/sh\nexit 1\n' >"$fake_bin/pgrep"
  chmod 700 "$fake_bin/pgrep"
  out="$tmp_root/prepare.out"
  err="$tmp_root/prepare.err"
  (
    cd "$tmp_root"
    env -i PATH="$fake_bin:$PATH" HOME="$test_home" TMPDIR="$tmp_root" \
      bash "$root/scripts/hr-study/prepare-helper.sh"
  ) >"$out" 2>"$err"
  expect_contains "$out" 'Temporary DFU-only helper files ready.'
  [[ -x "$run_dir/itd" && -x "$run_dir/itctl" ]] || fail 'helper binaries not installed in custom run dir'
  [[ -f "$config_dir/itd/itd.toml" ]] || fail 'helper config not installed in custom config dir'
  expect_file_mode "$run_dir" 700
  expect_file_mode "$config_dir" 700
  expect_file_mode "$run_dir/itd" 700
  expect_file_mode "$config_dir/itd/itd.toml" 600
  printf 'ok: prepare-helper uses custom cache/run/config paths with spaces\n'
}

test_record_prepared_exports_directories() {
  local root cache run_dir config_dir address data capture out err
  root="$tmp_root/prepared repo"
  make_fake_repo "$root"
  cache="$tmp_root/wrapper cache"
  run_dir="$tmp_root/wrapper run"
  config_dir="$tmp_root/wrapper config"
  address='AA:BB:CC:DD:EE:33'
  data="$tmp_root/wrapper data"
  capture="$tmp_root/wrapper-env"
  make_fake_cache "$cache"
  write_env "$root" \
    "ELIXIR_HR_ADDRESS=$address" \
    "ELIXIR_HR_DATA_DIR=\"$data\"" \
    "ELIXIR_ITD_CACHE_DIR=\"$cache\"" \
    "ELIXIR_ITD_RUN_DIR=\"$run_dir\"" \
    "ELIXIR_ITD_CONFIG_DIR=\"$config_dir\""

  printf '#!/bin/sh\nexit 1\n' >"$fake_bin/pgrep"
  printf '#!/bin/sh\nexit 0\n' >"$fake_bin/docker"
  chmod 700 "$fake_bin/pgrep" "$fake_bin/docker"
  cat >"$fake_bin/systemd-inhibit" <<'EOF'
#!/bin/sh
{
  printf 'address=%s\n' "${ELIXIR_HR_ADDRESS-}"
  printf 'data=%s\n' "${ELIXIR_HR_DATA_DIR-}"
  printf 'cache=%s\n' "${ELIXIR_ITD_CACHE_DIR-}"
  printf 'run=%s\n' "${ELIXIR_ITD_RUN_DIR-}"
  printf 'config=%s\n' "${ELIXIR_ITD_CONFIG_DIR-}"
} >"${LOCAL_ENV_CAPTURE:?}"
EOF
  chmod 700 "$fake_bin/systemd-inhibit"

  out="$tmp_root/prepared.out"
  err="$tmp_root/prepared.err"
  env -i PATH="$fake_bin:$PATH" HOME="$test_home" TMPDIR="$tmp_root" \
    LOCAL_ENV_CAPTURE="$capture" \
    bash "$root/scripts/hr-study/record-prepared.sh" --label test >"$out" 2>"$err"
  expect_contains "$capture" "address=$address"
  expect_contains "$capture" "data=$data"
  expect_contains "$capture" "cache=$cache"
  expect_contains "$capture" "run=$run_dir"
  expect_contains "$capture" "config=$config_dir"

  local missing_root="$tmp_root/prepared missing"
  local missing_capture="$tmp_root/prepared-missing-env"
  make_fake_repo "$missing_root"
  write_env "$missing_root" "ELIXIR_HR_DATA_DIR=\"$data\""
  run_expect_failure "$out" "$err" env -i PATH="$fake_bin:$PATH" HOME="$test_home" TMPDIR="$tmp_root" \
    LOCAL_ENV_CAPTURE="$missing_capture" \
    bash "$missing_root/scripts/hr-study/record-prepared.sh" --label test
  expect_contains "$err" 'Missing watch address'
  [[ ! -e "$missing_capture" ]] || fail 'record-prepared reached the sleep wrapper without an address'
  printf 'ok: record-prepared exports the same effective directories\n'
}

test_build_identity_ignores_local_env() {
  local tool source fake_git_dir git_log out1 out2 err1 err2
  tool="$tmp_root/tool repo"
  source="$tmp_root/source repo"
  fake_git_dir="$tmp_root/fake git"
  git_log="$tmp_root/fake-git.log"
  mkdir -p "$tool/scripts" "$source/tools/mcuboot" "$fake_git_dir"
  cp "$repo_root/scripts/elixir-build.sh" "$tool/scripts/elixir-build.sh"
  cp "$repo_root/scripts/elixir-build.lock" "$tool/scripts/elixir-build.lock"
  printf 'cmake_minimum_required(VERSION 3.10)\nproject(pinetime VERSION 1.16.13)\n' \
    >"$source/CMakeLists.txt"
  printf 'fixture\n' >"$source/tools/mcuboot/README"

  # Supply deterministic source identity without creating a real repository.
  # The wrapper still hashes the actual CMakeLists.txt and tools/mcuboot files.
  # No commit is made and no host Git signing configuration is consulted.
  cat >"$fake_git_dir/git" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
printf '%s\n' "$*" >>"${FAKE_GIT_LOG:?}"
if [[ "${1:-}" == -C ]]; then
  [[ $# -ge 2 ]] || exit 2
  shift 2
fi
case "$*" in
  'rev-parse HEAD') printf '%s\n' '1111111111111111111111111111111111111111' ;;
  'rev-parse HEAD^{tree}') printf '%s\n' '2222222222222222222222222222222222222222' ;;
  'rev-parse --abbrev-ref HEAD') printf '%s\n' 'fixture-branch' ;;
  'status --porcelain=v1 -z -uall') ;;
  'ls-files -s -z') ;;
  'submodule status --recursive') ;;
  *) printf 'fake git: unsupported arguments: %s\n' "$*" >&2; exit 2 ;;
esac
EOF
  chmod 700 "$fake_git_dir/git"

  out1="$tmp_root/identity-without-env.json"
  err1="$tmp_root/identity-without-env.err"
  env -i PATH="$fake_git_dir:$PATH" HOME="$test_home" TMPDIR="$tmp_root" \
    FAKE_GIT_LOG="$git_log" \
    bash "$tool/scripts/elixir-build.sh" --print-source-identity --source "$source" \
    >"$out1" 2>"$err1"
  [[ ! -e "$source/.git" ]] || fail 'identity fixture created a real repository'
  [[ -s "$git_log" ]] || fail 'fake git was not used for source identity'
  expect_contains "$git_log" 'rev-parse HEAD'

  write_env "$tool" \
    'ELIXIR_BUILDER_IMAGE_ID=supersecret' \
    'ELIXIR_HR_ADDRESS=AA:BB:CC:DD:EE:44' \
    "ELIXIR_ITD_CACHE_DIR=$tmp_root/ignored-cache"
  out2="$tmp_root/identity-with-env.json"
  err2="$tmp_root/identity-with-env.err"
  env -i PATH="$fake_git_dir:$PATH" HOME="$test_home" TMPDIR="$tmp_root" \
    FAKE_GIT_LOG="$git_log" \
    bash "$tool/scripts/elixir-build.sh" --print-source-identity --source "$source" \
    >"$out2" 2>"$err2"

  cmp -s "$out1" "$out2" || fail 'local environment changed source identity output'
  expect_not_contains "$err2" 'supersecret'
  printf 'ok: pinned firmware source identity ignores .env.local\n'
}

test_gitignore_guards() {
  local path
  local -a ignored=(
    '.env'
    '.env.local'
    '.env.production'
    'study.jsonl'
    'study-001.jsonl.manual-counts.json'
    'study-001.manual.json'
    'Gadgetbridge'
    'Gadgetbridge.db'
    'Gadgetbridge.db-wal'
    'gadgetbridge_20261209.zip'
    'battery-observations.csv'
    'phone-exports/export.zip'
    'study-sessions/session.jsonl'
    'recordings/session.jsonl'
    'phone-backup-2026/backup.zip'
    'pinetime-backups/backup.zip'
    'records.sqlite'
    'records.sqlite3'
    'records.sqlite-wal'
    'records.db-shm'
    'scripts/hr-study/session.jsonl'
    'scripts/hr-study/session.jsonl.manual-counts.json'
    'scripts/hr-study/session.manual.json'
    'scripts/hr-study/data/legacy.jsonl'
  )
  local -a visible=(
    '.env.example'
    '.env.production.example'
    'tests/release-tools/fixtures.py'
    'tests/fixtures/sample.jsonl'
    'tests/fixtures/sample.db'
    'tests/fixtures/gadgetbridge_20261209.zip'
    'tests/fixtures/battery-observations.csv'
    'doc/fixture.sqlite'
    'scripts/hr-study/ble_hr_logger.py'
    'scripts/hr-study/.gitignore'
  )

  for path in "${ignored[@]}"; do
    git -C "$repo_root" check-ignore --no-index -q -- "$path" ||
      fail "expected ignored: $path"
  done
  for path in "${visible[@]}"; do
    if git -C "$repo_root" check-ignore --no-index -q -- "$path"; then
      fail "expected visible: $path"
    fi
  done
  printf 'ok: private recording/export guards are root-scoped\n'
}

test_missing_file_is_a_noop
test_literal_values_and_quoting
test_environment_wins_over_file
test_invalid_config_fails_without_leaking_values
test_malicious_values_are_literal
test_helpers_ignore_the_local_file
test_record_precedence_and_paths
test_prepare_helper_honors_directories
test_record_prepared_exports_directories
test_build_identity_ignores_local_env
test_gitignore_guards
printf 'test-local-env: all checks passed\n'
