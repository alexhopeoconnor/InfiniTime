#!/usr/bin/env bash
# Build the two release targets with the pinned builder and keep verifiable
# provenance beside the artifacts. This script never writes into the source.
set -euo pipefail

readonly script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
readonly repository_root="$(cd -- "$script_dir/.." && pwd)"
readonly lock_file="$script_dir/elixir-build.lock"

usage() {
  cat <<'EOF'
Usage: scripts/elixir-build.sh --profile normal|study --build-dir ABS_PATH [--jobs N]
       scripts/elixir-build.sh --print-source-identity [--source ABS_PATH]

Build exactly pinetime-mcuboot-app and pinetime-mcuboot-recovery with the
pinned builder recorded in scripts/elixir-build.lock. The source is mounted
read-only at /sources and the fresh build directory is the only writable mount.
The profile selects ELIXIR_HR_STUDY=OFF (normal) or ON (study). Build
parallelism defaults to 4 jobs so a release build does not saturate a shared
workstation; override with --jobs.

Requirements:
  * The source checkout must be clean, including initialized submodules.
  * The build directory must be absolute, outside the source, and empty.
  * The pinned image must be available to Docker, or pullable by digest.

Outputs are copied to <build-dir>/release with CMakeCache.txt and
elixir-build-provenance.json. Both application and recovery maps, ELFs, MCUboot
images and DFU archives are retained. The pinned /opt/mcuboot imgtool is used to
create and verify the MCUboot images; the bundled source tools/mcuboot tree is
not used by a release build and is hashed for audit.

--print-source-identity prints the clean-source identity JSON and exits. It
does not use Docker or write files, which keeps source-freeze checks cheap.
EOF
}

fail() {
  echo "elixir-build: $*" >&2
  exit 1
}

profile=""
build_dir=""
source_dir="$repository_root"
print_identity=false
jobs=4

while [[ $# -gt 0 ]]; do
  case "$1" in
    --profile)
      [[ $# -ge 2 ]] || { usage >&2; exit 2; }
      profile="$2"
      shift 2
      ;;
    --build-dir)
      [[ $# -ge 2 ]] || { usage >&2; exit 2; }
      build_dir="$2"
      shift 2
      ;;
    --source)
      [[ $# -ge 2 ]] || { usage >&2; exit 2; }
      source_dir="$2"
      shift 2
      ;;
    --jobs)
      [[ $# -ge 2 ]] || { usage >&2; exit 2; }
      jobs="$2"
      shift 2
      ;;
    --print-source-identity)
      print_identity=true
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

[[ -f "$lock_file" ]] || fail "missing builder lock: $lock_file"
# shellcheck source=elixir-build.lock
source "$lock_file"
for required_lock in \
  ELIXIR_BUILDER_REFERENCE ELIXIR_BUILDER_IMAGE_ID ELIXIR_BUILDER_PLATFORM \
  ELIXIR_BUILDER_GCC_PATH ELIXIR_BUILDER_SDK_PATH ELIXIR_BUILDER_GCC_VERSION \
  ELIXIR_BUILDER_CMAKE_VERSION ELIXIR_BUILDER_MAKE_VERSION \
  ELIXIR_BUILDER_PYTHON_VERSION ELIXIR_BUILDER_NRFUTIL_VERSION \
  ELIXIR_BUILDER_IMGTOOL_PATH ELIXIR_BUILDER_IMGTOOL_SHA256 \
  ELIXIR_BUILDER_MCUBOOT_COMMIT; do
  [[ -n "${!required_lock:-}" ]] || fail "lock is missing $required_lock"
done

source_dir="$(realpath -e -- "$source_dir")" || fail "source path does not exist: $source_dir"
[[ -d "$source_dir" ]] || fail "source is not a directory: $source_dir"

source_identity() {
  local root="$1"
  python3 - "$root" <<'PY'
from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

root = Path(sys.argv[1]).resolve()


def git(*args: str, cwd: Path = root) -> bytes:
  result = subprocess.run(
      ["git", "-C", str(cwd), *args],
      stdout=subprocess.PIPE,
      stderr=subprocess.PIPE,
      check=False,
  )
  if result.returncode != 0:
    raise RuntimeError(
        f"git {' '.join(args)} failed: {result.stderr.decode('utf-8', 'replace').strip()}"
    )
  return result.stdout


def hash_tree(path: Path) -> dict | None:
  if not path.exists():
    return None
  if not path.is_dir():
    raise RuntimeError(f"not a directory: {path}")
  digest = hashlib.sha256()
  files = 0
  for item in sorted(path.rglob("*")):
    if item.is_symlink():
      continue
    relative = item.relative_to(path)
    if any(part in {"__pycache__", ".git"} for part in relative.parts):
      continue
    if item.name.endswith(".pyc"):
      continue
    if not item.is_file():
      continue
    files += 1
    digest.update(relative.as_posix().encode("utf-8"))
    digest.update(b"\0")
    digest.update(str(item.stat().st_mode & 0o777).encode("ascii"))
    digest.update(b"\0")
    digest.update(hashlib.sha256(item.read_bytes()).digest())
  return {"present": True, "files": files, "sha256": digest.hexdigest()}


try:
  head = git("rev-parse", "HEAD").decode("ascii").strip()
  tree = git("rev-parse", "HEAD^{tree}").decode("ascii").strip()
  branch = git("rev-parse", "--abbrev-ref", "HEAD").decode("utf-8", "replace").strip()
  status_raw = git("status", "--porcelain=v1", "-z", "-uall")
  index_raw = git("ls-files", "-s", "-z")
  submodule_raw = git("submodule", "status", "--recursive").decode("utf-8", "replace")
except (OSError, RuntimeError) as error:
  print(f"elixir-build: {error}", file=sys.stderr)
  raise SystemExit(2)

status_entries = [entry for entry in status_raw.split(b"\0") if entry]
status_text = "\n".join(entry.decode("utf-8", "replace") for entry in status_entries)

submodules = []
clean = not status_entries
for line in submodule_raw.splitlines():
  if not line.strip():
    continue
  marker = line[0]
  fields = line[1:].split()
  if len(fields) < 2:
    clean = False
    continue
  commit, path = fields[0], fields[1]
  submodules.append({"path": path, "head": commit, "status": line[0]})
  if marker in "-+U":
    clean = False
    continue
  sub_root = root / path
  try:
    dirty = git("status", "--porcelain=v1", "-z", "-uall", cwd=sub_root)
  except (OSError, RuntimeError):
    dirty = b"dirty"
  if dirty:
    clean = False

cmake_text = (root / "CMakeLists.txt").read_text(encoding="utf-8")
match = re.search(r"\bproject\s*\(\s*pinetime\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)", cmake_text)
if match is None:
  print("elixir-build: unable to read pinetime project version", file=sys.stderr)
  raise SystemExit(2)

tools_mcuboot = hash_tree(root / "tools" / "mcuboot")
identity_document = {
    "head": head,
    "tree": tree,
    "index_sha256": hashlib.sha256(index_raw).hexdigest(),
    "submodules": submodules,
}
identity = hashlib.sha256(
    json.dumps(identity_document, sort_keys=True, separators=(",", ":")).encode("utf-8")
).hexdigest()

document = {
    "head": head,
    "tree": tree,
    "branch": branch,
    "clean": clean,
    "status": status_text,
    "index_sha256": identity_document["index_sha256"],
    "submodules": submodules,
    "version": match.group(1),
    "identity_sha256": identity,
    # The bundled source tools/mcuboot is audit data only. Release images use
    # the pinned builder's imgtool, so the source copy is never invoked.
    "source_tools_mcuboot": tools_mcuboot,
}
json.dump(document, sys.stdout, indent=2, sort_keys=True)
sys.stdout.write("\n")
if not clean:
  print("elixir-build: source checkout is not clean; no release build started", file=sys.stderr)
  if status_text:
    print(status_text, file=sys.stderr)
  raise SystemExit(3)
PY
}

if [[ "$print_identity" == true ]]; then
  [[ -z "$profile" && -z "$build_dir" ]] || {
    fail "--print-source-identity cannot be combined with a build"
  }
  source_identity "$source_dir"
  exit $?
fi

[[ "$profile" == "normal" || "$profile" == "study" ]] || {
  fail "--profile must be normal or study"
}
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || fail "--jobs must be a positive integer"
(( jobs <= 64 )) || fail "--jobs must be at most 64"
[[ -n "$build_dir" ]] || { usage >&2; exit 2; }
[[ "$build_dir" = /* ]] || fail "--build-dir must be an absolute path"
build_dir="$(realpath -m -- "$build_dir")"
[[ "$build_dir" != "/" ]] || fail "refusing to use / as a build directory"
case "$build_dir/" in
  "$source_dir/"*|"$source_dir/")
    fail "build directory must be outside the source checkout"
    ;;
esac
case "$source_dir/" in
  "$build_dir/"*)
    fail "source checkout must not be inside the build directory"
    ;;
esac

command -v docker >/dev/null 2>&1 || fail "docker is required for a release build"
command -v python3 >/dev/null 2>&1 || fail "python3 is required"
command -v sha256sum >/dev/null 2>&1 || fail "sha256sum is required"

# The build directory is a fresh output area. Do not silently reuse a cache.
if [[ -e "$build_dir" ]]; then
  [[ -d "$build_dir" ]] || fail "build path is not a directory: $build_dir"
  if find "$build_dir" -mindepth 1 -maxdepth 1 -print -quit | grep -q .; then
    fail "build directory is not empty; choose a fresh path: $build_dir"
  fi
else
  mkdir -p -m 0700 -- "$build_dir"
fi

started_utc="$(date -u '+%Y-%m-%dT%H:%M:%SZ')"

if ! source_identity "$source_dir" > "$build_dir/source-before.json"; then
  fail "source checkout must be committed, clean, and have initialized submodules"
fi

host_arch="$(uname -m)"
[[ "$host_arch" == "x86_64" ]] || fail "the pinned release builder is linux/amd64 only (host: $host_arch)"

if ! docker image inspect "$ELIXIR_BUILDER_REFERENCE" >/dev/null 2>&1; then
  echo "Pulling pinned release builder: $ELIXIR_BUILDER_REFERENCE"
  docker pull "$ELIXIR_BUILDER_REFERENCE" >/dev/null
fi
image_id="$(docker image inspect "$ELIXIR_BUILDER_REFERENCE" --format '{{.Id}}')"
[[ "$image_id" == "$ELIXIR_BUILDER_IMAGE_ID" ]] || {
  fail "builder image ID mismatch: expected $ELIXIR_BUILDER_IMAGE_ID, got $image_id"
}
image_platform="$(docker image inspect "$ELIXIR_BUILDER_REFERENCE" --format '{{.Os}}/{{.Architecture}}')"
[[ "$image_platform" == "$ELIXIR_BUILDER_PLATFORM" ]] || {
  fail "builder platform mismatch: expected $ELIXIR_BUILDER_PLATFORM, got $image_platform"
}

echo "Recording pinned builder tool identities."
docker run --rm --platform "$ELIXIR_BUILDER_PLATFORM" --network none \
  --user "$(id -u):$(id -g)" \
  -e GIT_CONFIG_COUNT=1 \
  -e GIT_CONFIG_KEY_0=safe.directory \
  -e GIT_CONFIG_VALUE_0=/opt/mcuboot \
  --entrypoint bash "$ELIXIR_BUILDER_REFERENCE" -lc '
    set -e
    printf "cmake=%s\n" "$(cmake --version | sed -n "1s/^cmake version //p")"
    printf "make=%s\n" "$(make --version | sed -n "1s/^GNU Make //p")"
    printf "python=%s\n" "$(python3 --version | sed -n "1s/^Python //p")"
    printf "nrfutil=%s\n" "$(adafruit-nrfutil version | sed -n "1s/^adafruit-nrfutil version //p")"
    printf "gcc=%s\n" "$(/opt/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-gcc --version | sed -n "1p")"
    test -d /opt/nRF5_SDK_15.3.0_59ac345
    printf "sdk=%s\n" "/opt/nRF5_SDK_15.3.0_59ac345"
    printf "imgtool_path=%s\n" "/opt/mcuboot/scripts/imgtool.py"
    printf "imgtool_sha256=%s\n" "$(sha256sum /opt/mcuboot/scripts/imgtool.py | cut -d" " -f1)"
    printf "mcuboot_commit=%s\n" "$(git -C /opt/mcuboot rev-parse HEAD)"
  ' > "$build_dir/tool-identities.txt"

require_identity() {
  grep -Fxq -- "$1" "$build_dir/tool-identities.txt" || {
    fail "builder tool identity mismatch; expected $1"
  }
}
require_identity "cmake=$ELIXIR_BUILDER_CMAKE_VERSION"
require_identity "make=$ELIXIR_BUILDER_MAKE_VERSION"
require_identity "python=$ELIXIR_BUILDER_PYTHON_VERSION"
require_identity "nrfutil=$ELIXIR_BUILDER_NRFUTIL_VERSION"
require_identity "gcc=$ELIXIR_BUILDER_GCC_VERSION"
require_identity "sdk=$ELIXIR_BUILDER_SDK_PATH"
require_identity "imgtool_path=$ELIXIR_BUILDER_IMGTOOL_PATH"
require_identity "imgtool_sha256=$ELIXIR_BUILDER_IMGTOOL_SHA256"
require_identity "mcuboot_commit=$ELIXIR_BUILDER_MCUBOOT_COMMIT"

study_value="OFF"
[[ "$profile" == "study" ]] && study_value="ON"

echo "Building $profile firmware from a read-only source mount."
build_command="$(cat <<EOF
set -e
cmake -S /sources -B /out/$profile \\
  -DCMAKE_BUILD_TYPE=Release \\
  -DARM_NONE_EABI_TOOLCHAIN_PATH=$ELIXIR_BUILDER_GCC_PATH \\
  -DNRF5_SDK_PATH=$ELIXIR_BUILDER_SDK_PATH \\
  -DBUILD_DFU=ON \\
  -DBUILD_RESOURCES=OFF \\
  -DELIXIR_HR_STUDY=$study_value \\
  -DMCUBOOT_IMGTOOL_PATH=$ELIXIR_BUILDER_IMGTOOL_PATH
cmake --build /out/$profile --target pinetime-mcuboot-app pinetime-mcuboot-recovery --parallel $jobs
EOF
)"

if ! docker run --rm --platform "$ELIXIR_BUILDER_PLATFORM" --network none \
  --user "$(id -u):$(id -g)" \
  -v "$source_dir:/sources:ro" \
  -v "$build_dir:/out/$profile" \
  -w /sources \
  -e PYTHONDONTWRITEBYTECODE=1 \
  -e GIT_CONFIG_COUNT=1 \
  -e GIT_CONFIG_KEY_0=safe.directory \
  -e GIT_CONFIG_VALUE_0=/sources \
  --entrypoint bash "$ELIXIR_BUILDER_REFERENCE" -euc "$build_command" \
  2>&1 | tee "$build_dir/build.log"; then
  fail "firmware build failed; see $build_dir/build.log"
fi

ended_utc="$(date -u '+%Y-%m-%dT%H:%M:%SZ')"

if ! source_identity "$source_dir" > "$build_dir/source-after.json"; then
  fail "source changed or became dirty during the build"
fi

# Verify the two MCUboot images with the pinned builder's imgtool. This is the
# same tool identity that CMake used through MCUBOOT_IMGTOOL_PATH.
version="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$build_dir/source-before.json")"
imgtool_log="$build_dir/imgtool-verify.log"
: > "$imgtool_log"
for artifact in \
  "pinetime-mcuboot-app-image-${version}.bin" \
  "pinetime-mcuboot-recovery-image-${version}.bin"; do
  echo "Verifying $artifact with pinned imgtool." | tee -a "$imgtool_log"
  if ! docker run --rm --platform "$ELIXIR_BUILDER_PLATFORM" --network none \
    --user "$(id -u):$(id -g)" \
    -v "$build_dir/src:/images:ro" \
    --entrypoint python3 "$ELIXIR_BUILDER_REFERENCE" \
    "$ELIXIR_BUILDER_IMGTOOL_PATH" verify "/images/$artifact" \
    2>&1 | tee -a "$imgtool_log"; then
    fail "pinned imgtool rejected $artifact"
  fi
done

echo "Recording provenance and copying release artifacts."
python3 - "$build_dir" "$profile" "$started_utc" "$ended_utc" "$lock_file" <<'PY'
from __future__ import annotations

import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import sys
import zipfile

build_dir = Path(sys.argv[1]).resolve()
profile = sys.argv[2]
started_utc = sys.argv[3]
ended_utc = sys.argv[4]
lock_file = Path(sys.argv[5])

before = json.loads((build_dir / "source-before.json").read_text(encoding="utf-8"))
after = json.loads((build_dir / "source-after.json").read_text(encoding="utf-8"))
if before != after:
  raise SystemExit("source identity changed during the build; refusing provenance")
if not before.get("clean"):
  raise SystemExit("source is not clean; refusing provenance")

lock = {}
for line in lock_file.read_text(encoding="utf-8").splitlines():
  line = line.strip()
  if not line or line.startswith("#") or "=" not in line:
    continue
  key, value = line.split("=", 1)
  lock[key.strip()] = value.strip().strip('"').strip("'")

tools = {}
for line in (build_dir / "tool-identities.txt").read_text(encoding="utf-8").splitlines():
  if "=" in line:
    key, value = line.split("=", 1)
    tools[key.strip()] = value.strip()

version = before["version"]
src = build_dir / "src"
names = {
    "app_zip": f"pinetime-mcuboot-app-dfu-{version}.zip",
    "app_image": f"pinetime-mcuboot-app-image-{version}.bin",
    "app_elf": f"pinetime-mcuboot-app-{version}.out",
    "app_map": f"pinetime-mcuboot-app-{version}.map",
    "recovery_zip": f"pinetime-mcuboot-recovery-dfu-{version}.zip",
    "recovery_image": f"pinetime-mcuboot-recovery-image-{version}.bin",
    "recovery_elf": f"pinetime-mcuboot-recovery-{version}.out",
    "recovery_map": f"pinetime-mcuboot-recovery-{version}.map",
}
for key, name in names.items():
  path = src / name
  if not path.is_file() or path.stat().st_size == 0:
    raise SystemExit(f"missing or empty build artifact: {path}")

cache_path = build_dir / "CMakeCache.txt"
if not cache_path.is_file():
  raise SystemExit("missing CMakeCache.txt")


def cache_values(path: Path) -> dict[str, str]:
  values = {}
  for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
    if not line or line.startswith(("#", "//")) or "=" not in line:
      continue
    left, value = line.split("=", 1)
    key = left.split(":", 1)[0]
    values[key] = value
  return values


def bool_value(value: str) -> str:
  return "ON" if value.strip().upper() in {"1", "ON", "TRUE", "YES", "Y"} else "OFF"


cache = cache_values(cache_path)
expected_study = "ON" if profile == "study" else "OFF"
expected_cache = {
    "CMAKE_BUILD_TYPE": "Release",
    "ARM_NONE_EABI_TOOLCHAIN_PATH": lock["ELIXIR_BUILDER_GCC_PATH"],
    "NRF5_SDK_PATH": lock["ELIXIR_BUILDER_SDK_PATH"],
    "MCUBOOT_IMGTOOL_PATH": lock["ELIXIR_BUILDER_IMGTOOL_PATH"],
}
for key, expected in expected_cache.items():
  if cache.get(key) != expected:
    raise SystemExit(f"CMake cache {key}={cache.get(key)!r}, expected {expected!r}")
for key in ("BUILD_DFU", "BUILD_RESOURCES", "ELIXIR_HR_STUDY"):
  if key not in cache:
    raise SystemExit(f"CMake cache is missing {key}")
if bool_value(cache.get("BUILD_DFU", "")) != "ON":
  raise SystemExit("CMake cache does not record BUILD_DFU=ON")
if bool_value(cache.get("BUILD_RESOURCES", "")) != "OFF":
  raise SystemExit("CMake cache does not record BUILD_RESOURCES=OFF")
if bool_value(cache.get("ELIXIR_HR_STUDY", "")) != expected_study:
  raise SystemExit("CMake cache study setting does not match the requested profile")
if cache.get("CMAKE_HOME_DIRECTORY") not in {None, "/sources"}:
  raise SystemExit("CMake cache was not generated from the read-only /sources mount")


def sha256(path: Path) -> str:
  digest = hashlib.sha256()
  with path.open("rb") as stream:
    for chunk in iter(lambda: stream.read(1024 * 1024), b""):
      digest.update(chunk)
  return digest.hexdigest()


def verify_mcuboot(path: Path) -> tuple[str, str]:
  data = path.read_bytes()
  if len(data) < 32:
    raise SystemExit(f"MCUboot image is too short: {path}")
  magic, _, header_size, _, image_size, _ = struct.unpack_from("<IIHHII", data, 0)
  major, minor, revision, build = struct.unpack_from("<BBHI", data, 20)
  if magic != 0x96F3B83D:
    raise SystemExit(f"bad MCUboot magic in {path}")
  if header_size != 32:
    raise SystemExit(f"unexpected MCUboot header size in {path}: {header_size}")
  tlv_offset = header_size + image_size
  if tlv_offset + 4 > len(data):
    raise SystemExit(f"truncated MCUboot image: {path}")
  tlv_magic, tlv_total = struct.unpack_from("<HH", data, tlv_offset)
  if tlv_magic != 0x6907 or tlv_total < 4 or tlv_offset + tlv_total > len(data):
    raise SystemExit(f"bad MCUboot TLV info in {path}")
  expected_digest = hashlib.sha256(data[:tlv_offset]).digest()
  offset = tlv_offset + 4
  end = tlv_offset + tlv_total
  found = False
  while offset + 4 <= end:
    tlv_type, _, tlv_length = struct.unpack_from("<BBH", data, offset)
    offset += 4
    if offset + tlv_length > end:
      raise SystemExit(f"truncated MCUboot TLV in {path}")
    if tlv_type == 0x10:
      if data[offset : offset + tlv_length] != expected_digest:
        raise SystemExit(f"MCUboot embedded SHA-256 mismatch in {path}")
      found = True
    offset += tlv_length
  if not found:
    raise SystemExit(f"MCUboot image has no SHA-256 TLV: {path}")
  header_version = f"{major}.{minor}.{revision}"
  if (major, minor, revision, build) != (1, 0, 0, 0):
    raise SystemExit(
        f"MCUboot header version is {major}.{minor}.{revision}.{build}, expected 1.0.0.0"
    )
  return header_version, expected_digest.hex()


mcuboot_app = verify_mcuboot(src / names["app_image"])
mcuboot_recovery = verify_mcuboot(src / names["recovery_image"])

app_map = (src / names["app_map"]).read_text(encoding="utf-8", errors="replace")
recovery_map = (src / names["recovery_map"]).read_text(encoding="utf-8", errors="replace")
if "HeartRateDetails.cpp.o" in recovery_map or "Screens::HeartRateDetails::" in recovery_map:
  raise SystemExit("heart-rate details screen linked into recovery")
for marker in ("WatchFaceTerminal", "Screens::HeartRateDetails::Refresh()"):
  if marker not in app_map:
    raise SystemExit(f"application map is missing {marker}")
for marker in (
    "WatchFaceDigital",
    "SettingWatchFace",
    "Screens::HeartRate::",
    "screens/HeartRate.cpp.o",
    "MusicService",
    "NavigationService",
    "SimpleWeatherService",
):
  if marker in app_map:
    raise SystemExit(f"removed feature is linked into the application: {marker}")
study_object = "ElixirHrStudyService.cpp.o" in app_map
study_symbol = "ElixirHrStudyService::" in app_map
if profile == "study":
  if not (study_object and study_symbol):
    raise SystemExit("study build does not link the ElixirHrStudyService")
elif study_object or study_symbol:
  raise SystemExit("normal build unexpectedly links the ElixirHrStudyService")

app_image_bytes = (src / names["app_image"]).read_bytes()
if b"ElixirTime" not in app_image_bytes:
  raise SystemExit("application image is missing the ElixirTime marker")


def verify_zip(path: Path, image_name: str) -> dict:
  with zipfile.ZipFile(path) as archive:
    expected_names = sorted(["manifest.json", image_name, image_name[:-4] + ".dat"])
    actual_names = sorted(archive.namelist())
    if actual_names != expected_names:
      raise SystemExit(f"unexpected DFU archive contents in {path}: {actual_names}")
    manifest = json.loads(archive.read("manifest.json"))
    application = manifest.get("manifest", {}).get("application")
    if not isinstance(application, dict):
      raise SystemExit(f"DFU archive has no application manifest: {path}")
    if application.get("bin_file") != image_name:
      raise SystemExit(f"DFU application bin_file mismatch in {path}")
    if application.get("dat_file") != image_name[:-4] + ".dat":
      raise SystemExit(f"DFU application dat_file mismatch in {path}")
    if manifest.get("manifest", {}).get("dfu_version") != 0.5:
      raise SystemExit(f"unexpected DFU version in {path}")
    init = application.get("init_packet_data", {})
    if init.get("device_type") != 82:
      raise SystemExit(f"unexpected DFU device type in {path}")
    if archive.read(image_name) != (src / image_name).read_bytes():
      raise SystemExit(f"DFU archive image does not match {src / image_name}")
    return manifest


verify_zip(src / names["app_zip"], names["app_image"])
verify_zip(src / names["recovery_zip"], names["recovery_image"])

# Bind the exact ELF images as well as the flat MCUboot images.
for key in ("app_elf", "recovery_elf"):
  elf = (src / names[key]).read_bytes()
  if len(elf) < 52 or elf[:4] != b"\x7fELF":
    raise SystemExit(f"not an ELF file: {src / names[key]}")
  if elf[4] != 1 or elf[5] != 1 or struct.unpack_from("<H", elf, 18)[0] != 40:
    raise SystemExit(f"unexpected ELF identity: {src / names[key]}")

release = build_dir / "release"
if release.exists():
  raise SystemExit(f"release directory already exists: {release}")
release.mkdir(mode=0o755)
for name in ("CMakeCache.txt", "tool-identities.txt"):
  shutil.copy2(build_dir / name, release / name)
shutil.copy2(build_dir / "imgtool-verify.log", release / "imgtool-verify.log")

artifacts = {}
for key, name in names.items():
  shutil.copy2(src / name, release / name)
  path = release / name
  artifacts[key] = {"file": name, "sha256": sha256(path), "size": path.stat().st_size}

cache_copy = release / "CMakeCache.txt"
provenance = {
    "schema": "elixirtime-build-provenance",
    "acquisition_policy": "baseline-fresh3-v1",
    "schema_version": 1,
    "profile": profile,
    "created_utc": ended_utc,
    "build": {
        "started_utc": started_utc,
        "ended_utc": ended_utc,
        "targets": ["pinetime-mcuboot-app", "pinetime-mcuboot-recovery"],
        "configuration": {
            "CMAKE_BUILD_TYPE": "Release",
            "ARM_NONE_EABI_TOOLCHAIN_PATH": lock["ELIXIR_BUILDER_GCC_PATH"],
            "NRF5_SDK_PATH": lock["ELIXIR_BUILDER_SDK_PATH"],
            "BUILD_DFU": "ON",
            "BUILD_RESOURCES": "OFF",
            "ELIXIR_HR_STUDY": expected_study,
            "MCUBOOT_IMGTOOL_PATH": lock["ELIXIR_BUILDER_IMGTOOL_PATH"],
        },
        "cmake_cache": {"file": "CMakeCache.txt", "sha256": sha256(cache_copy)},
    },
    "source": {
        "head": before["head"],
        "tree": before["tree"],
        "branch": before["branch"],
        "clean": before["clean"],
        "version": version,
        "identity_sha256": before["identity_sha256"],
        "index_sha256": before["index_sha256"],
        "submodules": before["submodules"],
        "source_tools_mcuboot": before["source_tools_mcuboot"],
    },
    "builder": {
        "reference": lock["ELIXIR_BUILDER_REFERENCE"],
        "image_id": lock["ELIXIR_BUILDER_IMAGE_ID"],
        "platform": lock["ELIXIR_BUILDER_PLATFORM"],
        "source_tag": lock.get("ELIXIR_BUILDER_SOURCE_TAG"),
        "source_commit": lock.get("ELIXIR_BUILDER_SOURCE_COMMIT"),
        "tools": tools,
    },
    "imgtool": {
        "path": tools.get("imgtool_path"),
        "sha256": tools.get("imgtool_sha256"),
        "mcuboot_commit": tools.get("mcuboot_commit"),
    },
    "mcuboot": {
        "app_header_version": mcuboot_app[0],
        "app_embedded_sha256": mcuboot_app[1],
        "recovery_header_version": mcuboot_recovery[0],
        "recovery_embedded_sha256": mcuboot_recovery[1],
    },
    "profile_checks": {
        "study_object_present": study_object,
        "study_symbol_present": study_symbol,
    },
    "artifacts": artifacts,
}
(release / "elixir-build-provenance.json").write_text(
    json.dumps(provenance, indent=2, sort_keys=True) + "\n", encoding="utf-8"
)
print(f"provenance={release / 'elixir-build-provenance.json'}")
print(f"profile={profile}")
print(f"version={version}")
print(f"source={before['head']}")
print(f"app_zip_sha256={artifacts['app_zip']['sha256']}")
PY

echo
echo "Release bundle: $build_dir/release"
echo "Provenance:     $build_dir/release/elixir-build-provenance.json"
echo "Verify with:    $script_dir/elixir-release-verify.sh --profile $profile $build_dir/release/pinetime-mcuboot-app-dfu-$version.zip"
