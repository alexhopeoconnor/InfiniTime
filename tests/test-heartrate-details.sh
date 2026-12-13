#!/usr/bin/env bash
# Exercise the real LVGL object tree, event dispatch and allocator on the host.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
build="$(mktemp -d)"
trap 'rm -rf -- "$build"' EXIT
cd "$build"
sed -E 's/(#define LV_MEM_CUSTOM +)1/\10/; s/(#define LV_TICK_CUSTOM +)1/\10/; s/(#define LV_FONT_MONTSERRAT_20 +)0/\11/' \
  "$root/src/libs/lv_conf.h" > lv_conf.h
flags=(-DLV_CONF_PATH="$build/lv_conf.h" -I"$root/src/libs")
# Release validation supplies the actual generated firmware font. On a fresh
# source checkout use the 20px LVGL font to test the same lifecycle.
if [[ -n "${HR_TEST_FONT:-}" ]]; then
  cc "${flags[@]}" -c "$HR_TEST_FONT" -o actual_font.o
else
  flags+=(-Djetbrains_mono_bold_20=lv_font_montserrat_20)
fi
find "$root/src/libs/lvgl/src" -name '*.c' -print0 |
  xargs -0 -P 4 -I{} bash -c 'src="$1"; shift; cc -w "$@" -c "$src" -o "$(basename "$src").o"' _ '{}' "${flags[@]}"
c++ -std=c++17 -Wall -Wextra -Werror "${flags[@]}" -I"$root/tests/heartrate-controller/stubs" -I"$root/src" \
  "$root/tests/heartrate-controller/details.cpp" "$root/src/displayapp/screens/Screen.cpp" \
  "$root/src/displayapp/screens/HeartRateDetails.cpp" "$root/src/components/heartrate/HeartRateController.cpp" \
  ./*.o -o details
./details
