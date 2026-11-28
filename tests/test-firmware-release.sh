#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "$0")/.." && pwd)"
test_dir="$repo_root/tests/firmware-release"
build_dir="$(mktemp -d "${TMPDIR:-/tmp}/pinetime-firmware-release.XXXXXX")"
trap 'rm -rf -- "$build_dir"' EXIT

cxx="${CXX:-c++}"
common_flags=(-std=c++17 -Wall -Wextra -Werror -I"$test_dir/stubs" -I"$build_dir" -I"$repo_root/src")

mkdir -p "$build_dir/displayapp/apps"
sed -e 's/@USERAPP_TYPES@/Apps::StopWatch, Apps::Alarm, Apps::Timer, Apps::Steps/' \
    -e 's/@WATCHFACE_TYPES@/WatchFace::Terminal/' \
    "$repo_root/src/displayapp/apps/Apps.h.in" > "$build_dir/displayapp/apps/Apps.h"

echo "== FSService regressions =="
"$cxx" "${common_flags[@]}" \
  "$test_dir/fsservice_test.cpp" \
  "$repo_root/src/components/ble/FSService.cpp" \
  -o "$build_dir/fsservice-test"
"$build_dir/fsservice-test"

echo "== BLE notification regressions =="
"$cxx" "${common_flags[@]}" \
  "$test_dir/ble_service_test.cpp" \
  "$repo_root/src/components/ble/HeartRateService.cpp" \
  "$repo_root/src/components/ble/MotionService.cpp" \
  "$repo_root/src/components/ble/BleController.cpp" \
  -o "$build_dir/ble-service-test"
"$build_dir/ble-service-test"

echo "== Timer wake-lock regressions =="
"$cxx" "${common_flags[@]}" \
  "$test_dir/timer_wakelock_test.cpp" \
  "$repo_root/src/displayapp/screens/Timer.cpp" \
  "$repo_root/src/components/timer/Timer.cpp" \
  "$repo_root/src/systemtask/WakeLock.cpp" \
  -o "$build_dir/timer-wakelock-test"
"$build_dir/timer-wakelock-test"

echo "== Notification preview transitions =="
"$cxx" "${common_flags[@]}" \
  "$test_dir/notifications_preview_test.cpp" \
  "$repo_root/src/displayapp/screens/Notifications.cpp" \
  "$repo_root/src/systemtask/WakeLock.cpp" \
  -o "$build_dir/notifications-preview-test"
"$build_dir/notifications-preview-test"

echo "All firmware release regressions passed"
