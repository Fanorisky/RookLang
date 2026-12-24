import { readFile, writeFile, mkdir, copyFile } from 'node:fs/promises'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..')
const site = path.join(root, 'website')
const pages = {
  'docs/language.md': ['language', 'Bindings, types, functions, and matching in Rook.'],
  'docs/collections.md': ['collections', 'Arrays, maps, and optional values in Rook.'],
  'docs/advanced.md': ['advanced', 'Classes, generics, modules, and other advanced Rook features.'],
  'docs/application.md': ['application', 'Rook libraries for files, JSON, HTTP, and processes.'],
  'docs/toolchain.md': ['toolchain', 'Create, test, run, and compile a Rook project.'],
  'docs/plugins.md': ['plugins', 'Typed native plugins and the Rook registry.'],
  'docs/embedding.md': ['embedding', 'Host the Rook compiler or CastleVM from C and C++.'],
  'SDK.md': ['sdk', 'Linux SDK notes for Rook and CastleVM.']
}
const repo = 'https://github.com/Fanorisky/RookLang/blob/main/'
const raw = 'https://raw.githubusercontent.com/Fanorisky/RookLang/main/'

function rewrite(url, source, image = false) {
  if (/^(?:[a-z][a-z+.-]*:|\/|#)/i.test(url)) return url
  const [file, fragment] = url.split('#')
  const target = path.posix.normalize(path.posix.join(path.posix.dirname(source), file))
  if (!image && pages[target]) return '/documentation/' + pages[target][0] + (fragment ? '#' + fragment : '')
  if (!image && target === 'README.md') return '/' + (fragment ? '#' + fragment : '')
  if (!image && target === 'CHANGELOG.md') return '/changelog' + (fragment ? '#' + fragment : '')
  const isImage = image || /\.(png|jpe?g|svg|webp|gif)$/i.test(target)
  return (isImage ? raw : repo) + target + (fragment ? '#' + fragment : '')
}

function plain(md) {
  return md
    .replace(/```[\s\S]*?```/g, ' ')
    .replace(/\[([^\]]+)\]\([^)]+\)/g, '$1')
    .replace(/[#>*_`]/g, ' ')
    .replace(/\s+/g, ' ')
    .trim()
}

async function writePage(source, dest, description) {
  let md = await readFile(path.join(root, source), 'utf8')
  md = md.replace(/(!?)\[([^\]]*)\]\(([^\s)]+)\)/g, (_, bang, label, url) =>
    bang + '[' + label + '](' + rewrite(url, source, !!bang) + ')')
  md = md.replace(/\b(src|href)="([^"]+)"/g, (_, attr, url) =>
    attr + '="' + rewrite(url, source, attr === 'src') + '"')
  const title = (md.match(/^#\s+(.+)$/m) || [, path.basename(source, '.md')])[1]
  const body = description ? `---\ndescription: ${JSON.stringify(description)}\n---\n\n${md}` : md
  await writeFile(dest, body)
  return { title, text: plain(md) }
}

await mkdir(path.join(site, 'documentation'), { recursive: true })
await mkdir(path.join(site, 'public/generated'), { recursive: true })

const index = [
  { title: 'Rook', url: '/', summary: 'A typed language for applications and games.', haystack: 'rook language castlevm c11' },
  { title: 'Language tour', url: '/tour.html', summary: 'Short Rook programs with their output.', haystack: 'tour learn examples enum match struct class generics closure coroutine async json comptime test http server' },
  { title: 'Games', url: '/games.html', summary: 'Play Moonkeep and see games made with Castrel Engine.', haystack: 'games castrel moonkeep neon relay citadel cloudstep workshop play demo' },
  { title: 'Download', url: '/download.html', summary: 'Get the Linux SDK or build Rook from source.', haystack: 'install build download source sdk linux macos windows' },
  { title: 'Targets', url: '/targets.html', summary: 'CastleVM, C11, desktop hosts, Castrel game targets, and later platforms.', haystack: 'targets castlevm c11 linux macos windows cygwin web android emulator ios later wasm' },
  { title: 'Documentation', url: '/documentation/', summary: 'Rook manuals for the language, tools, plugins, and embedding.', haystack: 'documentation manuals' }
]

for (const [source, [name, description]] of Object.entries(pages)) {
  const page = await writePage(source, path.join(site, 'documentation', name + '.md'), description)
  index.push({
    title: page.title,
    url: '/documentation/' + name + '.html',
    summary: description,
    haystack: (page.title + ' ' + description + ' ' + page.text).toLowerCase()
  })
}

const changelog = await writePage('CHANGELOG.md', path.join(site, 'changelog.md'), 'Release notes for Rook and the native plugin SDK.')
index.push({
  title: changelog.title,
  url: '/changelog.html',
  summary: 'Release notes for Rook and the native plugin SDK.',
  haystack: (changelog.title + ' ' + changelog.text).toLowerCase()
})

await writeFile(path.join(site, 'public/generated/search-index.json'), JSON.stringify(index))
await copyFile(path.join(site, 'public/rook.svg'), path.join(site, 'public/generated/rook.svg'))
