#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
root=${ZORN_VK_ROOT:-"$HOME/.local/share/zorn-woa/gpu282"}
export WINEPREFIX="$root/wine-test" WINEDEBUG=-all WINEDLLOVERRIDES='winemenubuilder.exe=;mscoree,mshtml='
for arch in x86_64 aarch64;do
 "$root/llvm/bin/$arch-w64-mingw32-clang++" -DZORN_WSI -std=c++17 -O2 -static -Wall -Wextra -Werror \
  -I"$root/headers/include" tests/test_surface.cpp -o "$root/surface-test-$arch.exe" -luser32
done
timeout 35s wine "$root/surface-test-x86_64.exe"
