#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
ulimit -c 0
umask 077
root=${ZORN_VK_ROOT:-"$HOME/.local/share/zorn-woa/gpu282"}
d=$(mktemp -d)
trap 'rm -rf -- "$d"' EXIT
cxx="$root/llvm/bin/aarch64-w64-mingw32-clang++"
flags=(-std=c++17 -O2 -fno-rtti -fno-exceptions -Wall -Wextra -Werror -I"$root/headers/include")
for mode in offscreen wsi; do
    if [[ $mode == wsi ]]; then
        flags+=(-DZORN_WSI)
    fi
    # Validate production diagnostics before building the stdio-free mock OS.
    "$cxx" "${flags[@]}" -fsyntax-only backend.cpp
    "$cxx" "${flags[@]}" -DZORN_WSI_REPLAY -c backend.cpp -o "$d/backend.o"
    "$cxx" "${flags[@]}" -c test_driver.cpp -o "$d/entry.o"
    "$cxx" -nostdlib -Wl,-e,start -Wl,--subsystem,console -o "$d/test.exe" "$d/backend.o" "$d/entry.o" \
        -ldxgi -ld3d11 -lkernel32 -luser32 -lucrtbase
    python3 -B replay.py "$d/test.exe" "$mode"
done
