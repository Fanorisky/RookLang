// The site reads every version label and download link from here.
const version = '3.0.0'
const files = `https://github.com/Fanorisky/RookLang/releases/download/v${version}`

export const release = {
  version,
  label: `Rook ${version}`,
  page: `https://github.com/Fanorisky/RookLang/releases/tag/v${version}`,
  linux: `${files}/rook-${version}-linux-x86_64.tar.gz`,
  linuxSize: '8.6 MB',
  windows: `${files}/rook-${version}-windows-x86_64.zip`,
  windowsSize: '9 MB',
  source: `${files}/rook-${version}-source.tar.gz`,
  sourceSize: '4.8 MB',
  checksums: `${files}/rook-${version}-SHA256SUMS.txt`,
  windowsChecksums: `${files}/rook-${version}-windows-SHA256SUMS.txt`
}
export const install = {
  linux: 'curl -fsSL https://fanorisky.github.io/RookLang/install.sh | sh',
  windows: 'irm https://fanorisky.github.io/RookLang/install.ps1 | iex'
}
