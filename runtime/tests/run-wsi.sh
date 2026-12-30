#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
ulimit -c 0
scratch=$(mktemp -d)
trap 'if [[ -f "$scratch/test" ]]; then unlink "$scratch/test"; fi; rmdir "$scratch"' EXIT
flags=(-std=c++17 -Wall -Wextra -Werror -DZORN_WSI -O1 -g -fno-omit-frame-pointer)
if [[ ${SANITIZE:-1} != 0 ]]; then
    flags+=(-fsanitize=undefined,address -fno-sanitize-recover=all)
fi
"${CXX:-g++}" "${flags[@]}" tests/wsi.cpp -o "$scratch/test"
"$scratch/test"
