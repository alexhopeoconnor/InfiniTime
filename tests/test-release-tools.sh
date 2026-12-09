#!/usr/bin/env bash
# Run the host-side release tooling checks. No firmware build or Bluetooth
# access is performed here; synthetic MCUboot/DFU fixtures exercise the parsers.
set -euo pipefail

readonly script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
readonly repo_root="$(cd -- "$script_dir/.." && pwd)"

bash -n "$repo_root/scripts/elixir-build.sh"
bash -n "$repo_root/scripts/elixir-release-verify.sh"
bash -n "$repo_root/scripts/local-env.sh"

"$repo_root/scripts/elixir-build.sh" --help >/dev/null
"$repo_root/scripts/elixir-release-verify.sh" --help >/dev/null
"$repo_root/scripts/hr-study/manual-count.py" --help >/dev/null
bash "$repo_root/tests/test-local-env.sh"

cd "$repo_root"
python3 -B -m unittest discover \
  -s tests/release-tools \
  -t tests/release-tools \
  -p 'test_*.py' \
  -v
