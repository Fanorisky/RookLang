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
files=(.gitmodules CMakeLists.txt README.md SDK.md CONTRIBUTING.md CHANGELOG.md LICENSE SECURITY.md .gitignore .editorconfig .clang-format
       .github benchmarks cmake deps docs examples include lib registry src tests tools)
if [[ -e .git ]] && command -v git >/dev/null; then
    git ls-files --cached --recurse-submodules -z -- "${files[@]}" |
        tar -cf - --no-recursion --null -T - | tar -C "$source_tree" -xf -
    git -C deps/CastleVM rev-parse HEAD > "$source_tree/deps/CastleVM/.revision"
else
    tar --exclude=.git --exclude=out --exclude=dist --exclude='*.rbc' --exclude=__pycache__ \
        --exclude='*.o' --exclude='*.a' -cf - "${files[@]}" | tar -C "$source_tree" -xf -
fi

test -s "$source_tree/deps/CastleVM/CMakeLists.txt" || {
    echo "Missing CastleVM sources. Run git submodule update --init --recursive." >&2
    exit 1
}
cmake --install "$build" --prefix "$prefix" --strip
cp -R "$source_tree"/{examples,docs,benchmarks,src,tests,tools,CONTRIBUTING.md,CHANGELOG.md} "$prefix/"
mkdir -p "$prefix/lib"
cp -R "$source_tree/lib/." "$prefix/lib/"
cp "$source_tree/README.md" "$prefix/BUILD.md"
cp "$source_tree/SDK.md" "$prefix/README.md"
cp "$source_tree/LICENSE" "$prefix/LICENSE"
cp "$source_tree/SECURITY.md" "$prefix/SECURITY.md"
cp "$source_tree/deps/CastleVM/LICENSE" "$prefix/share/licenses/CastleVM/LICENSE"
sed -i 's/(README.md#build-on-linux)/(BUILD.md#build-on-linux)/g' "$prefix/CONTRIBUTING.md"

if [[ -z ${SOURCE_DATE_EPOCH:-} && -e .git ]] && command -v git >/dev/null; then
    SOURCE_DATE_EPOCH=$(git log -1 --format=%ct)
fi
archive() {
    tar -C "$temp" --sort=name --owner=0 --group=0 --numeric-owner --mode='u=rwX,go=rX' \
        --mtime="@${SOURCE_DATE_EPOCH:-$(date +%s)}" -cf - "$1" | gzip -n > "$2"
}
archive "$sdk" "$dest/$sdk.tar.gz"
archive "$name" "$dest/$name-source.tar.gz"
(cd "$dest" && sha256sum "$sdk.tar.gz" "$name-source.tar.gz" > "$name-SHA256SUMS.txt")
echo "Created $dest/$sdk.tar.gz and $dest/$name-source.tar.gz"
