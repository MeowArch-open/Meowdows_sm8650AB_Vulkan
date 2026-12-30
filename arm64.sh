#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
umask 077
export ZORN_VK_ROOT="${ZORN_VK_ROOT:-$PWD/build}"
if [[ ${1:-} == --deps ]]; then bash deps.sh aarch64; fi
bash cross.sh aarch64
bash build.sh aarch64
