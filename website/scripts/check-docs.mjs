// Tests the built site: every manual is in the menu, and every link and section exists.
import assert from 'node:assert/strict'
import { readFile, readdir } from 'node:fs/promises'
import path from 'node:path'
import { groups, manuals } from '../.vitepress/theme/manuals.mjs'

const site = path.resolve(import.meta.dirname, '..')
const dist = path.join(site, '.vitepress/dist')
const base = process.env.ROOK_SITE_BASE || '/RookLang/'

const sources = (await readdir(path.join(site, '../docs'))).filter(name => name.endsWith('.md')).map(name => 'docs/' + name)
assert.deepEqual(manuals.map(page => page.source).sort(), ['SDK.md', ...sources].sort(), 'Add every guide to manuals.mjs')

const files = new Set((await readdir(dist, { recursive: true })).map(name => name.split(path.sep).join('/')))
const pages = new Map()
for (const name of files) if (name.endsWith('.html')) pages.set(name, await readFile(path.join(dist, name), 'utf8'))
const ids = new Map([...pages].map(([name, html]) => [name, new Set([...html.matchAll(/ id="([^"]+)"/g)].map(match => match[1]))]))
const links = html => [...html.matchAll(/ href="([^"]+)"/g)].map(match => match[1].replaceAll('&amp;', '&'))

for (const { name } of manuals) {
  const listed = links(pages.get(`documentation/${name}.html`))
  for (const page of groups.flatMap(group => group.pages)) assert.ok(listed.includes(base + page.href.slice(1)), `${name}: the menu lacks ${page.title}`)
}
const front = links(pages.get('documentation/index.html'))
for (const page of manuals) assert.ok(front.includes(base + page.href.slice(1)), 'The front page of the docs lacks ' + page.title)

const wrong = []
let count = 0
for (const [name, html] of pages) {
  for (const link of links(html)) {
    if (/^[a-z][a-z+.-]*:/i.test(link)) continue
    count++
    const url = new URL(link, 'http://x' + base + name)
    let target = decodeURIComponent(url.pathname)
    if (target.startsWith(base)) target = target.slice(base.length)
    if (!target || target.endsWith('/')) target += 'index.html'
    const part = decodeURIComponent(url.hash.slice(1))
    // The playground reads the name of an example from the address.
    if (!files.has(target)) wrong.push(`${name}: ${link}`)
    else if (part && target !== 'playground.html' && ids.has(target) && !ids.get(target).has(part)) wrong.push(`${name}: no section ${link}`)
  }
}
assert.deepEqual([...new Set(wrong)], [])
console.log(`Docs checks passed: ${manuals.length} manuals, ${count} links`)
