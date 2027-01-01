// Uses the built site in Chromium: the menus, the manuals and the playground. Usage: check-site.mjs [screenshot folder]
// PLAYWRIGHT_PATH names the playwright package when it is not installed here.
import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import { createServer } from 'node:http'
import { createRequire } from 'node:module'
import path from 'node:path'
import { deflateRawSync } from 'node:zlib'
import { groups } from '../.vitepress/theme/manuals.mjs'
import { release } from '../.vitepress/theme/release.mjs'

const { chromium } = createRequire(import.meta.url)(process.env.PLAYWRIGHT_PATH || 'playwright')
const shots = process.argv[2]
const site = path.resolve(import.meta.dirname, '..')
const dist = path.join(site, '.vitepress/dist')
const types = { html: 'text/html', js: 'text/javascript', css: 'text/css', json: 'application/json', wasm: 'application/wasm', svg: 'image/svg+xml', txt: 'text/plain' }
const server = createServer(async (request, response) => {
  let name = decodeURIComponent(new URL(request.url, 'http://x').pathname).replace('/RookLang/', '/')
  if (name.endsWith('/')) name += 'index.html'
  try {
    const data = await readFile(path.join(dist, path.normalize(name)))
    response.writeHead(200, { 'Content-Type': types[name.split('.').pop()] || 'application/octet-stream' }).end(data)
  } catch { response.writeHead(404).end() }
}).listen(0, '127.0.0.1')
await new Promise(done => server.on('listening', done))
const home = `http://127.0.0.1:${server.address().port}/RookLang/`
const browser = await chromium.launch()
const phone = { viewport: { width: 390, height: 800 }, hasTouch: true, isMobile: true }

async function open(url = '', options = {}) {
  const context = await browser.newContext({ viewport: { width: 1360, height: 860 }, permissions: ['clipboard-read', 'clipboard-write'], ...options })
  const page = await context.newPage()
  page.problems = []
  page.on('pageerror', error => page.problems.push(String(error)))
  page.on('console', message => { if (message.type() === 'error') page.problems.push(message.text()) })
  await page.goto(home + url, { waitUntil: 'networkidle' })
  return page
}
async function play(hash = '', options) {
  const page = await open('playground.html' + hash, options)
  await page.waitForFunction(() => document.querySelector('.pg-code')?.view?.state.doc.length)
  return page
}
async function done(page) {
  assert.deepEqual(page.problems, [])
  await page.context().close()
}
const shoot = async (page, name) => { if (shots) await page.screenshot({ path: path.join(shots, name + '.png') }) }
const seen = (page, selector) => page.locator(selector).filter({ visible: true }).count()
const code = page => page.locator('.pg-code').evaluate(({ view }) => view.state.doc.toString())
const edit = (page, text) => page.locator('.pg-code').evaluate(({ view }, text) => view.dispatch({ changes: { from: 0, to: view.state.doc.length, insert: text } }), text)
const until = (page, text) => page.waitForFunction(text => document.querySelector('.pg-state').textContent === text, text, { timeout: 30000 })
const finished = page => page.waitForFunction(() => /^(Finished|Stopped)/.test(document.querySelector('.pg-output > p')?.textContent), undefined, { timeout: 30000 })
const printed = page => page.locator('.pg-output pre').textContent()
const more = async (page, text) => {
  await page.click('.pg-more [aria-label=More]')
  await page.locator('.pg-menu button', { hasText: text }).click()
}
const answerWith = (page, text) => page.once('dialog', dialog => dialog.accept(text))

async function versions() {
  const page = await open('download.html')
  const links = await page.locator('main a, #content a').evaluateAll(all => all.map(a => a.href).filter(href => href.includes('/releases/download/')))
  if (release.published) {
    assert.ok(links.length >= 3 && links.every(link => link.includes(release.version)), 'All downloads belong to ' + release.version)
  } else {
    assert.equal(links.length, 0, 'A draft SDK has no public archives')
    assert.equal(await seen(page, '.page-hero a[href$="/playground.html"]'), 1)
    assert.equal(await seen(page, '.page-hero a[href="#source"]'), 1)
    const commands = await page.locator('#source pre').textContent()
    assert.ok(commands.includes('git clone --recurse-submodules https://github.com/Fanorisky/RookLang.git'))
    assert.ok(commands.includes('cmake --build build') && commands.includes('rook run examples/hello.rk'))
    assert.doesNotMatch(await page.locator('main').textContent(), /install\.(sh|ps1)|rook upgrade/)
    await page.goto(home)
    assert.equal(await seen(page, '.hero-copy a[href$="/playground.html"]'), 1)
    assert.equal(await seen(page, '.hero-copy a[href$="/download.html"]'), 1)
    assert.doesNotMatch(await page.locator('main').textContent(), /install\.(sh|ps1)|rook upgrade/)
  }
  await page.goto(home + 'tour.html')
  assert.ok((await page.locator('.page-hero').textContent()).includes(release.label))
  await done(page)
}

async function desktopManual() {
  const page = await open('documentation/language.html')
  assert.equal(await seen(page, '.site-nav .icon'), 6)
  const left = selector => page.locator(selector).evaluate(node => Math.round(node.getBoundingClientRect().left))
  assert.equal(await left('.manual-shell'), await left('.header-row'), 'The manual starts where the top bar starts')
  assert.equal(await seen(page, '.manual-nav a.active'), 1)
  assert.equal(await seen(page, '.back-to-top'), 0)

  const parts = await page.locator('.outline nav a').evaluateAll(all => all.map(a => a.hash))
  for (const part of [parts[2], parts.at(-2), parts[0]]) {
    await page.locator(`.outline a[href="${part}"]`).click()
    await page.waitForFunction(part => document.querySelector('.outline a.active')?.hash === part, part, { timeout: 5000 })
  }
  await page.evaluate(() => scrollTo({ top: document.body.scrollHeight, behavior: 'instant' }))
  await page.waitForFunction(part => document.querySelector('.outline a.active')?.hash === part, parts.at(-1))
  await shoot(page, 'manual')
  await page.click('.back-to-top')
  await page.waitForFunction(() => scrollY === 0)

  assert.equal(await page.locator('.outline .page-actions a').first().getAttribute('href'), 'https://github.com/Fanorisky/RookLang/edit/main/docs/language.md')
  await page.click('.outline .page-actions button')
  assert.equal(await page.evaluate(() => navigator.clipboard.readText()), home + 'documentation/language.html')
  const plain = await page.request.get(new URL(await page.locator('.outline .page-actions a').nth(1).getAttribute('href'), home).href)
  assert.equal(await plain.text(), await readFile(path.join(site, '../docs/language.md'), 'utf8'))

  await page.fill('.manual-filter input', 'plug')
  assert.deepEqual(await page.locator('.manual-nav section a').allTextContents(), ['Native plugins'])
  await page.fill('.manual-filter input', 'zzz')
  assert.equal(await seen(page, '.manual-none'), 1)
  await page.fill('.manual-filter input', '')
  await page.locator('h1').first().click()
  await page.keyboard.press('/')
  await page.keyboard.type('macro')
  await page.waitForSelector('.search-results a')
  await page.keyboard.press('Escape')
  assert.equal(await seen(page, '.search-panel'), 0)
  await done(page)
}

async function tabletManual() {
  const page = await open('documentation/generators.html', { viewport: { width: 1024, height: 768 } })
  assert.equal(await seen(page, '.manual-pages, .outline'), 0)
  const box = selector => page.locator(selector).first().evaluate(node => node.getBoundingClientRect().toJSON())
  assert.ok((await box('.manual-bar')).bottom <= (await box('.doc-body h1')).top, 'The row leaves the title free')
  await page.click('.manual-parts')
  await page.locator('.manual-bar nav a').nth(2).click()
  await page.waitForFunction(() => scrollY > 200)
  await done(page)
}

async function phoneManual() {
  const page = await open('documentation/toolchain.html', phone)
  const closed = async () => assert.equal(await seen(page, '.manual-nav'), 0)
  await closed()
  await page.click('.menu-button')
  assert.equal(await seen(page, '.site-nav a'), 6)
  assert.equal(await seen(page, '.manual-nav'), 0, 'The menu of the site has no list of manuals')
  await page.touchscreen.tap(200, 700)
  await page.waitForFunction(() => !document.querySelector('.site-nav.open'))

  await page.evaluate(() => scrollTo({ top: 1500, behavior: 'instant' }))
  assert.equal(await page.locator('.manual-bar').evaluate(bar => Math.round(bar.getBoundingClientRect().top)), 69)
  await page.click('.manual-pages')
  assert.equal(await seen(page, '.manual-nav section a'), groups.flatMap(group => group.pages).length)
  await shoot(page, 'phone-pages')
  await page.click('.manual-nav-head button')
  await closed()
  await page.click('.manual-pages')
  await page.touchscreen.tap(375, 400)
  await closed()
  await page.click('.manual-pages')
  await page.keyboard.press('Escape')
  await closed()

  await page.click('.manual-parts')
  await shoot(page, 'phone-parts')
  const last = page.locator('.manual-bar nav a').nth(3)
  const hash = await last.getAttribute('href')
  await last.click()
  assert.equal(await seen(page, '.manual-bar nav'), 0)
  await page.waitForFunction(hash => {
    const top = document.getElementById(decodeURIComponent(hash.slice(1))).getBoundingClientRect().top
    return top > 110 && top < 160
  }, hash)
  assert.equal(await seen(page, '.manual-main .page-actions a'), 2)
  await page.click('.manual-pages')
  await page.locator('.manual-nav a', { hasText: 'Native plugins' }).click()
  await page.waitForURL('**/plugins.html')
  await page.waitForFunction(() => !document.querySelector('.manual-nav.open'))
  await done(page)
}

async function widths() {
  const page = await open()
  for (const url of ['', 'tour.html', 'documentation/', 'documentation/library.html', 'documentation/plugins.html', 'packages.html', 'download.html', 'targets.html', 'changelog.html', 'playground.html']) {
    await page.goto(home + url, { waitUntil: 'networkidle' })
    for (const width of [360, 768, 1024, 1440]) {
      await page.setViewportSize({ width, height: 860 })
      const room = await page.evaluate(() => document.documentElement.scrollWidth - document.documentElement.clientWidth)
      assert.ok(room <= 0, `${url} is ${room} pixels too wide at ${width}`)
    }
  }
  await done(page)
}

async function programs(part) {
  const page = await play()
  const names = await page.locator('.pg-library .pg-entry').count()
  assert.equal(names, 15)
  for (let n = part; n < names; n += 3) {
    await page.locator('.pg-library .pg-entry button').nth(n).click()
    const name = new URL(page.url()).hash.slice(1)
    await page.click('.pg-run')
    await finished(page)
    const expected = await readFile(path.join(site, 'samples', name + '.out'), 'utf8')
    const clean = text => text.replaceAll(/(?:samples\/|src\/)/g, '').replaceAll(name + '.rk', 'main.rk').trim()
    assert.equal(clean(await printed(page)), clean(expected), name)
  }
  await done(page)
}

async function editing() {
  const page = await play('#structs')
  assert.equal(await page.locator('.pg-title').textContent(), 'Structs')
  await until(page, 'Ready')
  assert.ok(await seen(page, '.cm-lineNumbers .cm-gutterElement') > 5)
  assert.ok(await seen(page, '.cm-foldGutter .cm-gutterElement span') > 0)

  await edit(page, 'fn main() {\n    let total = missing\n}\n')
  await until(page, '1 error')
  await page.waitForSelector('.cm-lintRange-error')
  await page.locator('.pg-panel [role=tab]', { hasText: 'Problems' }).click()
  await page.locator('.pg-problems button').click()
  assert.equal(await page.evaluate(() => String(getSelection())), 'missing')
  await shoot(page, 'problems')

  await edit(page, 'import math\n\nfn main() { print("${math.PI}") }\n')
  await until(page, 'Ready')
  await edit(page, 'import math\n\n// Doubles.\nfn double(n: Int) -> Int {\nreturn n * 2\n}\n\nfn main() {\n    print("${double(21)}")\n    math.\n}\n')
  await page.locator('.pg-code').evaluate(({ view }) => { view.dispatch({ selection: { anchor: view.state.doc.toString().indexOf('math.\n') + 5 } }); view.focus() })
  await page.keyboard.press('Control+Space')
  await page.waitForSelector('.cm-tooltip-autocomplete li')
  await page.keyboard.type('cl')
  await page.locator('.cm-tooltip-autocomplete li', { hasText: 'clamp' }).first().waitFor()
  await page.keyboard.press('Escape')
  await edit(page, (await code(page)).replace(/ +math\.cl\n/, '').replace('import math\n\n', ''))
  await until(page, 'Ready')
  await more(page, 'Format')
  await page.waitForFunction(() => document.querySelector('.pg-code').view.state.doc.toString().includes('\n    return n * 2'))
  const call = page.locator('.cm-line', { hasText: 'print' }).locator('span', { hasText: 'double' }).first()
  await page.locator('.cm-line', { hasText: 'fn double' }).locator('span', { hasText: 'double' }).first().hover()
  await page.waitForSelector('.pg-hover')
  assert.match(await page.locator('.pg-hover').textContent(), /double/)
  assert.equal(await call.count() <= 1, true)

  await page.locator('.pg-code .cm-content').click()
  await page.keyboard.press('Control+Enter')
  await finished(page)
  assert.equal(await printed(page), '42')
  await page.locator('.pg-panel [role=tab]').nth(2).click()
  await page.waitForFunction(() => document.querySelector('.pg-output pre')?.textContent.includes('#include'), undefined, { timeout: 30000 })
  await page.fill('.pg-tools input', '#include')
  assert.ok((await printed(page)).split('\n').every(line => line.includes('#include')))
  await page.click('.pg-tools button')
  assert.equal(await page.evaluate(() => navigator.clipboard.readText()), await printed(page))
  await page.click('.pg-panel .pg-fold')
  assert.equal(await seen(page, '.pg-output'), 0)
  await page.click('.pg-panel .pg-fold')
  await page.locator('.pg-code .cm-content').click()
  await page.keyboard.press('Control+f')
  await page.waitForSelector('.cm-search [name=replace]')
  await page.click('.pg-keys')
  assert.equal(await page.locator('.pg-shortcuts').evaluate(dialog => dialog.open), true)
  await page.keyboard.press('Escape')
  await page.click('.pg-head .pg-more > button')
  await page.locator('.pg-menu label').click()
  await page.waitForSelector('.cm-lineWrapping')
  await done(page)
}

async function saving() {
  const page = await play()
  await page.click('.pg-new')
  await edit(page, 'import shapes as shapes\n\nfn main() { print("${shapes.area(3)}") }\n')
  answerWith(page, 'shapes.rk')
  await page.click('.pg-editor [aria-label="Add a file"]')
  await edit(page, 'fn area(side: Int) -> Int { return side * side }\n')
  await until(page, 'Ready')
  await page.click('.pg-run')
  await finished(page)
  assert.equal(await printed(page), '9')
  await shoot(page, 'files')
  answerWith(page, 'Squares')
  await page.click('[aria-label="Rename My program"]')
  assert.equal(await page.locator('.pg-title').textContent(), 'Squares')
  await page.click('.pg-share')
  await page.waitForFunction(() => location.hash.startsWith('#files='))
  const shared = page.url()

  await page.goto(home)
  await page.goto(home + 'playground.html')
  await page.waitForFunction(() => document.querySelector('.pg-title').textContent === 'Squares')
  assert.equal(await seen(page, '.pg-editor .pg-tab'), 2)
  answerWith(page)
  await page.click('[aria-label="Remove shapes.rk"]')
  assert.equal(await seen(page, '.pg-editor .pg-tab'), 1)
  await until(page, '1 error')
  answerWith(page)
  await page.click('[aria-label="Delete Squares"]')
  assert.equal(await seen(page, '[aria-label^="Delete "]'), 0)
  await page.fill('.pg-library input', 'mandel')
  assert.equal(await seen(page, '.pg-entry'), 1)
  await done(page)

  const other = await play(new URL(shared).hash)
  await other.click('.pg-run')
  await finished(other)
  assert.equal(await printed(other), '9')
  await done(other)
}

// Links from before the list of programs must keep working.
async function links() {
  const source = 'fn main() {\n    print("héllo ☕")\n}\n'
  const page = await play('#code=' + Buffer.from(source).toString('base64url'))
  assert.equal(await code(page), source)
  await page.click('.pg-run')
  await finished(page)
  assert.equal(await printed(page), 'héllo ☕')
  await page.click('.pg-share')
  await page.waitForFunction(() => document.querySelector('.pg-bar > p').textContent === 'Link copied')
  assert.equal(new URL(page.url()).hash, '#code=' + Buffer.from(source).toString('base64url'))
  await done(page)
  const files = {
    'main.rook': 'import shapes\nfn main() { print(area(3)) }\n',
    'shapes.rook': 'fn area(n: Int) -> Int { return n * n }\n'
  }
  const old = await play('#files=' + deflateRawSync(JSON.stringify({ files })).toString('base64url'))
  await old.click('.pg-run')
  await finished(old)
  assert.equal(await printed(old), '9')
  assert.equal(await old.locator('[aria-label="Remove shapes.rk"]').count(), 1)
  await done(old)
  const broken = await play('#code=%%%')
  assert.equal(await broken.locator('.pg-bar > p').textContent(), 'This link is damaged')
  await done(broken)
}

async function compiler() {
  const page = await play('#structs')
  // Runs share a worker, but each one gets a new WebAssembly table.
  page.on('console', message => {
    if (message.text().includes('Rook runs in the interpreter:')) page.problems.push(message.text())
  })
  async function run(source, expected) {
    await edit(page, source)
    await page.click('.pg-run')
    await finished(page)
    assert.equal((await printed(page)).trim(), expected)
  }
  await run('import meta\nfn main() { print(meta.warning("menu.ui", 3, 7, "unknown style")) }',
    '// warning | menu.ui:3:7: unknown style')
  await run('import time\nimport core\nfn main() { print(time.format(core.expect(time.parse("0000-01-01T00:00:00+01:00")))) }',
    '-000001-12-31T23:00:00.000Z')
  for (const name of ['propagate_values', 'interpolation']) {
    await run(await readFile(path.join(site, '../tests/cases', name + '.rk'), 'utf8'), 'ok')
  }
  await edit(page, 'fn enabled<T>(item: T) -> Bool { return 1 && true }\nfn main() {}')
  await until(page, '1 error')
  await page.locator('.pg-panel [role=tab]', { hasText: 'Problems' }).click()
  assert.match(await page.locator('.pg-problems').textContent(), /expected Bool, got Int/)
  await done(page)
}

async function stopping() {
  const page = await play()
  await edit(page, 'fn main() {\n    var n = 0\n    while true { n += 1 }\n}\n')
  await until(page, 'Ready')
  await page.click('.pg-run')
  await until(page, 'Running')
  await page.click('.pg-run')
  await finished(page)
  assert.equal(await page.locator('.pg-output > p').textContent(), 'Stopped')
  await edit(page, 'fn main() {\n    while true { print("again") }\n}\n')
  await until(page, 'Ready')
  await page.click('.pg-run')
  await finished(page)
  assert.match(await page.locator('.pg-output > p').textContent(), /400,000/)
  await edit(page, 'fn main() {\n    print("still here")\n}\n\ntest "one" {\n    assert(true, "")\n}\n')
  await page.click('.pg-run')
  await page.waitForFunction(() => document.querySelector('.pg-output pre')?.textContent === 'still here')
  await finished(page)
  await more(page, 'Run the tests')
  await page.waitForFunction(() => /one/.test(document.querySelector('.pg-output pre')?.textContent))
  await done(page)
}

async function phonePlayground() {
  const page = await play('#closures', phone)
  assert.equal(await seen(page, '.pg-output'), 0)
  assert.equal(await seen(page, '.cm-lineWrapping'), 1)
  assert.ok(await page.locator('.pg-code').evaluate(node => node.clientHeight) > 560, 'The code fills the screen')
  await shoot(page, 'phone-code')
  await page.click('.pg-run')
  await finished(page)
  assert.ok((await printed(page)).length)
  await shoot(page, 'phone-results')
  await page.click('.pg-list')
  assert.equal(await seen(page, '.pg-library'), 1)
  await shoot(page, 'phone-programs')
  await page.locator('.pg-entry', { hasText: 'Generics' }).locator('button').click()
  assert.equal(await seen(page, '.pg-library'), 0)
  assert.equal(await page.locator('.pg-title').textContent(), 'Generics')
  await page.click('[aria-label="Rook pages"]')
  await page.locator('.pg-menu a', { hasText: 'Docs' }).click()
  await page.waitForURL('**/documentation/')
  await done(page)
}

async function homePage() {
  const page = await open()
  const files = []
  page.on('request', request => files.push(request.url()))
  await page.locator('.runner .run-button, .runner .btn').first().click()
  await page.waitForFunction(() => /^Finished/.test(document.querySelector('.runner .screen p')?.textContent), undefined, { timeout: 30000 })
  assert.ok(!files.some(url => /editor\./.test(url)), 'The home page loads no editor')
  await done(page)
}

const checks = [versions, desktopManual, tabletManual, phoneManual, widths, editing, saving, links, compiler, stopping, phonePlayground, homePage, () => programs(0), () => programs(1), () => programs(2)]
let failed = 0
await Promise.all([0, 1, 2].map(async () => {
  for (let check; (check = checks.shift());) {
    try { await check() } catch (error) {
      failed++
      console.error(check.name || String(check), error)
    }
  }
}))
await browser.close()
server.close()
if (failed) process.exitCode = 1
else console.log('Site checks passed')
