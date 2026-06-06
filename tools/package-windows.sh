#!/usr/bin/env bash
# Usage from an MSYS2 shell: tools/package-windows.sh [release build dir] [output dir]
set -euo pipefail
build=$(realpath "${1:-build}")
dest=$(realpath -m "${2:-dist}")
cd "$(dirname "$0")/.."
version=$("$build/rook.exe" --version | awk '{print $2}')
name="rook-$version-windows-x86_64"
mkdir -p "$dest"
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
prefix="$temp/$name"
cmake --install "$build" --prefix "$prefix" --strip
git archive HEAD examples docs CHANGELOG.md LICENSE SECURITY.md | tar -xf - -C "$prefix"
cp SDK.md "$prefix/README.md"
cp deps/CastleVM/LICENSE "$prefix/share/licenses/CastleVM/LICENSE"
for library in libgcc libstdc++ libwinpthread; do
    cp -R "/mingw64/share/licenses/$library" "$prefix/share/licenses/"
done
while read -r library; do
    if [[ -e "/mingw64/bin/$library" ]]; then
        echo "The executables need $library" >&2
        exit 1
    fi
done < <(objdump -p "$prefix"/bin/*.exe | sed -n 's/.*DLL Name: //p' | sort -u)
cd "$temp"
zip -qr9 "$name.zip" "$name"
sha256sum --text "$name.zip" > "rook-$version-windows-SHA256SUMS.txt"
mv -f "$name.zip" "rook-$version-windows-SHA256SUMS.txt" "$dest/"
echo "Created $dest/$name.zip"
