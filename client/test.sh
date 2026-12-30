#!/bin/bash
# Host reference uses real Vulkan and checks API validation messages.
# Only the optional Windows build is cross compiled. No phone access.
set -euo pipefail
cd "$(dirname "$0")"
umask 077
ulimit -c 0
t=$(mktemp -d)
trap 'rm -r -- "$t"' EXIT
root=${ZORN_VK_ROOT:-"$HOME/.local/share/zorn-woa/gpu282"}
headers="$root/headers/include"
test -s "$headers/vulkan/vulkan.h"
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -I"$headers" -I"$t")
g++ "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=all test_geometry.cpp -o "$t/geometry"
"$t/geometry"
python3 -B gen.py "$t"
g++ "${flags[@]}" -DZORN_TEST_PIXELS -fsanitize=undefined -fno-sanitize-recover=all main.cpp -o "$t/reference" -ldl
unset ZORN_REQUIRE_ZORN ZORN_TEST_BAD_SAMPLE
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation VK_LAYER_VALIDATE_SYNC=1 \
    "$t/reference" 2>&1 | tee "$t/log"
test "$(grep -c '^vk.controls .* damaged=64 stale=4 ' "$t/log")" -eq 22
test "$(grep -c '^vk.controls .* flipped=1$' "$t/log")" -eq 20
test "$(grep -c '^vk.readback .* samples=16 bad=0$' "$t/log")" -eq 22
grep -qx 'vk.advanced.end depth=PASS msaa=PASS compute=PASS' "$t/log"
grep -qx 'vk.advanced dispatch=3 words=768 guards=128 bad=0' "$t/log"
grep -qx 'vk.advanced d24s8=1 samples=4 edge=64 bad=0' "$t/log"
grep -q '^PASS Vulkan 1.0 offscreen ' "$t/log"
if grep -Eiq 'VUID-|SYNC-HAZARD|Validation (Error|Warning)|UNASSIGNED-|loader.*error' "$t/log"; then exit 1; fi
rc=0
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation VK_LAYER_VALIDATE_SYNC=1 \
  ZORN_TEST_BAD_SAMPLE=1 "$t/reference" >"$t/mismatch" 2>&1 || rc=$?
test "$rc" = 62
grep -qx 'vk.recopy tag=6 first=62 second=0' "$t/mismatch"
grep -qx 'vk.offscreen cases=22 failed=1 samples=352' "$t/mismatch"
test "$(grep -c '^vk.evidence tag=6 ' "$t/mismatch")" -eq 1
test "$(grep -c '^vk.readback ' "$t/mismatch")" -eq 23
if grep -Eiq '^PASS|VUID-|SYNC-HAZARD|Validation (Error|Warning)|UNASSIGNED-|loader.*error' "$t/mismatch";then exit 1;fi
echo 'PASS one bad sample, fresh copy without redraw, all 22 cases attempted, original exit 62 retained'
if ! grep -q 'name=Zorn' "$t/log";then
    rc=0
    ZORN_REQUIRE_ZORN=1 "$t/reference" >"$t/no-gpu" || rc=$?
    test "$rc" = 17
    grep -q 'no Zorn adapter' "$t/no-gpu"
    echo 'PASS forced device selection rejects non-Zorn hardware'
fi
if [[ ${1:-} == --windows ]];then
    "$root/llvm/bin/aarch64-w64-mingw32-clang++" "${flags[@]}" -static main.cpp -o "$t/client.exe"
    "$root/llvm/bin/llvm-readobj" --coff-imports "$t/client.exe" >"$t/imports"
    grep -q 'Format: COFF-ARM64' "$t/imports"
    if grep '  Name:' "$t/imports"|grep -Eiv 'KERNEL32\.dll|api-ms-win-crt-.*\.dll';then exit 1;fi
    echo 'PASS ARM64 build. Only KERNEL32 and UCRT imports'
    for arch in aarch64 x86_64;do
        "$root/llvm/bin/$arch-w64-mingw32-clang++" "${flags[@]}" -static -DZORN_WSI \
            main.cpp -o "$t/$arch.exe" -luser32 -lgdi32 -ldwmapi -ladvapi32
        "$root/llvm/bin/llvm-readobj" --coff-imports "$t/$arch.exe" >"$t/imports"
        if grep '  Name:' "$t/imports"|grep -Eiv 'KERNEL32\.dll|api-ms-win-crt-.*\.dll|USER32\.dll|GDI32\.dll|dwmapi\.dll|advapi32\.dll';then exit 1;fi
        if grep -Eq 'Symbol: (BitBlt|StretchBlt|SetPixel|SetDIBits|StretchDIBits)' "$t/imports";then exit 1;fi
        echo "PASS $arch WSI build and import check"
    done
fi
