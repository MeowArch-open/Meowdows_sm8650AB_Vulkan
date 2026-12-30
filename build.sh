#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
umask 077
root=${ZORN_VK_ROOT:-"$HOME/.local/share/zorn-woa/gpu282"}
arch=${1:-aarch64}
case "$arch" in
aarch64|x86_64) ;;
*) exit 2;;
esac
out="$root/$arch"
if [[ ${ZORN_HOST_FL10:-0} == 1 ]]; then
  [[ $arch == x86_64 && ${ZORN_HOST_WINE:-} == 1 ]] || exit 3
  out="$root/x86_64-fl10"
fi
mkdir -p "$out/obj"
bin="$root/llvm/bin/$arch-w64-mingw32-clang++"
common=(-DZORN_WSI -std=c++17 -g0 -O2 -Wall -Wextra -Werror -I"$root/headers/include" -I"$out/obj" -I. -Ibackend -isystem "$root/SPIRV-Cross" -ffunction-sections -fdata-sections)
link=(-static -s -Wl,--gc-sections -Wl,--no-insert-timestamp)
backend=backend/backend.cpp
if [[ "$arch" == x86_64 && ${ZORN_HOST_WINE:-} == 1 ]]; then
  # Host integration only. Never allow the test adapter selection on ARM64.
  sed -e '/^#include "adapter.h"/{s/.*/[[maybe_unused]] constexpr uint32_t vendor = 0, deviceId = 0;/;}' -e 's/desc.VendorId != vendor || desc.DeviceId != deviceId ||/desc.VendorId != 0x10de ||/;s/^constexpr uint32_t vendor =/[[maybe_unused]] constexpr uint32_t vendor =/' "$backend" > "$out/obj/host.cpp"
  backend="$out/obj/host.cpp"
  if [[ ${ZORN_HOST_FL10:-0} == 1 ]]; then
    # Request only FL10 from Wine's actual D3D11 device, as a G280 regression.
    sed -i 's/CREATE_DEVICE_BGRA_SUPPORT, want, 2,/CREATE_DEVICE_BGRA_SUPPORT, want+1, 1,/' "$backend"
  fi
fi
build(){
    local name=$1 file=$2
    "$bin" "${common[@]}" -c "$file" -o "$out/obj/$name.o"
}
build shader shader.cpp & jobs=($!)
build icd icd.cpp & jobs+=($!)
build backend "$backend" & jobs+=($!)
build runtime runtime/runtime.cpp & jobs+=($!)
python3 client/gen.py "$out/obj"
for j in "${jobs[@]}"; do wait "$j";done
"$bin" "${link[@]}" -shared -o "$out/zorn-vk.dll" "$out/obj"/{icd,runtime,shader,backend}.o "$root/spirv-$arch/spirv.a" -ld3dcompiler_47 -ld3d11 -ldxgi -luser32
"$bin" "${common[@]}" "${link[@]}" client/main.cpp -luser32 -lgdi32 -ldwmapi -ladvapi32 -o "$out/ZornVk.exe"
cp "$root/loader-$arch/loader/vulkan-1.dll" zorn.json "$out/"
for f in "$out/"{vulkan-1.dll,zorn-vk.dll,ZornVk.exe}; do
  llvm-readobj --file-headers --coff-exports --coff-imports "$f" >"$out/obj/$(basename "$f").pe"
  if [[ $arch == aarch64 ]];then grep -q 'Format: COFF-ARM64' "$out/obj/$(basename "$f").pe";fi
done
