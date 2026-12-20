#!/usr/bin/env bash
# Export the minimum source inputs for a reproducible, offline dependency build.
set -euo pipefail
upstream=$(realpath "${1:?Usage: tools/pin-castlevm.sh PATH [COMMIT]}")
commit=$(git -C "$upstream" rev-parse --verify "${2:-HEAD}^{commit}")
cd "$(dirname "$0")/.."
mkdir -p deps
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
git -C "$upstream" show "$commit:CMakeLists.txt" | grep '^project(CastleVM ' >/dev/null
git -C "$upstream" archive --format=tar.gz "$commit" -- CMakeLists.txt cmake include src > "$stage/CastleVM.tar.gz"
sha=$(sha256sum "$stage/CastleVM.tar.gz" | cut -d' ' -f1)
printf '%s\n' "set(UPSTREAM_COMMIT $commit)" "set(ARCHIVE_SHA256 $sha)" > "$stage/CastleVM.cmake"
mv "$stage"/CastleVM.{cmake,tar.gz} deps/
echo "Pinned CastleVM $commit"
