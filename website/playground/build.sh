#!/usr/bin/env bash
# Rebuilds public/playground/rook.js and rook.wasm. Activate Emscripten first.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
build="${BUILD_DIR:-/tmp/rook-playground}"
emcmake cmake -S "$here" -B "$build" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF "$@"
cmake --build "$build" --target playground -j "$(nproc)"
cp "$build/rook.js" "$build/rook.wasm" "$here/../public/playground/"
