#!/usr/bin/env bash
# Verify one ElixirTime application DFU archive against its frozen build bundle.
set -euo pipefail

readonly script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
readonly repository_root="$(cd -- "$script_dir/.." && pwd)"

exec python3 - "$script_dir" "$repository_root" "$@" <<'PY'
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import zipfile


class VerificationError(Exception):
  pass


def fail(message: str) -> None:
  raise VerificationError(message)


def sha256(path: Path) -> str:
  digest = hashlib.sha256()
  with path.open("rb") as stream:
    for chunk in iter(lambda: stream.read(1024 * 1024), b""):
      digest.update(chunk)
  return digest.hexdigest()


def read_json(path: Path) -> dict:
  try:
    value = json.loads(path.read_text(encoding="utf-8"))
  except (OSError, UnicodeError, json.JSONDecodeError) as error:
    fail(f"cannot read {path}: {error}")
  if not isinstance(value, dict):
    fail(f"{path} does not contain an object")
  return value


def load_lock(path: Path) -> dict[str, str]:
  if not path.is_file():
    fail(f"missing pinned builder lock: {path}")
  values: dict[str, str] = {}
  for line in path.read_text(encoding="utf-8").splitlines():
    line = line.strip()
    if not line or line.startswith("#") or "=" not in line:
      continue
    key, value = line.split("=", 1)
    values[key.strip()] = value.strip().strip('"').strip("'")
  return values


def git(root: Path, *args: str, cwd: Path | None = None) -> bytes:
  result = subprocess.run(
      ["git", "-C", str(cwd or root), *args],
      stdout=subprocess.PIPE,
      stderr=subprocess.PIPE,
      check=False,
  )
  if result.returncode != 0:
    fail(
        f"git {' '.join(args)} failed in {cwd or root}: "
        f"{result.stderr.decode('utf-8', 'replace').strip()}"
    )
  return result.stdout


def source_identity(root: Path) -> dict:
  head = git(root, "rev-parse", "HEAD").decode("ascii").strip()
  tree = git(root, "rev-parse", "HEAD^{tree}").decode("ascii").strip()
  branch = git(root, "rev-parse", "--abbrev-ref", "HEAD").decode("utf-8", "replace").strip()
  status_raw = git(root, "status", "--porcelain=v1", "-z", "-uall")
  index_raw = git(root, "ls-files", "-s", "-z")
  submodule_raw = git(root, "submodule", "status", "--recursive").decode("utf-8", "replace")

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
    submodules.append({"path": path, "head": commit, "status": marker})
    if marker in "-+U":
      clean = False
      continue
    try:
      dirty = git(root, "status", "--porcelain=v1", "-z", "-uall", cwd=root / path)
    except VerificationError:
      dirty = b"dirty"
    if dirty:
      clean = False

  cmake_text = (root / "CMakeLists.txt").read_text(encoding="utf-8")
  match = re.search(r"\bproject\s*\(\s*pinetime\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)", cmake_text)
  if match is None:
    fail(f"cannot read pinetime project version from {root / 'CMakeLists.txt'}")

  identity_document = {
      "head": head,
      "tree": tree,
      "index_sha256": hashlib.sha256(index_raw).hexdigest(),
      "submodules": submodules,
  }
  identity = hashlib.sha256(
      json.dumps(identity_document, sort_keys=True, separators=(",", ":")).encode("utf-8")
  ).hexdigest()
  return {
      "head": head,
      "tree": tree,
      "branch": branch,
      "clean": clean,
      "status": status_text,
      "index_sha256": identity_document["index_sha256"],
      "submodules": submodules,
      "version": match.group(1),
      "identity_sha256": identity,
  }


def cache_values(path: Path) -> dict[str, str]:
  try:
    text = path.read_text(encoding="utf-8", errors="replace")
  except OSError as error:
    fail(f"cannot read {path}: {error}")
  values = {}
  for line in text.splitlines():
    if not line or line.startswith(("#", "//")) or "=" not in line:
      continue
    left, value = line.split("=", 1)
    values[left.split(":", 1)[0]] = value
  return values


def bool_value(value: str) -> str:
  return "ON" if value.strip().upper() in {"1", "ON", "TRUE", "YES", "Y"} else "OFF"


def verify_mcuboot(path: Path) -> tuple[str, str]:
  try:
    data = path.read_bytes()
  except OSError as error:
    fail(f"cannot read MCUboot image {path}: {error}")
  if len(data) < 32:
    fail(f"MCUboot image is too short: {path}")
  magic, _, header_size, _, image_size, _ = struct.unpack_from("<IIHHII", data, 0)
  major, minor, revision, build = struct.unpack_from("<BBHI", data, 20)
  if magic != 0x96F3B83D:
    fail(f"bad MCUboot magic in {path}")
  if header_size != 32:
    fail(f"unexpected MCUboot header size in {path}: {header_size}")
  tlv_offset = header_size + image_size
  if tlv_offset + 4 > len(data):
    fail(f"truncated MCUboot image: {path}")
  tlv_magic, tlv_total = struct.unpack_from("<HH", data, tlv_offset)
  if tlv_magic != 0x6907 or tlv_total < 4 or tlv_offset + tlv_total > len(data):
    fail(f"bad MCUboot TLV info in {path}")
  expected_digest = hashlib.sha256(data[:tlv_offset]).digest()
  offset = tlv_offset + 4
  end = tlv_offset + tlv_total
  found = False
  while offset + 4 <= end:
    tlv_type, _, tlv_length = struct.unpack_from("<BBH", data, offset)
    offset += 4
    if offset + tlv_length > end:
      fail(f"truncated MCUboot TLV in {path}")
    if tlv_type == 0x10:
      if data[offset : offset + tlv_length] != expected_digest:
        fail(f"MCUboot embedded SHA-256 mismatch in {path}")
      found = True
    offset += tlv_length
  if not found:
    fail(f"MCUboot image has no SHA-256 TLV: {path}")
  header_version = f"{major}.{minor}.{revision}"
  if (major, minor, revision, build) != (1, 0, 0, 0):
    fail(
        f"MCUboot header version is {major}.{minor}.{revision}.{build}, "
        "expected 1.0.0.0 independent of firmware version"
    )
  return header_version, expected_digest.hex()


def verify_zip(path: Path, image_path: Path, kind: str) -> dict:
  image_name = image_path.name
  expected_names = sorted(["manifest.json", image_name, image_name[:-4] + ".dat"])
  try:
    with zipfile.ZipFile(path) as archive:
      actual_names = sorted(archive.namelist())
      if actual_names != expected_names:
        fail(f"unexpected {kind} DFU contents in {path}: {actual_names}")
      try:
        manifest = json.loads(archive.read("manifest.json"))
      except (KeyError, UnicodeError, json.JSONDecodeError) as error:
        fail(f"cannot read {kind} DFU manifest in {path}: {error}")
      application = manifest.get("manifest", {}).get("application")
      if not isinstance(application, dict):
        fail(f"{kind} DFU archive has no application manifest: {path}")
      if application.get("bin_file") != image_name:
        fail(f"{kind} DFU application bin_file mismatch in {path}")
      if application.get("dat_file") != image_name[:-4] + ".dat":
        fail(f"{kind} DFU application dat_file mismatch in {path}")
      if manifest.get("manifest", {}).get("dfu_version") != 0.5:
        fail(f"unexpected {kind} DFU version in {path}")
      init = application.get("init_packet_data", {})
      if init.get("device_type") != 82:
        fail(f"unexpected {kind} DFU device type in {path}")
      if init.get("application_version") != 0xFFFFFFFF:
        fail(f"unexpected {kind} DFU application version in {path}")
      if init.get("softdevice_req") != [65534]:
        fail(f"unexpected {kind} softdevice requirement in {path}")
      try:
        archived_image = archive.read(image_name)
      except KeyError as error:
        fail(f"missing {kind} image in {path}: {error}")
      if archived_image != image_path.read_bytes():
        fail(f"{kind} DFU archive image does not match {image_path}")
      if len(archive.read(image_name[:-4] + ".dat")) == 0:
        fail(f"{kind} DFU archive has an empty init packet")
      return manifest
  except zipfile.BadZipFile as error:
    fail(f"not a valid ZIP archive {path}: {error}")


def run_docker(args: list[str], *, capture: bool = True) -> subprocess.CompletedProcess:
  if shutil.which("docker") is None:
    fail(
        "docker is required to check the recorded pinned imgtool identity; "
        "this verifier does not fall back to the current checkout tools/mcuboot"
    )
  result = subprocess.run(
      ["docker", *args],
      stdout=subprocess.PIPE if capture else None,
      stderr=subprocess.STDOUT if capture else None,
      text=True,
      check=False,
  )
  if result.returncode != 0:
    output = (result.stdout or "").strip()
    fail(f"docker {' '.join(args)} failed: {output}")
  return result


def verify_with_pinned_imgtool(
    image_path: Path,
    lock: dict[str, str],
) -> None:
  reference = lock["ELIXIR_BUILDER_REFERENCE"]
  inspect = subprocess.run(
      ["docker", "image", "inspect", reference, "--format", "{{.Id}}"],
      stdout=subprocess.PIPE,
      stderr=subprocess.PIPE,
      text=True,
      check=False,
  ) if shutil.which("docker") else None
  if inspect is None:
    fail(
        "docker is required to check the recorded pinned imgtool identity; "
        "this verifier does not fall back to the current checkout tools/mcuboot"
    )
  if inspect.returncode != 0:
    fail(
        f"pinned builder is not available locally: {reference}; "
        "pull that exact digest before verifying"
    )
  if inspect.stdout.strip() != lock["ELIXIR_BUILDER_IMAGE_ID"]:
    fail(
        f"pinned builder image ID mismatch: expected {lock['ELIXIR_BUILDER_IMAGE_ID']}, "
        f"got {inspect.stdout.strip()}"
    )

  tool_hash = run_docker(
      [
          "run", "--rm", "--platform", lock["ELIXIR_BUILDER_PLATFORM"],
          "--network", "none", "--entrypoint", "sha256sum", reference,
          lock["ELIXIR_BUILDER_IMGTOOL_PATH"],
      ]
  ).stdout.split()[0]
  if tool_hash != lock["ELIXIR_BUILDER_IMGTOOL_SHA256"]:
    fail(f"pinned imgtool hash mismatch: {tool_hash}")

  commit = run_docker(
      [
          "run", "--rm", "--platform", lock["ELIXIR_BUILDER_PLATFORM"],
          "--network", "none",
          "-e", "GIT_CONFIG_COUNT=1",
          "-e", "GIT_CONFIG_KEY_0=safe.directory",
          "-e", "GIT_CONFIG_VALUE_0=/opt/mcuboot",
          "--entrypoint", "git", reference,
          "-C", "/opt/mcuboot", "rev-parse", "HEAD",
      ]
  ).stdout.strip()
  if commit != lock["ELIXIR_BUILDER_MCUBOOT_COMMIT"]:
    fail(f"pinned mcuboot tooling commit mismatch: {commit}")

  run_docker(
      [
          "run", "--rm", "--platform", lock["ELIXIR_BUILDER_PLATFORM"],
          "--network", "none", "--user", f"{os.getuid()}:{os.getgid()}",
          "-v", f"{image_path}:/image:ro",
          "--entrypoint", "python3", reference,
          lock["ELIXIR_BUILDER_IMGTOOL_PATH"], "verify", "/image",
      ]
  )


def main(script_dir: Path, repository_root: Path) -> int:
  parser = argparse.ArgumentParser(
      prog="elixir-release-verify.sh",
      description=(
          "Verify an ElixirTime application DFU archive against the frozen "
          "release bundle produced by elixir-build.sh."
      ),
      epilog=(
          "The ZIP is never accepted on its own. The archive directory (or "
          "--artifacts-dir) must contain elixir-build-provenance.json, CMakeCache.txt, "
          "the application MCUboot image, map and ELF. Recovery images, maps and ELFs "
          "are read from --recovery-artifacts-dir when supplied, otherwise from the "
          "same directory. Source identity, configuration, profile, version and every "
          "artifact hash are checked. MCUboot hashes are checked with the recorded "
          "pinned builder imgtool, not with an arbitrary current-checkout "
          "tools/mcuboot tree. The pinned builder image must already be present "
          "locally; pull that exact digest before verification. There is no "
          "host-tool fallback.\n\n"
          "Role-separated archive example:\n"
          "  elixir-release-verify.sh --profile normal \\\n"
          "    --artifacts-dir candidate/application \\\n"
          "    --recovery-artifacts-dir candidate/recovery-build \\\n"
          "    candidate/application/pinetime-mcuboot-app-dfu-<version>.zip\n"
          "Use --profile study explicitly for a study candidate; the default is normal."
      ),
      formatter_class=argparse.RawDescriptionHelpFormatter,
  )
  parser.add_argument("--profile", choices=("normal", "study"), default=None)
  parser.add_argument("--source", type=Path, default=repository_root)
  parser.add_argument("--artifacts-dir", type=Path, default=None)
  parser.add_argument(
      "--recovery-artifacts-dir",
      type=Path,
      default=None,
      help=(
          "directory holding recovery-build images, maps and ELFs; defaults to "
          "--artifacts-dir for a flat release bundle"
      ),
  )
  parser.add_argument("archive", type=Path, help="application DFU ZIP to verify")
  args = parser.parse_args(sys.argv[3:])

  profile = args.profile or "normal"
  archive = args.archive.expanduser().resolve()
  if not archive.is_file():
    fail(f"archive is not a regular file: {archive}")
  artifacts_dir = (args.artifacts_dir or archive.parent).expanduser().resolve()
  if not artifacts_dir.is_dir():
    fail(f"artifact directory is not a directory: {artifacts_dir}")
  recovery_dir = (
      args.recovery_artifacts_dir.expanduser().resolve()
      if args.recovery_artifacts_dir is not None
      else artifacts_dir
  )
  if not recovery_dir.is_dir():
    fail(f"recovery artifact directory is not a directory: {recovery_dir}")

  lock = load_lock(script_dir / "elixir-build.lock")
  provenance_candidates = [artifacts_dir / "elixir-build-provenance.json"]
  if artifacts_dir.parent != artifacts_dir:
    provenance_candidates.append(artifacts_dir.parent / "elixir-build-provenance.json")
  provenance_path = next((path for path in provenance_candidates if path.is_file()), None)
  if provenance_path is None:
    fail(
        f"missing provenance beside the application artifacts: {provenance_candidates[0]}; "
        "pass the release-bundle application directory, not a bare or copied ZIP"
    )
  provenance = read_json(provenance_path)
  if provenance.get("schema") != "elixirtime-build-provenance":
    fail("unrecognized provenance schema")
  if provenance.get("schema_version") != 1:
    fail(f"unsupported provenance schema version: {provenance.get('schema_version')}")
  if provenance.get("profile") != profile:
    fail(
        f"provenance profile is {provenance.get('profile')!r}, "
        f"but verification requested {profile!r}"
    )

  match = re.fullmatch(r"pinetime-mcuboot-app-dfu-([0-9]+\.[0-9]+\.[0-9]+)\.zip", archive.name)
  if match is None:
    fail(
        "refusing a non-application archive name; expected "
        "pinetime-mcuboot-app-dfu-<version>.zip"
    )
  version = match.group(1)

  source = args.source.expanduser().resolve()
  if not source.is_dir():
    fail(f"source checkout not found: {source}")
  current_source = source_identity(source)
  if not current_source["clean"]:
    fail("source checkout has uncommitted changes; cannot bind this candidate")
  if current_source["version"] != version:
    fail(
        f"archive version {version} does not match source project version "
        f"{current_source['version']}"
    )
  recorded_source = provenance.get("source")
  if not isinstance(recorded_source, dict):
    fail("provenance has no source identity")
  if recorded_source.get("clean") is not True:
    fail("provenance does not record a clean source checkout")
  for key in ("head", "tree", "identity_sha256", "index_sha256", "version", "submodules"):
    if recorded_source.get(key) != current_source.get(key):
      fail(
          f"source identity mismatch for {key}: provenance={recorded_source.get(key)!r}, "
          f"current={current_source.get(key)!r}"
      )

  builder = provenance.get("builder")
  if not isinstance(builder, dict):
    fail("provenance has no builder identity")
  expected_builder = {
      "reference": lock["ELIXIR_BUILDER_REFERENCE"],
      "image_id": lock["ELIXIR_BUILDER_IMAGE_ID"],
      "platform": lock["ELIXIR_BUILDER_PLATFORM"],
      "source_tag": lock.get("ELIXIR_BUILDER_SOURCE_TAG"),
      "source_commit": lock.get("ELIXIR_BUILDER_SOURCE_COMMIT"),
  }
  for key, expected in expected_builder.items():
    if builder.get(key) != expected:
      fail(f"builder {key} does not match the pinned lock")
  tools = builder.get("tools")
  if not isinstance(tools, dict):
    fail("provenance has no builder tool identities")
  expected_tools = {
      "cmake": lock["ELIXIR_BUILDER_CMAKE_VERSION"],
      "make": lock["ELIXIR_BUILDER_MAKE_VERSION"],
      "python": lock["ELIXIR_BUILDER_PYTHON_VERSION"],
      "nrfutil": lock["ELIXIR_BUILDER_NRFUTIL_VERSION"],
      "gcc": lock["ELIXIR_BUILDER_GCC_VERSION"],
      "sdk": lock["ELIXIR_BUILDER_SDK_PATH"],
      "imgtool_path": lock["ELIXIR_BUILDER_IMGTOOL_PATH"],
      "imgtool_sha256": lock["ELIXIR_BUILDER_IMGTOOL_SHA256"],
      "mcuboot_commit": lock["ELIXIR_BUILDER_MCUBOOT_COMMIT"],
  }
  for key, expected in expected_tools.items():
    if tools.get(key) != expected:
      fail(f"builder tool {key} does not match the pinned lock")

  configuration = provenance.get("build", {}).get("configuration")
  if not isinstance(configuration, dict):
    fail("provenance has no exact build configuration")
  expected_configuration = {
      "CMAKE_BUILD_TYPE": "Release",
      "ARM_NONE_EABI_TOOLCHAIN_PATH": lock["ELIXIR_BUILDER_GCC_PATH"],
      "NRF5_SDK_PATH": lock["ELIXIR_BUILDER_SDK_PATH"],
      "BUILD_DFU": "ON",
      "BUILD_RESOURCES": "OFF",
      "ELIXIR_HR_STUDY": "ON" if profile == "study" else "OFF",
      "MCUBOOT_IMGTOOL_PATH": lock["ELIXIR_BUILDER_IMGTOOL_PATH"],
  }
  if configuration != expected_configuration:
    fail(f"provenance configuration mismatch: {configuration!r}")

  cache_path = artifacts_dir / "CMakeCache.txt"
  if not cache_path.is_file():
    fail(f"missing CMakeCache.txt beside the archive: {cache_path}")
  cache_entry = provenance.get("build", {}).get("cmake_cache")
  if not isinstance(cache_entry, dict) or cache_entry.get("file") != "CMakeCache.txt":
    fail("provenance has no CMakeCache entry")
  if cache_entry.get("sha256") != sha256(cache_path):
    fail("CMakeCache.txt hash does not match provenance")
  cache = cache_values(cache_path)
  for key in ("BUILD_DFU", "BUILD_RESOURCES", "ELIXIR_HR_STUDY"):
    if key not in cache:
      fail(f"CMake cache is missing {key}")
  for key, expected in expected_configuration.items():
    if key in {"BUILD_DFU", "BUILD_RESOURCES", "ELIXIR_HR_STUDY"}:
      continue
    if cache.get(key) != expected:
      fail(f"CMake cache {key}={cache.get(key)!r}, expected {expected!r}")
  if bool_value(cache.get("BUILD_DFU", "")) != "ON":
    fail("CMake cache does not record BUILD_DFU=ON")
  if bool_value(cache.get("BUILD_RESOURCES", "")) != "OFF":
    fail("CMake cache does not record BUILD_RESOURCES=OFF")
  if bool_value(cache.get("ELIXIR_HR_STUDY", "")) != expected_configuration["ELIXIR_HR_STUDY"]:
    fail("CMake cache study setting does not match the requested profile")
  if cache.get("CMAKE_HOME_DIRECTORY") not in {None, "/sources"}:
    fail("CMake cache was not generated from the read-only /sources mount")

  names = {
      "app_zip": archive.name,
      "app_image": f"pinetime-mcuboot-app-image-{version}.bin",
      "app_elf": f"pinetime-mcuboot-app-{version}.out",
      "app_map": f"pinetime-mcuboot-app-{version}.map",
      "recovery_zip": f"pinetime-mcuboot-recovery-dfu-{version}.zip",
      "recovery_image": f"pinetime-mcuboot-recovery-image-{version}.bin",
      "recovery_elf": f"pinetime-mcuboot-recovery-{version}.out",
      "recovery_map": f"pinetime-mcuboot-recovery-{version}.map",
  }
  artifacts = provenance.get("artifacts")
  if not isinstance(artifacts, dict):
    fail("provenance has no artifact table")
  paths: dict[str, Path] = {}
  optional_artifacts = {"recovery_zip"}
  for key, name in names.items():
    entry = artifacts.get(key)
    if not isinstance(entry, dict):
      fail(f"provenance is missing artifact {key}")
    if entry.get("file") != name:
      fail(f"provenance artifact {key} names {entry.get('file')!r}, expected {name!r}")
    containing_dir = recovery_dir if key.startswith("recovery_") else artifacts_dir
    path = containing_dir / name
    if not path.is_file():
      if key in optional_artifacts:
        continue
      fail(f"missing required sidecar artifact: {path}")
    if entry.get("sha256") != sha256(path):
      fail(f"artifact hash mismatch for {key}: {path}")
    if entry.get("size") != path.stat().st_size:
      fail(f"artifact size mismatch for {key}: {path}")
    paths[key] = path

  if sha256(archive) != artifacts["app_zip"]["sha256"]:
    fail("the supplied application ZIP does not match the provenance-bound ZIP")

  for key in ("app_elf", "recovery_elf"):
    data = paths[key].read_bytes()
    if len(data) < 52 or data[:4] != b"\x7fELF":
      fail(f"not an ELF file: {paths[key]}")
    if data[4] != 1 or data[5] != 1 or struct.unpack_from("<H", data, 18)[0] != 40:
      fail(f"unexpected ELF identity: {paths[key]}")

  app_map = paths["app_map"].read_text(encoding="utf-8", errors="replace")
  if "WatchFaceTerminal" not in app_map:
    fail("Terminal watch face is not linked into the application")
  details = "Screens::HeartRateDetails::Refresh()"
  if details not in app_map:
    fail("missing read-only heart-rate details screen")
  recovery_map = paths["recovery_map"].read_text(encoding="utf-8", errors="replace")
  if "HeartRateDetails.cpp.o" in recovery_map or "Screens::HeartRateDetails::" in recovery_map:
    fail("heart-rate details screen linked into recovery")
  if provenance.get("acquisition_policy") != "baseline-fresh3-v1":
    fail("incorrect acquisition policy for this candidate")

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
      fail(f"removed feature is linked into the application: {marker}")

  study_object = "ElixirHrStudyService.cpp.o" in app_map
  study_symbol = "ElixirHrStudyService::" in app_map
  if profile == "study":
    if not (study_object and study_symbol):
      fail("study profile requested but ElixirHrStudyService is not linked")
  elif study_object or study_symbol:
    fail("normal profile requested but ElixirHrStudyService is linked")

  app_image_bytes = paths["app_image"].read_bytes()
  if b"ElixirTime" not in app_image_bytes:
    fail("application image is missing the ElixirTime Device Information marker")

  mcuboot = provenance.get("mcuboot")
  if not isinstance(mcuboot, dict):
    fail("provenance has no MCUboot verification record")
  app_version, app_hash = verify_mcuboot(paths["app_image"])
  recovery_version, recovery_hash = verify_mcuboot(paths["recovery_image"])
  if app_version != mcuboot.get("app_header_version"):
    fail("application MCUboot header version does not match provenance")
  if recovery_version != mcuboot.get("recovery_header_version"):
    fail("recovery MCUboot header version does not match provenance")
  if app_hash != mcuboot.get("app_embedded_sha256"):
    fail("application MCUboot embedded hash does not match provenance")
  if recovery_hash != mcuboot.get("recovery_embedded_sha256"):
    fail("recovery MCUboot embedded hash does not match provenance")

  verify_zip(paths["app_zip"], paths["app_image"], "application")
  if "recovery_zip" in paths:
    verify_zip(paths["recovery_zip"], paths["recovery_image"], "recovery")

  imgtool = provenance.get("imgtool")
  if not isinstance(imgtool, dict):
    fail("provenance has no imgtool identity")
  if imgtool.get("path") != lock["ELIXIR_BUILDER_IMGTOOL_PATH"]:
    fail("provenance imgtool path does not match the pinned lock")
  if imgtool.get("sha256") != lock["ELIXIR_BUILDER_IMGTOOL_SHA256"]:
    fail("provenance imgtool hash does not match the pinned lock")
  if imgtool.get("mcuboot_commit") != lock["ELIXIR_BUILDER_MCUBOOT_COMMIT"]:
    fail("provenance mcuboot tooling commit does not match the pinned lock")

  # Repeat MCUboot verification with exactly the recorded pinned tool. This is
  # deliberately not a current-checkout tools/mcuboot invocation.
  verify_with_pinned_imgtool(paths["app_image"], lock)
  verify_with_pinned_imgtool(paths["recovery_image"], lock)

  print("ElixirTime release candidate verified")
  print(f"Profile:        {profile}")
  print(f"Version:        {version}")
  print(f"Source:         {provenance['source']['head']} (clean identity match)")
  print(f"Source identity:{provenance['source']['identity_sha256']}")
  print(f"Builder:        {lock['ELIXIR_BUILDER_REFERENCE']}")
  print(f"Builder image:  {lock['ELIXIR_BUILDER_IMAGE_ID']}")
  print(f"imgtool:        {lock['ELIXIR_BUILDER_IMGTOOL_SHA256']} ({lock['ELIXIR_BUILDER_MCUBOOT_COMMIT']})")
  print(f"Application:    {artifacts['app_zip']['sha256']}")
  print(f"MCUboot:        application 1.0.0, recovery 1.0.0; embedded SHA-256 verified")
  print(
      "Profile check:  "
      + ("ElixirHrStudyService linked (study only)" if profile == "study"
         else "ElixirHrStudyService absent (normal)")
  )
  if profile == "normal":
    print("READY: send only this ZIP with the approved application-DFU workflow.")
  else:
    print("READY: study candidate only; do not use it as a normal ElixirTime release.")
  return 0


try:
  raise SystemExit(main(Path(sys.argv[1]), Path(sys.argv[2])))
except VerificationError as error:
  print(f"elixir-release-verify: {error}", file=sys.stderr)
  raise SystemExit(1)
PY
