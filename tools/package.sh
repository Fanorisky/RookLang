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
cmake --install "$build" --prefix "$temp/$sdk" --strip
prefix="$temp/$sdk"
tar --exclude=out --exclude=dist --exclude='*.rbc' -cf - examples docs | tar -C "$prefix" -xf -
cp -R lib/. "$prefix/lib/"
cp README.md "$prefix/BUILD.md"
cat > "$prefix/README.md" <<'TXT'
# Rook SDK untuk Linux

Paket ini berisi toolchain, dua demo native, source demo, dan library untuk host C/C++.
Pastikan runtime SDL2 dan libpng tersedia. Pada Debian 13 gunakan paket
`libsdl2-2.0-0` dan `libpng16-16t64`. Untuk kompilasi native juga pasang
`build-essential`, `libsdl2-dev`, dan `libpng-dev`.

Jalankan dari direktori hasil ekstraksi.

```sh
export PATH="$PWD/bin:$PATH"
rook --version
rook run examples/hello.rook
games/platformer/platformer
games/towers/towers
```

Platformer memakai Enter untuk mulai, panah kiri dan kanan untuk bergerak,
Space untuk lompat, P untuk jeda, R untuk mengulang, dan Escape untuk keluar.
Pada Towers, panah mengorbit dan Space mengubah mode putar otomatis.

Tes tanpa layar dan buat game baru.

```sh
games/platformer/platformer --headless --frames 550 --input examples/platformer/perfect.input --screenshot /tmp/result.png
rook new demo --game
rook build demo --native
demo/out/demo
```

Panduan lengkap ada di [BUILD.md](BUILD.md) dan [docs](docs).
Untuk membangun ulang compiler, gunakan arsip source terpisah.
TXT
"$prefix/bin/rook" bundle "$prefix/examples/platformer" -o "$prefix/games/platformer"
"$prefix/bin/rook" bundle "$prefix/examples/towers.rook" -o "$prefix/games/towers"
strip "$prefix/games/platformer/platformer" "$prefix/games/towers/towers"
tar -C "$temp" -czf "$dest/$sdk.tar.gz" "$sdk"
tar --transform="s|^|$name/|" --exclude=out --exclude=dist --exclude='*.rbc' \
    --exclude=__pycache__ -czf "$dest/$name-source.tar.gz" \
    CMakeLists.txt README.md .gitignore .editorconfig .clang-format .github cmake \
    docs examples include lib src tests tools
echo "Created $dest/$sdk.tar.gz and $dest/$name-source.tar.gz"
