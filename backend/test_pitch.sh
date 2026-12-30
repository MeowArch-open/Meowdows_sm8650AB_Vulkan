#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
umask 077
ulimit -c 0
root=${ZORN_VK_ROOT:-"$HOME/.local/share/zorn-woa/gpu282"}
tree=${MEOW_GPU_TREE:?set MEOW_GPU_TREE to the GPU zorn checkout}
out=${ZORN_DWM_OUT:-"$tree/gpu-next/dwm/out"}
d=$(mktemp -d)
trap 'rm -rf -- "$d"' EXIT
clang++ -std=c++17 -O2 -DZORN_WIDE_APERTURE -I"$tree" -I"$out" \
    -ffunction-sections -Wl,--gc-sections "$tree/gpu-next/packets.cpp" test_pitch.cpp -o "$d/test"
"$d/test"
