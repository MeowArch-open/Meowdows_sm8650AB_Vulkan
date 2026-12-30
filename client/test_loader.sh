#!/bin/bash
# Windows-only loader path regression run through x64 Wine. No registry edits.
set -euo pipefail
cd "$(dirname "$0")"
umask 077
t=$(mktemp -d)
export WINEPREFIX="$t/prefix" WINEDEBUG=-all WINEDLLOVERRIDES='vulkan-1=n;winemenubuilder.exe=;mscoree,mshtml='
trap 'wineserver -w || true; rm -r -- "$t"' EXIT
root=${ZORN_VK_ROOT:-"$HOME/.local/share/zorn-woa/gpu282"}
headers="$root/headers/include"
test -s "$headers/vulkan/vulkan.h"
python3 -B gen.py "$t"
"$root/llvm/bin/x86_64-w64-mingw32-clang++" -std=c++17 -O2 -Wall -Wextra -Werror -static \
  -I"$headers" -I"$t" main.cpp -o "$t/client.exe"
cp "$root/loader-x86_64/loader/vulkan-1.dll" "$t/"
mkdir "$t/cwd"
cd "$t/cwd"
# A present but incorrect DLL here must not influence the sibling-only lookup.
cp ../vulkan-1.dll zorn-vk.dll
expect(){
    local rc=0
    ZORN_DIRECT="$1" timeout 45s wine ../client.exe >"$t/log" 2>&1 || rc=$?
    if ! grep -q "^vk.loader.mode=$2" "$t/log" || [[ $3 != any && $rc != "$3" ]] || [[ $rc == 124 ]];then
        cat "$t/log"
        exit 1
    fi
    printf 'PASS ZORN_DIRECT=%s selected %s (exit %s)\n' "$1" "$2" "$rc"
}
expect 1 direct-exclusive 24
cp zorn-vk.dll ../zorn-vk.dll
expect 1 direct-exclusive 25
expect 01 manifest any
expect 0 manifest any
