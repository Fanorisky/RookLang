#!/usr/bin/env bash
# Test the exact archives given to users after moving the SDK away from the checkout.
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
build=$(realpath "$1")
python=$2
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
unset ROOK_HOME
"$repo/tools/package.sh" "$build" "$temp/release files"
cd "$temp/release files"
sha256sum --check ./*-SHA256SUMS.txt
version=$("$build/rook" --version | awk '{print $2}')
name="rook-$version"
sdk="$name-linux-$(uname -m)"
tar -xzf "$sdk.tar.gz"
tar -xzf "$name-source.tar.gz"
test -f "$name/CMakeLists.txt"
test -x "$name/tools/package.sh"
test -s "$name/LICENSE"
test -s "$name/deps/CastleVM/CMakeLists.txt"
test -s "$name/deps/CastleVM/src/runtime/runtime.cpp"
test -s "$name/deps/CastleVM/cmake/vendor/mbedtls-3.6.8.tar.gz"
test ! -e "$name/deps/CastleVM/.git"
cmp "$name/deps/CastleVM/LICENSE" "$sdk/share/licenses/CastleVM/LICENSE"
cmp "$name/cmake/licenses/nlohmann-json.txt" "$sdk/share/licenses/nlohmann-json/LICENSE"
test -s "$sdk/share/licenses/CastleVM/MbedTLS.txt"
test -s "$sdk/share/licenses/CastleVM/llhttp.txt"
cmp "$name/deps/CastleVM/include/rook/plugin.h" "$sdk/include/rook/plugin.h"
test -s "$sdk/lib/cmake/RookPlugin/RookPluginConfig.cmake"
test -s "$sdk/docs/plugins.md"
test -s "$name/registry/index.json"
test -s "$name/SECURITY.md"
cmp "$name/CHANGELOG.md" "$sdk/CHANGELOG.md"
cmp "$name/LICENSE" "$sdk/LICENSE"
cmp "$name/SECURITY.md" "$sdk/SECURITY.md"
mv "$sdk" "$temp/moved sdk"
mv "$name" "$temp/source tree"

cd "$temp"
prefix="$temp/moved sdk"
export PATH="$prefix/bin:$PATH"
test "$(command -v rook)" = "$prefix/bin/rook"
test "$(command -v castlevm)" = "$prefix/bin/castlevm"
test "$(rook --version)" = "$("$build/rook" --version)"
test "$(castlevm --version)" = "$("$build/castlevm" --version)"
"$python" "$prefix/tests/documentation.py" "$prefix/bin/rook"
rook build "$temp/source tree/examples/hello.rook" -o hello.rbc
test "$(castlevm hello.rbc)" = "$(rook run "$prefix/examples/hello.rook")"
rook search scoreboard --offline | grep -F "scoreboard@1.0.0"
rook new sample
(cd sample && ROOK_PKG_CACHE="$temp/empty" rook add registry:scoreboard --offline &&
    ROOK_PKG_CACHE="$temp/fresh" rook install --frozen --offline && rook remove scoreboard)
rook test sample
rook build sample --native
test "$(sample/out/sample)" = 'Hello, Rook!'
rook new demo_plugin --plugin
ROOK_PKG_CACHE="$temp/plugins" rook test demo_plugin --offline --trust-plugins
rook new native_app
(
    cd native_app
    cp "$prefix/tests/registry_plugins.rook" src/main.rook
    export ROOK_PKG_CACHE="$temp/registry-cache"
    for package in mathx sqlite box2d; do
        rook add "registry:$package@1.0.0" --offline
    done
    cp rook.lock ../original.lock
    export ROOK_PKG_CACHE="$temp/new-registry-cache"
    rook install --offline --frozen
    rook check --offline --frozen
    cmp rook.lock ../original.lock
    test ! -e "$ROOK_PKG_CACHE/native"
)
if ldd "$prefix/bin/rook" "$prefix/bin/castlevm" sample/out/sample | grep -Ei 'lib(SDL|png)'; then
    echo "The standalone SDK must not depend on Castrel's graphics stack" >&2
    exit 1
fi
