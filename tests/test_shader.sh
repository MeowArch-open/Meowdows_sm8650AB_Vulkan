#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
root=${ZORN_VK_ROOT:-"$HOME/.local/share/zorn-woa/gpu282"}
export WINEPREFIX="$root/wine-test" WINEDEBUG=-all WINEDLLOVERRIDES='winemenubuilder.exe=;mscoree,mshtml='
out="$root/shaders"
mkdir -p "$out"
python3 client/gen.py "$out"
sed '/auto src=c.compile();/a\        static int index=0; const char *paths[]={"vertex.hlsl","fragment.hlsl","alternate.hlsl","texture.hlsl","mesh.hlsl","material.hlsl","coverageVS.hlsl","coveragePS.hlsl","update.hlsl"};FILE *f=fopen(paths[index++],"wb");if(!f)abort();fwrite(src.data(),1,src.size(),f);fclose(f);' shader.cpp >"$out/compiler.cpp"
"$root/llvm/bin/x86_64-w64-mingw32-clang++" -std=c++17 -O2 -static -I. -I"$out" -I"$root/headers/include" -isystem "$root/SPIRV-Cross" \
    "$out/compiler.cpp" tests/dump_test.cpp "$root/spirv-x86_64/spirv.a" -ld3dcompiler_47 -o "$out/compiler-test.exe"
compiler=${ZORN_D3DCOMPILER_X64:-"$root/compiler-x64.dll"}
ln -sfn "$(realpath "$compiler")" "$out/d3dcompiler_47.dll"
export WINEDLLOVERRIDES="d3dcompiler_47=n;$WINEDLLOVERRIDES"
cd "$out"
timeout 35 wine ./compiler-test.exe
