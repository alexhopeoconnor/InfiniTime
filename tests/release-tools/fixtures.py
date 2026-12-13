"""Shared fixtures for the release-tool tests.

These deliberately build tiny synthetic MCUboot/DFU artifacts. The build script
and verifier exercise their real parsing and identity logic without invoking
the ARM compiler or a real firmware build.
"""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import textwrap
import zipfile


VERSION = "1.16.14"
IMGTOOL_PATH = "/opt/mcuboot/scripts/imgtool.py"
IMGTOOL_SHA256 = "93b262777a50359b34d67431c9613c3b9d6507c5e7ba720d07c2d2f1e10a767b"
MCUBOOT_COMMIT = "cf5810201c84d6e266aeda2abdab80854066ac08"
BUILDER_REFERENCE = (
    "infinitime/infinitime-build@sha256:"
    "6b985250defd10af1e14a7b3e64ee9ce9e2320ac0b58c07804b733d63a76fcd3"
)
BUILDER_IMAGE_ID = "sha256:0ac74ef49086013ccd7a53a97cad1d317ae25557664c99ad56fc0c21713dc49d"
GCC_VERSION = (
    "arm-none-eabi-gcc (GNU Arm Embedded Toolchain 10.3-2021.10) "
    "10.3.1 20210824 (release)"
)


def sha256(path: Path) -> str:
  digest = hashlib.sha256()
  with path.open("rb") as stream:
    for chunk in iter(lambda: stream.read(1024 * 1024), b""):
      digest.update(chunk)
  return digest.hexdigest()


def run(command: list[str], cwd: Path | None = None, env: dict | None = None) -> subprocess.CompletedProcess:
  return subprocess.run(
      command,
      cwd=cwd,
      env=env,
      stdout=subprocess.PIPE,
      stderr=subprocess.PIPE,
      text=True,
      check=False,
  )


def create_source(root: Path, version: str = VERSION) -> Path:
  root.mkdir(parents=True, exist_ok=True)
  (root / "CMakeLists.txt").write_text(
      textwrap.dedent(
          f"""\
          cmake_minimum_required(VERSION 3.10)
          project(pinetime VERSION {version} LANGUAGES C CXX ASM)
          """
      ),
      encoding="utf-8",
  )
  (root / "tracked.txt").write_text("fixture source\n", encoding="utf-8")
  (root / "tools" / "mcuboot").mkdir(parents=True, exist_ok=True)
  (root / "tools" / "mcuboot" / "imgtool.py").write_text("# local ignored tool\n", encoding="utf-8")
  (root / ".gitignore").write_text("build/\n", encoding="utf-8")
  # No repository is created here. The tests use a metadata-only fake git in
  # PATH, so they never make a commit (signed or unsigned) in a temporary repo.
  return root


def mcuboot_image_bytes(
    *,
    payload: bytes | None = None,
    version: tuple[int, int, int, int] = (1, 0, 0, 0),
    corrupt_hash: bool = False,
) -> bytes:
  if payload is None:
    payload = b"ElixirTime fixture\n" + (b"\x00" * 180)
  header = struct.pack(
      "<IIHHIIBBHII",
      0x96F3B83D,
      0,
      32,
      0,
      len(payload),
      0,
      version[0],
      version[1],
      version[2],
      version[3],
      0,
  )
  digest = hashlib.sha256(header + payload).digest()
  if corrupt_hash:
    digest = bytes([digest[0] ^ 0xFF]) + digest[1:]
  tlv = struct.pack("<BBH", 0x10, 0, len(digest)) + digest
  tlv_info = struct.pack("<HH", 0x6907, 4 + len(tlv))
  return header + payload + tlv_info + tlv


def write_mcuboot_image(path: Path, **kwargs) -> None:
  path.write_bytes(mcuboot_image_bytes(**kwargs))


def write_elf(path: Path) -> None:
  ident = b"\x7fELF" + bytes([1, 1, 1, 0]) + b"\x00" * 8
  header = ident + struct.pack(
      "<HHIIIIIHHHHHH",
      2,
      40,
      1,
      0x08000000,
      52,
      0,
      0,
      52,
      0,
      0,
      0,
      0,
      0,
  )
  path.write_bytes(header + (b"\x00" * 64))


def write_map(path: Path, *, study: bool) -> None:
  lines = [
      "Archive member included to satisfy reference by file (symbol)",
      "src/displayapp/screens/WatchFaceTerminal.cpp.o",
      "                0x0000000000000000 WatchFaceTerminal::Refresh()",
  ]
  if "-app-" in path.name:
    lines.append("                0x00012000 Pinetime::Applications::Screens::HeartRateDetails::Refresh()")
  if study:
    lines += [
        "src/components/ble/ElixirHrStudyService.cpp.o",
        "                0x0000000000000000 ElixirHrStudyService::Init()",
    ]
  path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def write_cmake_cache(path: Path, *, study: bool, version: str = VERSION) -> None:
  values = [
      ("CMAKE_BUILD_TYPE:STRING", "Release"),
      ("CMAKE_HOME_DIRECTORY:INTERNAL", "/sources"),
      ("ARM_NONE_EABI_TOOLCHAIN_PATH:UNINITIALIZED", "/opt/gcc-arm-none-eabi-10.3-2021.10"),
      ("NRF5_SDK_PATH:UNINITIALIZED", "/opt/nRF5_SDK_15.3.0_59ac345"),
      ("BUILD_DFU:UNINITIALIZED", "ON"),
      ("BUILD_RESOURCES:UNINITIALIZED", "OFF"),
      ("ELIXIR_HR_STUDY:BOOL", "ON" if study else "OFF"),
      ("MCUBOOT_IMGTOOL_PATH:FILEPATH", IMGTOOL_PATH),
      ("CMAKE_PROJECT_VERSION:STATIC", version),
  ]
  path.write_text("\n".join(f"{key}={value}" for key, value in values) + "\n", encoding="utf-8")


def write_dfu_zip(path: Path, image: Path, *, version: str = VERSION, manifest_override: dict | None = None) -> None:
  application = {
      "bin_file": image.name,
      "dat_file": image.name[:-4] + ".dat",
      "init_packet_data": {
          "application_version": 0xFFFFFFFF,
          "device_revision": 0xFFFF,
          "device_type": 82,
          "firmware_crc16": 1,
          "softdevice_req": [65534],
      },
  }
  manifest = {"manifest": {"application": application, "dfu_version": 0.5}}
  if manifest_override is not None:
    manifest["manifest"]["application"].update(manifest_override)
  with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as archive:
    archive.writestr("manifest.json", json.dumps(manifest))
    archive.writestr(image.name, image.read_bytes())
    archive.writestr(image.name[:-4] + ".dat", b"fixture init packet")


def create_artifacts(root: Path, *, profile: str, version: str = VERSION) -> Path:
  src = root / "src"
  src.mkdir(parents=True, exist_ok=True)
  study = profile == "study"
  for kind in ("app", "recovery"):
    image = src / f"pinetime-mcuboot-{kind}-image-{version}.bin"
    write_mcuboot_image(image)
    write_map(src / f"pinetime-mcuboot-{kind}-{version}.map", study=study if kind == "app" else False)
    write_elf(src / f"pinetime-mcuboot-{kind}-{version}.out")
    write_dfu_zip(src / f"pinetime-mcuboot-{kind}-dfu-{version}.zip", image, version=version)
  write_cmake_cache(root / "CMakeCache.txt", study=study, version=version)
  return root


def fake_git_bin(bin_dir: Path) -> Path:
  bin_dir.mkdir(parents=True, exist_ok=True)
  path = bin_dir / "git"
  path.write_text(
      textwrap.dedent(
          """\
          #!/usr/bin/env python3
          from __future__ import annotations

          import os
          from pathlib import Path
          import sys

          args = sys.argv[1:]
          root = Path.cwd()
          while args and args[0] == "-C":
            root = Path(args[1])
            args = args[2:]

          head = os.environ.get("FAKE_GIT_HEAD", "a" * 40)
          tree = os.environ.get("FAKE_GIT_TREE", "b" * 40)

          if args == ["rev-parse", "HEAD"]:
            print(head)
            raise SystemExit(0)
          if args == ["rev-parse", "HEAD^{tree}"]:
            print(tree)
            raise SystemExit(0)
          if args == ["rev-parse", "--abbrev-ref", "HEAD"]:
            print("main")
            raise SystemExit(0)
          if args and args[0] == "status":
            if os.environ.get("FAKE_GIT_DIRTY") == "1" or (root / "mutation-marker").exists():
              sys.stdout.buffer.write(b" M tracked.txt\\0")
            raise SystemExit(0)
          if args and args[0] == "ls-files":
            entries = (
                b"100644 blob 1111111111111111111111111111111111111111\\t.gitignore\\0"
                b"100644 blob 2222222222222222222222222222222222222222\\tCMakeLists.txt\\0"
                b"100644 blob 3333333333333333333333333333333333333333\\ttracked.txt\\0"
                b"100644 blob 4444444444444444444444444444444444444444\\ttools/mcuboot/imgtool.py\\0"
            )
            sys.stdout.buffer.write(entries)
            raise SystemExit(0)
          if args and args[0] == "submodule":
            raise SystemExit(0)
          print(f"fake git: unsupported command {args}", file=sys.stderr)
          raise SystemExit(2)
          """
      ),
      encoding="utf-8",
  )
  path.chmod(0o755)
  return path


def fake_docker_bin(bin_dir: Path) -> Path:
  bin_dir.mkdir(parents=True, exist_ok=True)
  path = bin_dir / "docker"
  path.write_text(
      textwrap.dedent(
          """\
          #!/usr/bin/env python3
          from __future__ import annotations

          import os
          from pathlib import Path
          import shutil
          import sys

          args = sys.argv[1:]
          log = Path(os.environ["FAKE_DOCKER_LOG"])
          with log.open("a", encoding="utf-8") as stream:
            stream.write(" ".join(args) + "\\n")

          image_id = os.environ["FAKE_IMAGE_ID"]
          imgtool_hash = os.environ["FAKE_IMGTOOL_SHA256"]
          mcuboot_commit = os.environ["FAKE_MCUBOOT_COMMIT"]

          if args[:2] == ["image", "inspect"]:
            if "{{.Os}}/{{.Architecture}}" in args:
              print("linux/amd64")
            else:
              print(image_id)
            raise SystemExit(0)

          if args and args[0] == "pull":
            raise SystemExit(0)

          if not args or args[0] != "run":
            print(f"fake docker: unsupported command {args}", file=sys.stderr)
            raise SystemExit(2)

          entrypoint = None
          host_build = None
          host_source = None
          index = 0
          while index < len(args):
            if args[index] == "--entrypoint":
              entrypoint = args[index + 1]
              index += 2
              continue
            if args[index] == "-v":
              mount = args[index + 1]
              host, target = mount.split(":", 1)
              if target.startswith("/out/"):
                host_build = Path(host)
              elif target.startswith("/sources"):
                host_source = Path(host)
              index += 2
              continue
            index += 1

          joined = " ".join(args)
          if entrypoint == "sha256sum":
            print(f"{imgtool_hash}  /opt/mcuboot/scripts/imgtool.py")
            raise SystemExit(0)
          if entrypoint == "git":
            print(mcuboot_commit)
            raise SystemExit(0)
          if entrypoint == "python3":
            print("Image verified successfully")
            raise SystemExit(0)

          if "cmake -S /sources" in joined:
            artifacts = Path(os.environ["FAKE_ARTIFACTS"])
            assert host_build is not None
            host_build.mkdir(parents=True, exist_ok=True)
            (host_build / "src").mkdir(parents=True, exist_ok=True)
            for item in (artifacts / "src").iterdir():
              shutil.copy2(item, host_build / "src" / item.name)
            shutil.copy2(artifacts / "CMakeCache.txt", host_build / "CMakeCache.txt")
            mutate = os.environ.get("FAKE_MUTATE")
            if mutate:
              with open(mutate, "a", encoding="utf-8") as stream:
                stream.write("mutated during build\\n")
            print("fake build complete")
            raise SystemExit(0)

          print(
              "cmake=3.22.1\\n"
              "make=4.3\\n"
              "python=3.10.12\\n"
              "nrfutil=0.5.3.post16\\n"
              "gcc=arm-none-eabi-gcc (GNU Arm Embedded Toolchain 10.3-2021.10) "
              "10.3.1 20210824 (release)\\n"
              "sdk=/opt/nRF5_SDK_15.3.0_59ac345\\n"
              "imgtool_path=/opt/mcuboot/scripts/imgtool.py\\n"
              f"imgtool_sha256={imgtool_hash}\\n"
              f"mcuboot_commit={mcuboot_commit}"
          )
          raise SystemExit(0)
          """
      ),
      encoding="utf-8",
  )
  path.chmod(0o755)
  return path


def fake_env(root: Path, *, artifacts: Path | None = None) -> dict[str, str]:
  bin_dir = root / "fake-bin"
  fake_docker_bin(bin_dir)
  fake_git_bin(bin_dir)
  env = dict(os.environ)
  env.update(
      {
          "PATH": f"{bin_dir}:{env['PATH']}",
          "FAKE_DOCKER_LOG": str(root / "fake-docker.log"),
          "FAKE_IMAGE_ID": BUILDER_IMAGE_ID,
          "FAKE_IMGTOOL_SHA256": IMGTOOL_SHA256,
          "FAKE_MCUBOOT_COMMIT": MCUBOOT_COMMIT,
          "FAKE_GIT_HEAD": "c" * 40,
          "FAKE_GIT_TREE": "d" * 40,
      }
  )
  if artifacts is not None:
    env["FAKE_ARTIFACTS"] = str(artifacts)
  return env


def build_bundle(
    *,
    script: Path,
    root: Path,
    profile: str,
    version: str = VERSION,
) -> tuple[Path, Path, dict[str, str]]:
  source = create_source(root / "source", version=version)
  artifacts = create_artifacts(root / "fixture-artifacts", profile=profile, version=version)
  env = fake_env(root, artifacts=artifacts)
  build_dir = root / "build-out"
  result = run(
      [
          str(script),
          "--profile",
          profile,
          "--build-dir",
          str(build_dir),
          "--source",
          str(source),
      ],
      env=env,
  )
  if result.returncode != 0:
    raise AssertionError(f"fixture build failed:\nstdout:\n{result.stdout}\nstderr:\n{result.stderr}")
  return build_dir / "release", source, env
