#!/bin/bash
# Exercise the exact packaged batch file on the private x64 Wine reference.
set -euo pipefail
cd "$(dirname "$0")/.."
root=${ZORN_VK_ROOT:-"$HOME/.local/share/zorn-woa/gpu282"}
export WINEPREFIX="$root/wine-test" WINEDEBUG=-all WINEDLLOVERRIDES='vulkan-1=n;winemenubuilder.exe=;mscoree,mshtml='
app="$WINEPREFIX/drive_c/Program Files/ZornVK282"
source="$root/x86_64"
report="$root/last-launch.txt"
opts=()
if [[ ${ZORN_HOST_FL10:-0} == 1 ]];then
  source="$root/x86_64-fl10"
  report="$root/last-fl10.txt"
  opts=(--fl10)
fi
mkdir -p "$app"
# The built-in Wine compiler lacks RWByteAddressBuffer.Load. Keep an
# already installed Microsoft x64 compiler confined to this Wine prefix.
compiler=${ZORN_D3DCOMPILER_X64:-"$root/compiler-x64.dll"}
test -f "$compiler"
llvm-readobj --file-headers "$compiler" |grep -q 'IMAGE_FILE_MACHINE_AMD64'
export WINEDLLOVERRIDES="d3dcompiler_47=n;$WINEDLLOVERRIDES"
ln -sfn "$(realpath "$compiler")" "$app/d3dcompiler_47.dll"
cp "$source/"{ZornVk.exe,zorn-vk.dll,vulkan-1.dll,zorn.json} "$app/"
cp tests/test.cmd "$WINEPREFIX/drive_c/test282.cmd"
key='HKLM\Software\Khronos\Vulkan\Drivers'
wine reg add "$key" /v 'C:\windows\system32\winevulkan.json' /t REG_DWORD /d 1 /f
wine reg add "$key" /v 'C:\Program Files\ZornVK282\zorn.json' /t REG_DWORD /d 0 /f
wine reg add "$key" /v "Z:$(echo "$root/x86_64" | tr / '\\')\\zorn.json" /t REG_DWORD /d 1 /f
trap 'wine reg delete "$key" /v "C:\Program Files\ZornVK282\zorn.json" /f >/dev/null' EXIT
touch "$root/launch.begin"
# A managed child window keeps the host compositor from tiling the game over
# the entire ultrawide monitor. All rendering still uses real DXGI calls.
printf '@echo off\r\ncall C:\\test282.cmd <nul >C:\\report282.txt 2>&1\r\n' >"$WINEPREFIX/drive_c/run282.cmd"
timeout 235 wine explorer /desktop=Zorn282,1100x880 cmd /d /c 'C:\run282.cmd' < /dev/null
cat "$WINEPREFIX/drive_c/report282.txt"
mapfile -t logs < <(find "$WINEPREFIX/drive_c/users" -path '*/ZornVK282/Run-*.txt' -newer "$root/launch.begin")
test 1 -eq "${#logs[@]}"
tr -d '\r' <"${logs[0]}" > "$report"
test "$(grep -c '^PASS Vulkan 1.0 offscreen' "$report")" = 2
test "$(grep -c '^vk.guard.exit=0x00000000' "$report")" = 2
test "$(grep -c '^icd.dxbc=' "$report")" = 32
test "$(grep -c '^vk.readback .* samples=16 bad=0$' "$report")" = 44
grep -x 'result=PASS' "$report"
python3 -B tests/analyze.py --wine "${opts[@]}" "$report"
echo 'PASS Wine guarded launcher, dual route, 704 offscreen samples and 12 visible phases'
