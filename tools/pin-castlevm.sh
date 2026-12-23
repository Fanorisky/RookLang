#!/usr/bin/env bash
# Update the gitlink from an existing upstream checkout, including local commits.
set -euo pipefail
upstream=$(realpath "${1:?Usage: tools/pin-castlevm.sh PATH [COMMIT]}")
commit=$(git -C "$upstream" rev-parse --verify "${2:-HEAD}^{commit}")
cd "$(dirname "$0")/.."
git -C "$upstream" show "$commit:CMakeLists.txt" | grep '^project(CastleVM ' >/dev/null
if [[ ! -e deps/CastleVM/.git ]]; then
    git submodule update --init -- deps/CastleVM
fi
git -C deps/CastleVM fetch --no-tags "$upstream" "$commit"
git -C deps/CastleVM switch --detach "$commit"
git add deps/CastleVM
echo "Pinned CastleVM $commit"
