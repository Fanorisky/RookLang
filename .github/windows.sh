#!/usr/bin/env bash
set -euo pipefail
# mingw64 does not publish nlohmann-json, so install the same headers the SDK vendors.
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
curl --retry 3 -fsSL -o "$work/json.tar.xz" https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
echo "42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa  $work/json.tar.xz" | sha256sum -c
tar -C "$work" -xf "$work/json.tar.xz"
cmake -S "$work/json" -B "$work/json-build" -G Ninja -DJSON_BuildTests=OFF
cmake --install "$work/json-build" --prefix "$work/json-sdk"
export CMAKE_PREFIX_PATH="$work/json-sdk${CMAKE_PREFIX_PATH:+;$CMAKE_PREFIX_PATH}"
# The executables of an SDK must start without the MinGW libraries.
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXE_LINKER_FLAGS=-static \
  -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build -j 3
ctest --test-dir build --output-on-failure -j 2
# certutil is a Windows program, so MSYS2 must not translate its options.
MSYS2_ARG_CONV_EXCL="*" python tests/trust.py build/rook.exe
tools/package-windows.sh build dist
