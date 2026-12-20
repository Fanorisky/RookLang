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
cmp "$name/CHANGELOG.md" "$sdk/CHANGELOG.md"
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
rook new sample --game
rook test sample
rook build sample --native
sample/out/sample --headless --frames 2 --screenshot sample.png
test -s sample.png

rook test "$prefix/examples/relay"
for game in moonkeep relay; do
    if [[ "$game" == moonkeep ]]; then
        frames=550
        expected='Moonkeep cleared: 9/9, falls: 0'
    else
        frames=820
        expected='Neon Relay clear: 12/12 CELLS    BEST COMBO 12'
    fi
    flags=(--headless --frames "$frames" --input "$prefix/examples/$game/perfect.input")
    actual=$("$prefix/games/$game/$game" "${flags[@]}" --screenshot "$game.png")
    echo "$actual"
    test "$actual" = "$expected"
    test -s "$game.png"
done
"$prefix/games/citadel/citadel" --headless --frames 8 --screenshot citadel.png
test -s citadel.png
