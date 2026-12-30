#!/bin/bash
set -euo pipefail
root=${ZORN_VK_ROOT:-"$HOME/.local/share/zorn-woa/gpu282"}
cd "$root"
for arch in "${@:-aarch64}"; do
    bin="$root/llvm/bin/$arch-w64-mingw32"
    build="spirv-$arch"
    mkdir -p "$build"
    jobs=()
    for f in spirv_cross spirv_glsl spirv_parser spirv_cross_parsed_ir spirv_cfg spirv_hlsl; do
        if [[ ! -s "$build/$f.o" || SPIRV-Cross/$f.cpp -nt "$build/$f.o" ]];then
            "$bin-clang++" -std=c++17 -O2 -g0 -ffunction-sections -fdata-sections -c SPIRV-Cross/$f.cpp -o "$build/$f.o" &
            jobs+=($!)
        fi
    done
    for j in "${jobs[@]}";do wait "$j";done
    "$root/llvm/bin/llvm-ar" rcs "$build/spirv.a" "$build"/*.o
done
