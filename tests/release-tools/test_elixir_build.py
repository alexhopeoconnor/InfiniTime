from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True

from fixtures import (
    BUILDER_REFERENCE,
    VERSION,
    create_artifacts,
    create_source,
    fake_env,
    run,
)

REPO_ROOT = Path(__file__).resolve().parents[2]
BUILD_SCRIPT = REPO_ROOT / "scripts" / "elixir-build.sh"
VERIFY_SCRIPT = REPO_ROOT / "scripts" / "elixir-release-verify.sh"


class BuildScriptTests(unittest.TestCase):
  def setUp(self):
    self.temp = tempfile.TemporaryDirectory()
    self.root = Path(self.temp.name)

  def tearDown(self):
    self.temp.cleanup()

  def test_help_is_available_without_docker_or_source(self):
    result = run([str(BUILD_SCRIPT), "--help"])
    self.assertEqual(result.returncode, 0)
    self.assertIn("--profile normal|study", result.stdout)
    self.assertIn("read-only", result.stdout)

  def test_source_identity_reports_clean_commit_and_ignored_tools(self):
    source = create_source(self.root / "source")
    ignored = source / "tools" / "mcuboot" / "extra.py"
    ignored.write_text("# ignored but hashed for audit\n", encoding="utf-8")
    result = run(
        [str(BUILD_SCRIPT), "--print-source-identity", "--source", str(source)],
        env=fake_env(self.root),
    )
    self.assertEqual(result.returncode, 0, result.stderr)
    identity = json.loads(result.stdout)
    self.assertTrue(identity["clean"])
    self.assertEqual(identity["version"], VERSION)
    self.assertEqual(len(identity["head"]), 40)
    self.assertEqual(identity["source_tools_mcuboot"]["present"], True)

  def test_source_identity_rejects_dirty_worktree(self):
    source = create_source(self.root / "source")
    (source / "mutation-marker").write_text("dirty\n", encoding="utf-8")
    result = run(
        [str(BUILD_SCRIPT), "--print-source-identity", "--source", str(source)],
        env=fake_env(self.root),
    )
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("not clean", result.stderr)

  def build_env(self, profile: str = "normal") -> tuple[Path, Path, dict]:
    source = create_source(self.root / "source")
    artifacts = create_artifacts(self.root / "fixture-artifacts", profile=profile)
    return source, artifacts, fake_env(self.root, artifacts=artifacts)

  def test_relative_build_dir_is_rejected(self):
    source, _, env = self.build_env()
    result = run(
        [
            str(BUILD_SCRIPT),
            "--profile",
            "normal",
            "--build-dir",
            "relative/out",
            "--source",
            str(source),
        ],
        env=env,
    )
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("absolute", result.stderr)

  def test_build_dir_inside_source_is_rejected(self):
    source, _, env = self.build_env()
    result = run(
        [
            str(BUILD_SCRIPT),
            "--profile",
            "normal",
            "--build-dir",
            str(source / "build"),
            "--source",
            str(source),
        ],
        env=env,
    )
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("outside the source", result.stderr)

  def test_nonempty_build_dir_is_rejected(self):
    source, _, env = self.build_env()
    build_dir = self.root / "out"
    build_dir.mkdir()
    (build_dir / "stale").write_text("stale\n", encoding="utf-8")
    result = run(
        [
            str(BUILD_SCRIPT),
            "--profile",
            "normal",
            "--build-dir",
            str(build_dir),
            "--source",
            str(source),
        ],
        env=env,
    )
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("not empty", result.stderr)

  def test_successful_build_records_bound_provenance(self):
    source, _, env = self.build_env("normal")
    build_dir = self.root / "out"
    result = run(
        [
            str(BUILD_SCRIPT),
            "--profile",
            "normal",
            "--build-dir",
            str(build_dir),
            "--source",
            str(source),
        ],
        env=env,
    )
    self.assertEqual(result.returncode, 0, result.stderr)
    release = build_dir / "release"
    provenance = json.loads((release / "elixir-build-provenance.json").read_text(encoding="utf-8"))
    self.assertEqual(provenance["schema"], "elixirtime-build-provenance")
    self.assertEqual(provenance["profile"], "normal")
    self.assertEqual(provenance["source"]["version"], VERSION)
    self.assertEqual(provenance["builder"]["reference"], BUILDER_REFERENCE)
    self.assertEqual(provenance["mcuboot"]["app_header_version"], "1.0.0")
    self.assertEqual(provenance["mcuboot"]["recovery_header_version"], "1.0.0")
    self.assertFalse(provenance["profile_checks"]["study_object_present"])
    for key in ("app_zip", "app_image", "app_elf", "app_map", "recovery_zip", "recovery_image", "recovery_elf", "recovery_map"):
      entry = provenance["artifacts"][key]
      self.assertTrue((release / entry["file"]).is_file(), key)
    self.assertTrue((release / "CMakeCache.txt").is_file())
    self.assertTrue((release / "tool-identities.txt").is_file())
    docker_log = (self.root / "fake-docker.log").read_text(encoding="utf-8")
    self.assertIn("imgtool.py verify", docker_log)
    self.assertIn("--parallel 4", docker_log)

  def test_midbuild_source_mutation_is_detected(self):
    source, _, env = self.build_env("normal")
    env["FAKE_MUTATE"] = str(source / "mutation-marker")
    build_dir = self.root / "out"
    result = run(
        [
            str(BUILD_SCRIPT),
            "--profile",
            "normal",
            "--build-dir",
            str(build_dir),
            "--source",
            str(source),
        ],
        env=env,
    )
    self.assertNotEqual(result.returncode, 0)
    self.assertIn("changed or became dirty", result.stderr)
    self.assertFalse((build_dir / "release" / "elixir-build-provenance.json").exists())

  def test_study_profile_links_study_service(self):
    source, _, env = self.build_env("study")
    build_dir = self.root / "out"
    result = run(
        [
            str(BUILD_SCRIPT),
            "--profile",
            "study",
            "--build-dir",
            str(build_dir),
            "--source",
            str(source),
        ],
        env=env,
    )
    self.assertEqual(result.returncode, 0, result.stderr)
    provenance = json.loads(
        (build_dir / "release" / "elixir-build-provenance.json").read_text(encoding="utf-8")
    )
    self.assertEqual(provenance["profile"], "study")
    self.assertTrue(provenance["profile_checks"]["study_object_present"])
    self.assertTrue(provenance["profile_checks"]["study_symbol_present"])
    self.assertEqual(provenance["build"]["configuration"]["ELIXIR_HR_STUDY"], "ON")


if __name__ == "__main__":
  unittest.main()
