import { readFile, writeFile, mkdir, copyFile, rm } from 'node:fs/promises'
import { execFileSync } from 'node:child_process'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { manuals } from '../.vitepress/theme/manuals.mjs'

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..')
const site = path.join(root, 'website')
const pages = Object.fromEntries(manuals.map(({ source, name, description }) => [source, [name, description]]))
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

// rook fetches this repository over plain static HTTP, so Pages needs no Git server.
async function publishRegistry() {
  const source = path.join(root, 'registry/index.json')
  const folder = path.join(site, 'public/registry')
  const repository = path.join(site, 'public/registry.git')
  await mkdir(folder, { recursive: true })
  await copyFile(source, path.join(folder, 'index.json'))
  await rm(repository, { recursive: true, force: true })
  const date = '2000-01-01T00:00:00Z'
  const env = {
    ...process.env,
    GIT_CONFIG_NOSYSTEM: '1',
    GIT_CONFIG_GLOBAL: process.platform === 'win32' ? 'NUL' : '/dev/null',
    GIT_AUTHOR_NAME: 'Rook registry', GIT_AUTHOR_EMAIL: 'registry@rook.invalid', GIT_AUTHOR_DATE: date,
    GIT_COMMITTER_NAME: 'Rook registry', GIT_COMMITTER_EMAIL: 'registry@rook.invalid', GIT_COMMITTER_DATE: date
  }
  const git = (args, input) => execFileSync('git', args, { cwd: root, env, input, encoding: 'utf8' }).trim()
  git(['init', '--bare', '--quiet', '--template=', '--initial-branch=main', repository])
  const store = '--git-dir=' + repository
  const blob = git([store, 'hash-object', '-w', '--no-filters', source])
  const tree = git([store, 'mktree'], `100644 blob ${blob}\tindex.json\n`)
  const commit = git([store, 'commit-tree', tree, '-m', 'Publish the registry'])
  git([store, 'update-ref', 'refs/heads/main', commit])
  git([store, 'update-server-info'])
  return JSON.parse(await readFile(source, 'utf8')).releases
}

await mkdir(path.join(site, 'documentation'), { recursive: true })
await mkdir(path.join(site, 'public/generated/markdown'), { recursive: true })
await mkdir(path.join(site, '.vitepress/generated'), { recursive: true })
for (const name of ['install.sh', 'install.ps1']) await copyFile(path.join(root, 'tools', name), path.join(site, 'public', name))

const releases = await publishRegistry()

const index = [
  { title: 'Rook', url: '/', summary: 'A general-purpose language with static types.', haystack: 'rook language castlevm c11' },
  { title: 'Language tour', url: '/tour.html', summary: 'Short Rook programs with their output.', haystack: 'tour learn examples enum match struct class generics closure coroutine async json comptime test http server' },
  { title: 'Playground', url: '/playground.html', summary: 'Edit and run Rook in your browser.', haystack: 'playground try online editor run browser example' },
  { title: 'Packages', url: '/packages.html', summary: 'Find Rook packages and publish your own.', haystack: ('packages registry library publish add ' + releases.map((item) => item.name + ' ' + item.description).join(' ')).toLowerCase() },
  { title: 'Download', url: '/download.html', summary: 'Install Rook on Linux or Windows, or build it from source.', haystack: 'install update upgrade build download source sdk linux macos windows' },
  { title: 'Targets', url: '/targets.html', summary: 'CastleVM, C11, desktop hosts, Castrel game targets, and later platforms.', haystack: 'targets castlevm c11 linux macos windows cygwin web android emulator ios later wasm' },
  { title: 'Documentation', url: '/documentation/', summary: 'Rook manuals for the language, tools, plugins, and embedding.', haystack: 'documentation manuals' }
]

for (const [source, [name, description]] of Object.entries(pages)) {
  const page = await writePage(source, path.join(site, 'documentation', name + '.md'), description)
  await copyFile(path.join(root, source), path.join(site, 'public/generated/markdown', name + '.txt'))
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

// The icons that the site uses, as the inside of a 24 x 24 drawing.
const modules = path.join(site, 'node_modules')
const icons = {}
for (const name of `arrow-up arrow-up-right book-open braces check chevron-down compass copy download ellipsis file-text git-branch grip keyboard link
  menu package panel-left pencil play plus search settings square square-terminal tag trash-2 x`.split(/\s+/)) {
  const svg = await readFile(path.join(modules, 'lucide-static/icons', name + '.svg'), 'utf8')
  icons[name] = svg.replace(/^[\s\S]*?<svg[^>]*>|<\/svg>\s*$/g, '').replace(/\s+/g, ' ').trim()
}
await writeFile(path.join(site, '.vitepress/generated/icons.json'), JSON.stringify(icons))

const parts = [...['autocomplete', 'commands', 'language', 'lint', 'search', 'state', 'view'].map(name => '@codemirror/' + name),
  '@lezer/common', '@lezer/highlight', '@lezer/lr', '@marijn/find-cluster-break', 'crelt', 'style-mod', 'w3c-keyname', 'lucide-static']
const licenses = await Promise.all(parts.map(async name => name + '\n\n' + await readFile(path.join(modules, name, 'LICENSE'), 'utf8')))
const compiler = await readFile(path.join(site, 'playground/licenses.txt'), 'utf8')
await writeFile(path.join(site, 'public/playground/licenses.txt'), [compiler, ...licenses].join('\n' + '-'.repeat(72) + '\n\n'))
