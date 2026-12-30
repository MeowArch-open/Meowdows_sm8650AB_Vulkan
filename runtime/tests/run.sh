#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
ulimit -c 0
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
compiler="${CXX:-g++}"
flags=(-std=c++17 -Wall -Wextra -Werror -O1 -g -fno-omit-frame-pointer -I"$scratch")
if [[ ${SANITIZE:-1} != 0 ]]; then
    flags+=(-fsanitize=undefined,address -fno-sanitize-recover=all)
fi
python3 -B ../client/gen.py "$scratch"
"$compiler" "${flags[@]}" -shared -fPIC -fvisibility=hidden ../icd.cpp runtime.cpp tests/mock.cpp -o "$scratch/mock.so"
"$compiler" "${flags[@]}" tests/test.cpp -ldl -o "$scratch/test"
printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/mock.so","api_version":"1.0.0"}}\n' "$scratch" >"$scratch/mock.json"
export VK_DRIVER_FILES="$scratch/mock.json" VK_ICD_FILENAMES="$scratch/mock.json"
export VK_LOADER_LAYERS_DISABLE='~implicit~'
"$scratch/test" "$scratch/mock.so"
