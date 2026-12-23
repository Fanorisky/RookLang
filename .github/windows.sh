#!/usr/bin/env bash
set -euo pipefail
export PATH=/usr/bin:/bin
export LANG=C.UTF-8
export TMPDIR=/tmp
export CMAKE_GENERATOR=Ninja
curl -fsSL -o json.tar.xz https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
echo '42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa  json.tar.xz' | sha256sum -c
tar xf json.tar.xz
cmake -S json -B json-build -DJSON_BuildTests=OFF -DCMAKE_INSTALL_PREFIX=/usr/local
cmake --install json-build
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 3
ctest --test-dir build --output-on-failure -j 2
