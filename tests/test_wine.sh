#!/bin/bash
# A single-route debug run. The whole release is tested via test_launcher.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
root=${ZORN_VK_ROOT:-"$HOME/.local/share/zorn-woa/gpu282"}
export WINEPREFIX="$root/wine-test" WINEDEBUG=-all WINEDLLOVERRIDES='vulkan-1=n;winemenubuilder.exe=;mscoree,mshtml='
if [[ ${1:-} != --run ]];then ZORN_HOST_WINE=1 bash build.sh x86_64;fi
cd "$root/x86_64"
compiler=${ZORN_D3DCOMPILER_X64:-"$root/compiler-x64.dll"}
test -f "$compiler"
ln -sfn "$(realpath "$compiler")" d3dcompiler_47.dll
export WINEDLLOVERRIDES="d3dcompiler_47=n;$WINEDLLOVERRIDES"
unset VK_DRIVER_FILES VK_ICD_FILENAMES
export VK_LOADER_DEBUG=error,warn,driver
key='HKLM\Software\Khronos\Vulkan\Drivers'
wine reg add "$key" /v "Z:${PWD//\//\\}\\zorn.json" /t REG_DWORD /d 0 /f
wine reg add "$key" /v 'C:\windows\system32\winevulkan.json' /t REG_DWORD /d 1 /f
run=direct$RANDOM$RANDOM.txt
printf '@echo off\r\ncd /d "Z:%s"\r\nZornVk.exe --guard >C:\\%s 2>&1\r\n' "$(echo "$PWD" | tr / '\\')" "$run" >"$WINEPREFIX/drive_c/gow.cmd"
timeout 125 wine explorer /desktop=Zorn282,1100x880 cmd /d /c 'C:\gow.cmd' </dev/null
log="$WINEPREFIX/drive_c/$run"
cat "$log"
grep -q '^PASS Vulkan Win32 WSI' "$log"
grep -q '^vk.guard.exit=0x00000000' "$log"
