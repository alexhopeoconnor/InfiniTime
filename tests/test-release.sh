#!/usr/bin/env bash
set -euo pipefail
repo_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_root"
bash tests/test-ppg.sh
bash tests/test-heartrate-task.sh
bash tests/heartrate-controller/run.sh
bash tests/test-heartrate-details.sh
bash tests/test-firmware-release.sh
bash tests/test-release-tools.sh
