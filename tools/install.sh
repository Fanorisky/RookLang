#!/bin/sh
# Install or update Rook on Linux x86_64, without root:
#   curl -fsSL https://fanorisky.github.io/RookLang/install.sh | sh
product=rook
title=Rook
repository=Fanorisky/RookLang
# The lines below are the same for Rook and Castrel Engine.
set -eu

usage() {
    cat << END
Options, after "| sh -s --":
  --version X.Y.Z   Install this version instead of the newest one
  --dir DIR         Install into DIR instead of ~/.$product
  --no-path         Leave the shell profile alone
  --force           Install although another SDK is present
  --refresh         Only write the newest version to DIR/latest
END
}
fail() {
    echo "install: $1" >&2
    exit 1
}
fetch() {
    if [ "$releases" = "$official" ]; then
        curl --proto '=https' --proto-redir '=https' --retry 2 -fSL "$@"
    else
        curl -fSL "$@"
    fi
}
newest() {
    url=$(fetch -sIo /dev/null -w '%{url_effective}' "$releases/latest") ||
        fail "cannot reach $releases"
    case ${url##*/} in
        v[0-9]*) echo "${url##*/v}" ;;
        *) fail "found no release at $releases" ;;
    esac
}
add_path() {
    case ":$PATH:" in *":$dir/current/bin:"*) return ;; esac
    line="export PATH=\"$dir/current/bin:\$PATH\""
    case ${SHELL##*/} in
        zsh) profile=${ZDOTDIR:-$HOME}/.zshrc ;;
        bash) profile=$HOME/.bashrc ;;
        fish)
            profile=${XDG_CONFIG_HOME:-$HOME/.config}/fish/conf.d/$product.fish
            line="set -gx PATH \"$dir/current/bin\" \$PATH"
            ;;
        *) profile=$HOME/.profile ;;
    esac
    if ! grep -qsxF "$line" "$profile"; then
        mkdir -p "${profile%/*}"
        printf '\n# %s\n%s\n' "$title" "$line" >> "$profile"
    fi
    echo "Open a new terminal, or run this in the current one:"
    echo "  $line"
}

main() {
    version='' dir=$HOME/.$product path=1 force='' refresh=''
    official=https://github.com/$repository/releases
    releases=${ROOK_RELEASES:-$official}
    while [ $# -gt 0 ]; do
        case $1 in
            --version | --dir)
                [ $# -gt 1 ] || fail "$1 needs a value"
                if [ "$1" = --dir ]; then dir=$2; else version=${2#v}; fi
                shift
                ;;
            --no-path) path='' ;;
            --force) force=1 ;;
            --refresh) refresh=1 ;;
            --help) usage; exit ;;
            *) usage >&2; fail "unknown option $1" ;;
        esac
        shift
    done
    case $dir in /*) ;; *) dir=$PWD/$dir ;; esac
    case $dir in *[\"\$\`\\:]*) fail "$dir has a character that PATH cannot hold" ;; esac
    command -v curl > /dev/null || fail "curl is missing"
    [ -n "$version" ] || version=$(newest)
    case $version in
        [0-9]*.[0-9]*.[0-9]*) ;;
        *) fail "'$version' is not a version" ;;
    esac
    case $version in *[!0-9A-Za-z.-]*) fail "'$version' is not a version" ;; esac
    if [ -n "$refresh" ]; then
        mkdir -p "$dir"
        echo "$version" > "$dir/latest.$$"
        mv -f "$dir/latest.$$" "$dir/latest"
        exit
    fi

    [ "$(uname -s) $(uname -m)" = "Linux x86_64" ] ||
        fail "no download for $(uname -s) $(uname -m), build from source: https://github.com/$repository"
    if [ "$product" = rook ] && [ -x "$HOME/.castrel/current/bin/rook" ] && [ -z "$force" ]; then
        fail "Castrel Engine in ~/.castrel already contains Rook. Use --force to install both"
    fi

    current=$(readlink "$dir/current" 2> /dev/null) || current=''
    target=$dir/versions/$version
    if [ ! -x "$target/bin/rook" ]; then
        mkdir -p "$dir/versions"
        temp=$(mktemp -d "$dir/versions/.new-XXXXXX")
        trap 'rm -rf "$temp"' EXIT
        trap 'exit 1' HUP INT TERM
        archive=$product-$version-linux-x86_64.tar.gz
        echo "Downloading $title $version"
        if [ -t 2 ]; then bar=-#; else bar=-sS; fi
        fetch -sSo "$temp/sums" "$releases/download/v$version/$product-$version-SHA256SUMS.txt" ||
            fail "cannot download $title $version"
        fetch $bar -o "$temp/$archive" "$releases/download/v$version/$archive" ||
            fail "cannot download $archive"
        (cd "$temp" && grep "  $archive\$" sums | sha256sum -c - > /dev/null 2>&1) ||
            fail "the checksum of $archive does not match"
        mkdir "$temp/sdk"
        tar -xzf "$temp/$archive" -C "$temp/sdk" --strip-components=1
        if ! message=$("$temp/sdk/bin/rook" --version 2>&1); then
            echo "$message" >&2
            [ "$product" = rook ] ||
                echo "On Debian or Ubuntu: sudo apt install libgl1 libegl1 libpng16-16t64 libfreetype6 libsndfile1" >&2
            fail "$title $version does not run on this system"
        fi
        rm -rf "$target"
        mv "$temp/sdk" "$target"
    fi
    ln -s "versions/$version" "$dir/current.$$"
    mv -fT "$dir/current.$$" "$dir/current"

    # Keep the version before this one to go back without a download.
    for old in "$dir"/versions/*; do
        case versions/${old##*/} in
            "versions/$version" | "$current") ;;
            *) rm -rf "$old" ;;
        esac
    done
    echo "$title $version is installed in $dir"
    other=$(command -v rook) || other=''
    [ -z "$path" ] || add_path
    case $other in
        '' | "$dir"/*) ;;
        *) echo "Another rook is in your PATH: $other. The first one in PATH is used." ;;
    esac
}
main "$@"
