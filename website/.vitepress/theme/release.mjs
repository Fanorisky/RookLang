// The site reads every version label and download link from here.
const version = '0.6.0'
const published = true
const files = `https://github.com/Fanorisky/RookLang/releases/download/v${version}`

export const release = {
  version,
  published,
  label: published ? `Rook ${version}` : `Rook ${version} (development build)`,
  page: `https://github.com/Fanorisky/RookLang/releases/tag/v${version}`,
  linux: `${files}/rook-${version}-linux-x86_64.tar.gz`,
  linuxSize: '10.3 MB',
  windows: `${files}/rook-${version}-windows-x86_64.zip`,
  windowsSize: '10.9 MB',
  source: `${files}/rook-${version}-source.tar.gz`,
  sourceSize: '5.2 MB',
  checksums: `${files}/rook-${version}-SHA256SUMS.txt`,
  windowsChecksums: `${files}/rook-${version}-windows-SHA256SUMS.txt`
}
export const install = {
  linux: 'curl -fsSL https://fanorisky.github.io/RookLang/install.sh | sh',
  windows: 'irm https://fanorisky.github.io/RookLang/install.ps1 | iex',
  source: `git clone --recurse-submodules https://github.com/Fanorisky/RookLang.git
cd RookLang
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 2
export PATH="$PWD/build:$PATH"
rook run examples/hello.rk`
}
