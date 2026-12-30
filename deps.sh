#!/bin/bash
set -euo pipefail
root=${ZORN_VK_ROOT:-"$HOME/.local/share/zorn-woa/gpu282"}
mkdir -p "$root"; cd "$root"; umask 077
fetch(){
    local path=$1 url=$2 hash=$3
    if [[ ! -s $path ]];then curl -fLSs --retry 2 --max-time 450 "$url" -o "$path.part"; mv "$path.part" "$path";fi
    printf "%s  %s\n" "$hash" "$path" | sha256sum --check
}
fetch tool.tar.xz https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/llvm-mingw-20261215-ucrt-ubuntu-22.04-x86_64.tar.xz 7f4e94c4c3a22644d55d161c15c3c0cb4aae2373a83af87e460bb8c0af7058be
if [[ ! -x llvm/bin/aarch64-w64-mingw32-clang++ ]];then mkdir -p llvm; tar xf tool.tar.xz -C llvm --strip-components=1;fi
source_tar(){
    fetch "$1.tar.gz" "https://codeload.github.com/KhronosGroup/$1/tar.gz/refs/tags/$2" "$3"
    mkdir -p "$1"
    tar xf "$1.tar.gz" -C "$1" --strip-components=1
}
source_tar Vulkan-Headers v1.4.328 3ad56d387179b47dd632432ccf989bbb69773e1d732692b7bbad9c4d36aa1304
source_tar Vulkan-Loader v1.4.328 07b5bae70dabdd2ee5a0fdaea95f72dac9561ddd768b0739d4af6cb8771e9ac8
source_tar SPIRV-Cross vulkan-sdk-1.4.328.1 5b1149927e40a67396b440711543a3b1f9d004c844ca7293582a72c01cb69756
cmake -G Ninja -S Vulkan-Headers -B header-build -DCMAKE_INSTALL_PREFIX="$root/headers" -DVULKAN_HEADERS_ENABLE_TESTS=OFF
cmake --install header-build >header-install.log
for arch in "${@:-aarch64}"; do
  bin="$root/llvm/bin/$arch-w64-mingw32"
  cmake -G Ninja -S Vulkan-Loader -B "loader-$arch" -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR="$arch" \
   -DCMAKE_C_COMPILER="$bin-clang" -DCMAKE_RC_COMPILER="$bin-windres" -DCMAKE_PREFIX_PATH="$root/headers" \
   -DCMAKE_BUILD_TYPE=Release -DUSE_MASM=OFF -DUSE_GAS=OFF -DBUILD_TESTS=OFF
  cmake --build "loader-$arch" --target vulkan -j4
done
