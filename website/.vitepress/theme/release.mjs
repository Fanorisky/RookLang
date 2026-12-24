// The site reads every version label and download link from here.
const tag = 'plugin-sdk-v1.0.0-rc.1'
const files = `https://github.com/Fanorisky/RookLang/releases/download/${tag}`

export const release = {
  stable: false,
  version: '2.0.0',
  label: 'Rook 2.0.0 preview',
  page: `https://github.com/Fanorisky/RookLang/releases/tag/${tag}`,
  linux: `${files}/rook-2.0.0-linux-x86_64.tar.gz`,
  linuxSize: '4.1 MB',
  source: `${files}/rook-2.0.0-source.tar.gz`,
  sourceSize: '1.8 MB',
  checksums: `${files}/rook-2.0.0-SHA256SUMS.txt`
}
