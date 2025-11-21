#!/usr/bin/env bash
# Usage from the repository root: tools/package.sh [release build dir] [output dir]
set -euo pipefail
build=$(realpath "${1:-build}")
dest=$(realpath -m "${2:-dist}")
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
version=$("$build/rook" --version | awk '{print $2}')
name="rook-$version"
sdk="$name-linux-$(uname -m)"
mkdir -p "$dest"
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
source_tree="$temp/$name"
prefix="$temp/$sdk"
mkdir "$source_tree"

# Ship only project files from a checkout. The fallback also permits running
# this script in a freshly extracted source archive without Git installed.
files=(CMakeLists.txt README.md CHANGELOG.md .gitignore .editorconfig .clang-format
       .github cmake docs examples include lib src tests tools)
if [[ -e .git ]] && command -v git >/dev/null; then
    git ls-files -z -- "${files[@]}" | tar -cf - --no-recursion --null -T - | tar -C "$source_tree" -xf -
else
    tar --exclude=out --exclude=dist --exclude='*.rbc' --exclude=__pycache__ \
        --exclude='*.o' --exclude='*.a' -cf - "${files[@]}" | tar -C "$source_tree" -xf -
fi

cmake --install "$build" --prefix "$prefix" --strip
cp -R "$source_tree"/{examples,docs,src,tests,tools,CHANGELOG.md} "$prefix/"
mkdir -p "$prefix/lib"
cp -R "$source_tree/lib/." "$prefix/lib/"
cp "$source_tree/README.md" "$prefix/BUILD.md"
cat > "$prefix/README.md" <<'TXT'
# Rook SDK untuk Linux

Paket ini berisi compiler, CastleVM, tiga demo native beserta source dan
asetnya, library standar, header C/C++, serta target CMake untuk host.

Pastikan runtime SDL2 dan libpng tersedia. Pada Debian 13 gunakan paket
`libsdl2-2.0-0` dan `libpng16-16t64`. Untuk kompilasi native juga pasang
`build-essential`, `libsdl2-dev`, dan `libpng-dev`. Jika library sistem
tidak kompatibel, bangun toolchain dari arsip source.

Jalankan dari direktori hasil ekstraksi.

```sh
export PATH="$PWD/bin:$PATH"
rook --version
castlevm --version
rook run examples/hello.rook
rook test examples/runner
games/runner/runner
games/platformer/platformer
games/towers/towers
```

- [Runner](docs/runner.md) memakai Space atau Enter untuk mulai dan panah kiri atau kanan untuk pindah jalur.
- [Platformer](docs/game.md) memakai Enter untuk mulai, panah kiri dan kanan untuk bergerak, dan Space untuk lompat.
- Pada kedua game, tekan P untuk jeda, R untuk mengulang, dan Escape untuk keluar.
- Pada Towers, panah mengorbit dan Space mengubah mode putar otomatis.

Jalankan replay tanpa layar atau buat game sendiri.

```sh
games/runner/runner --headless --frames 820 --input examples/runner/perfect.input --screenshot /tmp/runner.png
games/platformer/platformer --headless --frames 550 --input examples/platformer/perfect.input --screenshot /tmp/platformer.png
rook new demo --game
rook test demo
rook build demo --native
demo/out/demo
```

Lihat [panduan](BUILD.md), [catatan rilis](CHANGELOG.md), dan [API host](docs/runtime.md).
Untuk membangun ulang compiler, gunakan arsip source terpisah.
TXT

for project in platformer runner towers.rook; do
    game=${project%.rook}
    ROOK_HOME="$prefix" "$prefix/bin/rook" bundle "$prefix/examples/$project" -o "$prefix/games/$game"
    strip "$prefix/games/$game/$game"
done

tar -C "$temp" -czf "$dest/$sdk.tar.gz" "$sdk"
tar -C "$temp" -czf "$dest/$name-source.tar.gz" "$name"
(cd "$dest" && sha256sum "$sdk.tar.gz" "$name-source.tar.gz" > "$name-SHA256SUMS.txt")
echo "Created $dest/$sdk.tar.gz and $dest/$name-source.tar.gz"
