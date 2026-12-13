from __future__ import annotations

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile

sys.dont_write_bytecode = True

from fixtures import (
    MCUBOOT_COMMIT,
    VERSION,
    build_bundle,
    create_source,
    fake_env,
    mcuboot_image_bytes,
    run,
    sha256,
    write_cmake_cache,
    write_dfu_zip,
)

REPO_ROOT = Path(__file__).resolve().parents[2]
BUILD_SCRIPT = REPO_ROOT / "scripts" / "elixir-build.sh"
VERIFY_SCRIPT = REPO_ROOT / "scripts" / "elixir-release-verify.sh"


class VerifyTests(unittest.TestCase):
  @classmethod
  def setUpClass(cls):
    cls.class_temp = tempfile.TemporaryDirectory()
    class_root = Path(cls.class_temp.name)
    cls.normal_bundle, cls.normal_source, cls.normal_env = build_bundle(
        script=BUILD_SCRIPT, root=class_root / "normal", profile="normal"
    )
    cls.study_bundle, cls.study_source, cls.study_env = build_bundle(
        script=BUILD_SCRIPT, root=class_root / "study", profile="study"
    )

  @classmethod
  def tearDownClass(cls):
    cls.class_temp.cleanup()

  def setUp(self):
    self.temp = tempfile.TemporaryDirectory()
    self.root = Path(self.temp.name)
    self.bundle = self.root / "bundle"
    shutil.copytree(self.normal_bundle, self.bundle)
    self.source = self.root / "source"
    shutil.copytree(self.normal_source, self.source)
    self.archive = self.bundle / f"pinetime-mcuboot-app-dfu-{VERSION}.zip"

  def tearDown(self):
    self.temp.cleanup()

  def verify(self, *, profile: str | None = None, source: Path | None = None, archive: Path | None = None, artifacts: Path | None = None, recovery: Path | None = None, env: dict | None = None):
    command = [str(VERIFY_SCRIPT)]
    if profile is not None:
      command += ["--profile", profile]
    command += ["--source", str(source or self.source)]
    if artifacts is not None:
      command += ["--artifacts-dir", str(artifacts)]
    if recovery is not None:
      command += ["--recovery-artifacts-dir", str(recovery)]
    command.append(str(archive or self.archive))
    return run(command, env=env or self.normal_env)

  def provenance(self, bundle: Path | None = None) -> dict:
    return json.loads(((bundle or self.bundle) / "elixir-build-provenance.json").read_text(encoding="utf-8"))

  def write_provenance(self, value: dict, bundle: Path | None = None) -> None:
    ((bundle or self.bundle) / "elixir-build-provenance.json").write_text(
        json.dumps(value, indent=2, sort_keys=True) + "\n", encoding="utf-8"
    )

  def refresh_artifact_hashes(self) -> None:
    value = self.provenance()
    for entry in value["artifacts"].values():
      path = self.bundle / entry["file"]
      entry["sha256"] = sha256(path)
      entry["size"] = path.stat().st_size
    self.write_provenance(value)

  def test_normal_bundle_passes_default_and_explicit(self):
    for profile in (None, "normal"):
      result = self.verify(profile=profile)
      self.assertEqual(result.returncode, 0, result.stderr)
      self.assertIn("ElixirTime release candidate verified", result.stdout)
      self.assertIn("ElixirHrStudyService absent", result.stdout)

  def test_forbidden_foreground_screen(self):
    path = self.bundle / self.provenance()["artifacts"]["app_map"]["file"]
    with path.open("a") as output:
      output.write("Pinetime::Applications::Screens::HeartRate::Refresh()")
    self.refresh_artifact_hashes()
    self.assertIn("removed feature", self.verify().stderr)

  def test_details_required_in_app_and_excluded_from_recovery(self):
    app = self.bundle / self.provenance()["artifacts"]["app_map"]["file"]
    recovery = self.bundle / self.provenance()["artifacts"]["recovery_map"]["file"]
    recovery.write_bytes(app.read_bytes())
    self.refresh_artifact_hashes()
    self.assertIn("linked into recovery", self.verify().stderr)
    app.write_text("WatchFaceTerminal")
    self.refresh_artifact_hashes()
    self.assertIn("missing read-only", self.verify().stderr)

  def test_study_bundle_requires_explicit_study_and_passes(self):
    study_bundle = self.root / "study-bundle"
    shutil.copytree(self.study_bundle, study_bundle)
    study_archive = study_bundle / f"pinetime-mcuboot-app-dfu-{VERSION}.zip"
    implicit = run(
        [
            str(VERIFY_SCRIPT),
            "--source",
            str(self.study_source),
            str(study_archive),
        ],
        env=self.study_env,
    )
    self.assertNotEqual(implicit.returncode, 0)
    self.assertIn("profile", implicit.stderr.lower())

    explicit = run(
        [
            str(VERIFY_SCRIPT),
            "--profile",
            "study",
            "--source",
            str(self.study_source),
            str(study_archive),
        ],
        env=self.study_env,
    )
    self.assertEqual(explicit.returncode, 0, explicit.stderr)
    self.assertIn("study candidate only", explicit.stdout)

  def test_study_archive_is_rejected_as_normal(self):
    study_bundle = self.root / "study-bundle"
    shutil.copytree(self.study_bundle, study_bundle)
    study_archive = study_bundle / f"pinetime-mcuboot-app-dfu-{VERSION}.zip"
    result = run(
        [
            str(VERIFY_SCRIPT),
            "--source",
            str(self.study_source),
            str(study_archive),
        ],
        env=self.study_env,
    )
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("profile", result.stderr.lower())

  def test_normal_archive_is_rejected_as_study(self):
    result = self.verify(profile="study")
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("profile", result.stderr.lower())

  def test_zip_alone_is_never_accepted(self):
    lonely = self.root / "lonely"
    lonely.mkdir()
    copy = lonely / self.archive.name
    shutil.copy2(self.archive, copy)
    result = self.verify(archive=copy, artifacts=lonely)
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("missing provenance", result.stderr)

  def test_missing_provenance_cache_map_and_elf_fail(self):
    for missing in ("elixir-build-provenance.json", "CMakeCache.txt", f"pinetime-mcuboot-app-{VERSION}.map", f"pinetime-mcuboot-app-{VERSION}.out"):
      bundle = self.root / f"missing-{missing}"
      shutil.copytree(self.bundle, bundle)
      (bundle / missing).unlink()
      result = self.verify(archive=bundle / self.archive.name, artifacts=bundle)
      self.assertNotEqual(result.returncode, 0, missing)

  def test_stale_source_identity_and_dirty_source_fail(self):
    value = self.provenance()
    value["source"]["head"] = "0" * 40
    self.write_provenance(value)
    stale = self.verify()
    self.assertNotEqual(stale.returncode, 0)
    self.assertIn("source identity mismatch", stale.stderr)

    dirty_source = self.root / "dirty-source"
    shutil.copytree(self.source, dirty_source)
    (dirty_source / "mutation-marker").write_text("dirty\n", encoding="utf-8")
    dirty = self.verify(source=dirty_source)
    self.assertNotEqual(dirty.returncode, 0)
    self.assertIn("uncommitted changes", dirty.stderr)

  def test_message_version_mismatch_fails(self):
    wrong_source = self.root / "wrong-source"
    shutil.copytree(self.source, wrong_source)
    cmake = wrong_source / "CMakeLists.txt"
    cmake.write_text(cmake.read_text().replace(VERSION, "1.16.12"), encoding="utf-8")
    result = self.verify(source=wrong_source)
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("does not match source project version", result.stderr)

  def test_substituted_zip_image_is_rejected(self):
    with zipfile.ZipFile(self.archive, "a") as archive:
      archive.writestr(f"pinetime-mcuboot-app-image-{VERSION}.bin", b"substituted image")
    result = self.verify()
    self.assertNotEqual(result.returncode, 0)
    self.assertTrue(
        "artifact hash mismatch" in result.stderr or "unexpected" in result.stderr.lower()
    )

  def test_substituted_manifest_is_rejected_after_hash_rebind(self):
    image = self.bundle / f"pinetime-mcuboot-app-image-{VERSION}.bin"
    write_dfu_zip(self.archive, image, manifest_override={"bin_file": "wrong.bin"})
    self.refresh_artifact_hashes()
    result = self.verify()
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("bin_file mismatch", result.stderr)

  def test_non_application_archive_is_rejected(self):
    recovery = self.bundle / f"pinetime-mcuboot-recovery-dfu-{VERSION}.zip"
    result = self.verify(archive=recovery)
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("non-application archive", result.stderr)

  def test_missing_sidecar_hash_and_builder_mismatch_fail(self):
    value = self.provenance()
    value["artifacts"]["app_zip"]["sha256"] = "0" * 64
    self.write_provenance(value)
    result = self.verify()
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("hash mismatch", result.stderr.lower())

  def test_mcuboot_corruption_and_wrong_header_version_fail(self):
    image = self.bundle / f"pinetime-mcuboot-app-image-{VERSION}.bin"
    image.write_bytes(mcuboot_image_bytes(corrupt_hash=True))
    write_dfu_zip(self.archive, image)
    self.refresh_artifact_hashes()
    corrupt = self.verify()
    self.assertNotEqual(corrupt.returncode, 0)
    self.assertIn("MCUboot embedded SHA-256 mismatch", corrupt.stderr)

    image.write_bytes(mcuboot_image_bytes(version=(1, 1, 0, 0)))
    write_dfu_zip(self.archive, image)
    self.refresh_artifact_hashes()
    wrong_version = self.verify()
    self.assertNotEqual(wrong_version.returncode, 0)
    self.assertIn("MCUboot header version", wrong_version.stderr)

  def test_cache_profile_and_configuration_mismatch_fail(self):
    cache = self.bundle / "CMakeCache.txt"
    cache.write_text(
        cache.read_text().replace("ELIXIR_HR_STUDY:BOOL=OFF", "ELIXIR_HR_STUDY:BOOL=ON"),
        encoding="utf-8",
    )
    value = self.provenance()
    value["build"]["cmake_cache"]["sha256"] = sha256(cache)
    self.write_provenance(value)
    result = self.verify()
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("study", result.stderr)

  def test_missing_cache_key_fails(self):
    cache = self.bundle / "CMakeCache.txt"
    cache.write_text(
        "\n".join(line for line in cache.read_text().splitlines() if not line.startswith("BUILD_RESOURCES:")),
        encoding="utf-8",
    )
    value = self.provenance()
    value["build"]["cmake_cache"]["sha256"] = sha256(cache)
    self.write_provenance(value)
    result = self.verify()
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("BUILD_RESOURCES", result.stderr)

  def test_missing_or_wrong_imgtool_identity_fails(self):
    value = self.provenance()
    value["imgtool"]["sha256"] = "0" * 64
    self.write_provenance(value)
    result = self.verify()
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("imgtool", result.stderr)

  def test_role_separated_application_and_recovery_directories_pass(self):
    application = self.root / "application"
    recovery = self.root / "recovery-build"
    application.mkdir()
    recovery.mkdir()
    # The archive contract may keep provenance at the candidate root; the app
    # directory keeps the application artifacts and CMakeCache.
    shutil.copy2(
        self.bundle / "elixir-build-provenance.json",
        self.root / "elixir-build-provenance.json",
    )
    for name in (
        "CMakeCache.txt",
        f"pinetime-mcuboot-app-dfu-{VERSION}.zip",
        f"pinetime-mcuboot-app-image-{VERSION}.bin",
        f"pinetime-mcuboot-app-{VERSION}.out",
        f"pinetime-mcuboot-app-{VERSION}.map",
    ):
      shutil.copy2(self.bundle / name, application / name)
    for name in (
        f"pinetime-mcuboot-recovery-dfu-{VERSION}.zip",
        f"pinetime-mcuboot-recovery-image-{VERSION}.bin",
        f"pinetime-mcuboot-recovery-{VERSION}.out",
        f"pinetime-mcuboot-recovery-{VERSION}.map",
    ):
      shutil.copy2(self.bundle / name, recovery / name)
    archive = application / f"pinetime-mcuboot-app-dfu-{VERSION}.zip"
    result = self.verify(archive=archive, artifacts=application, recovery=recovery)
    self.assertEqual(result.returncode, 0, result.stderr)

    # The role-separated archive contract needs recovery images/maps/ELFs, not
    # necessarily a second recovery DFU ZIP.
    (recovery / f"pinetime-mcuboot-recovery-dfu-{VERSION}.zip").unlink()
    without_zip = self.verify(archive=archive, artifacts=application, recovery=recovery)
    self.assertEqual(without_zip.returncode, 0, without_zip.stderr)

    (recovery / f"pinetime-mcuboot-recovery-image-{VERSION}.bin").unlink()
    missing_recovery = self.verify(archive=archive, artifacts=application, recovery=recovery)
    self.assertNotEqual(missing_recovery.returncode, 0)
    self.assertIn("missing required sidecar artifact", missing_recovery.stderr)

  def test_pinned_imgtool_verification_is_invoked(self):
    result = self.verify()
    self.assertEqual(result.returncode, 0, result.stderr)
    log = (self.root / "fake-docker.log")
    # The fake docker log is per fixture root; the build used its own root.
    # Re-run with a log path that lives under this test's root.
    env = dict(self.normal_env)
    env["FAKE_DOCKER_LOG"] = str(log)
    result = self.verify(env=env)
    self.assertEqual(result.returncode, 0, result.stderr)
    text = log.read_text(encoding="utf-8")
    self.assertIn("imgtool.py verify", text)
    self.assertIn(f"pinetime-mcuboot-app-image-{VERSION}.bin:/image:ro", text)
    self.assertIn(f"pinetime-mcuboot-recovery-image-{VERSION}.bin:/image:ro", text)


if __name__ == "__main__":
  unittest.main()
