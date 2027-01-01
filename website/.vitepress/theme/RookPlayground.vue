<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, reactive, ref, watch } from 'vue'
import { withBase } from 'vitepress'
import Icon from './Icon.vue'
import { ask, decode, encode, isCode, loadPrograms, savePrograms, validName } from './programs.mjs'
import { release } from './release.mjs'
import { createRunner, hasMain } from './runner.mjs'
import { examples } from './samples.mjs'
import { nav, repository } from './site.mjs'

// Must match the narrow layout in style.css.
const narrowQuery = '(max-width: 559px), (max-width: 800px) and (orientation: portrait)'
const layoutKey = 'rook-playground-layout'
const starter = `fn main() {
    let names = ["Ada", "Grace", "Linus"]
    for name in names {
        print("Hello, \${name}")
    }
}
`
const shortcutList = [
  ['Ctrl+Enter', 'Run'], ['Ctrl+Space', 'Complete the word'], ['F12', 'Go to the definition'], ['Shift+Alt+F', 'Format the code'],
  ['Ctrl+F', 'Find and replace'], ['Ctrl+/', 'Turn lines into comments'], ['Alt+Up, Alt+Down', 'Move a line'], ['Ctrl+D', 'Select the next equal word'],
  ['Ctrl+Shift+[, Ctrl+Shift+]', 'Fold and unfold'], ['F8', 'Go to the next problem'], ['Esc, then Tab', 'Leave the editor']
]
const symbols = ['{', '}', '(', ')', '[', ']', '"', '.', ',', '=', ':', '-', '>', '<', '+', '*', '/', '!', '&', '|', '$', '?']

const files = ref({ 'main.rk': '' })
const active = ref('main.rk')
const title = ref('')
const example = ref('')
const origin = ref('')
const argument = ref('')
const program = ref('')
const programs = ref([])
const problems = ref([])
const output = ref([])
const footer = ref('')
const code = ref('')
const state = ref('idle')
const notice = ref('')
const cursor = ref([1, 1])
const ready = ref(false)
const working = ref(false)
const tab = ref('output')
const wide = ref(false)
const narrow = ref(false)
const drawer = ref(false)
const results = ref(true)
const typing = ref(false)
const menu = ref('')
const find = ref('')
const wanted = ref('')
const layout = reactive({ editor: 60, library: true, results: true, wrap: null })
const height = ref('')
const root = ref(null)
const host = ref(null)
const panes = ref(null)
const log = ref(null)
const shortcuts = ref(null)
const runner = createRunner()
const native = createRunner()
let editor = null
let timer
let edits = 0
let checking = false
let translated = -1

const library = computed(() => wide.value ? layout.library : drawer.value)
const wrap = computed({ get: () => layout.wrap ?? narrow.value, set: on => { layout.wrap = on } })
const mistakes = computed(() => problems.value.filter(problem => problem.error).length)
const hasTests = computed(() => /^\s*test\s+"/m.test(files.value['main.rk']))
const found = computed(() => {
  const words = find.value.trim().toLowerCase()
  return examples.filter(entry => entry.title.toLowerCase().includes(words))
})
const lines = computed(() => {
  const text = wanted.value.trim().toLowerCase()
  const all = tab.value === 'c' ? code.value.split('\n').map(text => ({ text })) : output.value
  return text ? all.filter(line => line.text.toLowerCase().includes(text)) : all
})
const status = computed(() => {
  if (state.value === 'loading') return ready.value ? 'Compiling' : 'Loading the compiler'
  if (state.value === 'running') return 'Running'
  if (working.value) return ready.value ? 'Checking' : 'Loading the compiler'
  return mistakes.value ? mistakes.value + (mistakes.value === 1 ? ' error' : ' errors') : 'Ready'
})

const store = () => {
  if (!savePrograms({ programs: programs.value, last: program.value })) notice.value = 'This browser does not keep your programs. Use Copy link to save them'
}
function changed() {
  edits++
  notice.value = ''
  if (!program.value) {
    const id = 'p' + Date.now().toString(36)
    programs.value.unshift({ id, name: title.value, origin: origin.value, argument: argument.value, files: files.value })
    program.value = id
    example.value = ''
    if (location.hash) history.replaceState(history.state, '', location.pathname + location.search)
  } else {
    const [entry] = programs.value.splice(programs.value.findIndex(entry => entry.id === program.value), 1)
    programs.value.unshift({ ...entry, files: files.value })
  }
  store()
  clearTimeout(timer)
  timer = setTimeout(check, 300)
}

// Finds mistakes while you type.
async function check() {
  if (checking) return
  checking = true
  working.value = true
  try {
    for (let current = -1; current !== edits;) {
      current = edits
      const result = await ask('check', { files: Object.fromEntries(Object.entries(files.value).filter(([name]) => isCode(name))) })
      if (current === edits) problems.value = result.filter(problem => problem.file in files.value)
    }
    ready.value = true
  } catch (error) {
    problems.value = [{ error: true, text: error.message }]
  } finally {
    working.value = false
    checking = false
  }
  if (tab.value === 'c' && results.value) translate()
}

function request(mode) {
  const { 'main.rk': source, ...rest } = files.value
  return { mode, name: 'main.rk', source, argument: argument.value, files: rest }
}
async function start(mode) {
  if (!title.value) return
  runner.stop()
  menu.value = ''
  drawer.value = false
  output.value = []
  footer.value = ''
  wanted.value = ''
  tab.value = 'output'
  results.value = true
  state.value = 'loading'
  const tests = !hasMain(files.value['main.rk']) || examples.some(entry => entry.name === origin.value && entry.mode === 'test')
  const result = await runner.run(request(mode || (tests ? 'test' : 'run')), {
    started: () => { state.value = 'running' },
    async lines(more) {
      const box = log.value
      const end = box && box.scrollHeight - box.scrollTop - box.clientHeight < 40
      output.value.push(...more)
      await nextTick()
      if (end) box.scrollTop = box.scrollHeight
    }
  })
  if (result.message === 'Stopped by another run') return
  state.value = 'idle'
  footer.value = result.message || `${result.status ? 'Finished with an error' : 'Finished'} in ${Math.max(1, Math.round(result.time))} ms`
}

// The C11 source that a native build compiles.
async function translate() {
  if (translated === edits) return
  const current = translated = edits
  const text = []
  const result = await native.run(request('c'), { started() {}, lines: more => text.push(...more.map(line => line.text)) })
  if (current !== edits || result.message === 'Stopped by another run') return
  code.value = result.status && !result.message ? '' : text.join('\n')
}

function show(next, details) {
  runner.stop()
  edits++
  clearTimeout(timer)
  files.value = next
  problems.value = []
  output.value = []
  code.value = ''
  footer.value = ''
  wanted.value = ''
  state.value = 'idle'
  if (tab.value !== 'c') tab.value = 'output'
  notice.value = details.notice || ''
  title.value = details.title
  example.value = details.example || ''
  origin.value = details.origin || example.value
  argument.value = details.argument || ''
  program.value = details.program || ''
  drawer.value = false
  if (narrow.value) results.value = false
  editor.reset()
  active.value = 'main.rk'
  editor.open('main.rk', next['main.rk'])
  check()
}
const clearHash = () => history.replaceState(history.state, '', location.pathname + location.search)
function openExample(name) {
  const entry = examples.find(entry => entry.name === name)
  show({ 'main.rk': entry.source + '\n', ...entry.files }, { title: entry.title, example: name, argument: entry.argument })
}
function pickExample(name) {
  openExample(name)
  history.replaceState(history.state, '', location.pathname + location.search + '#' + name)
}
function openProgram(id) {
  const entry = programs.value.find(entry => entry.id === id)
  show({ ...entry.files }, { title: entry.name, program: id, origin: entry.origin, argument: entry.argument })
  clearHash()
  store()
}
function newProgram() {
  const id = 'p' + Date.now().toString(36)
  const taken = programs.value.map(entry => entry.name)
  let name = 'My program'
  for (let n = 2; taken.includes(name); n++) name = 'My program ' + n
  programs.value.unshift({ id, name, files: { 'main.rk': starter } })
  openProgram(id)
}
function rename(entry) {
  const name = prompt('Name of the program', entry.name)?.trim()
  if (!name) return
  entry.name = name
  if (entry.id === program.value) title.value = name
  store()
}
function removeProgram(entry) {
  if (!confirm('Delete ' + entry.name + '? This cannot be undone.')) return
  programs.value = programs.value.filter(other => other !== entry)
  if (entry.id !== program.value) return store()
  program.value = ''
  store()
  if (programs.value.length) openProgram(programs.value[0].id)
  else openExample(examples[0].name)
}

function openFile(name) {
  active.value = name
  editor.open(name, files.value[name])
  editor.mark(problems.value)
}
function addFile() {
  const name = prompt('Name of the new file, such as shapes.rk or notes.txt')?.trim()
  if (!name) return
  if (!validName(name) || name in files.value) {
    notice.value = 'Choose an unused name ending in .rk, .rook, .txt, .json or .csv'
    return
  }
  files.value[name] = ''
  openFile(name)
  changed()
}
function removeFile(name) {
  if (!confirm('Remove ' + name + '?')) return
  if (name === active.value) openFile('main.rk')
  delete files.value[name]
  editor.forget(name)
  changed()
}

async function copy(text, done, failed) {
  try {
    await navigator.clipboard.writeText(text)
    notice.value = done
  } catch { notice.value = failed }
}
async function share() {
  menu.value = ''
  const hash = example.value || await encode(files.value, argument.value)
  history.replaceState(history.state, '', location.pathname + '#' + hash)
  copy(location.href, 'Link copied', 'Copy the address of this page to share the code')
}
const copyResult = () => copy(lines.value.map(line => line.text).join('\n'), 'Copied', 'This browser did not allow copying')
function download() {
  menu.value = ''
  const link = document.createElement('a')
  link.href = URL.createObjectURL(new Blob([files.value[active.value]], { type: 'text/plain' }))
  link.download = active.value.split('/').pop()
  link.click()
  setTimeout(() => URL.revokeObjectURL(link.href), 60000)
}

async function jump(problem) {
  if (!(problem.file in files.value)) return
  if (narrow.value) results.value = false
  if (problem.file !== active.value) openFile(problem.file)
  await nextTick()
  editor.select(problem.line, problem.column)
}

// Drags or moves the border between the panes. The size is a part of 100.
function resize(event) {
  const box = panes.value.getBoundingClientRect()
  const set = value => { layout.editor = Math.round(Math.min(80, Math.max(20, value)) * 10) / 10 }
  if (event.type === 'keydown') {
    const step = { ArrowLeft: -2, ArrowRight: 2 }[event.key]
    if (!step) return
    event.preventDefault()
    set(layout.editor + step)
    return
  }
  event.preventDefault()
  const bar = event.currentTarget
  bar.setPointerCapture(event.pointerId)
  bar.onpointermove = move => set(100 * (move.clientX - box.left) / box.width)
  bar.onpointerup = bar.onpointercancel = () => { bar.onpointermove = bar.onpointerup = bar.onpointercancel = null }
}
watch(layout, value => { try { localStorage.setItem(layoutKey, JSON.stringify(value)) } catch {} })
watch(wrap, on => editor?.wrap(on))
watch(problems, value => editor?.mark(value))

let wideMedia
let narrowMedia
function measure() {
  if (!root.value) return
  if (wide.value !== wideMedia.matches) drawer.value = false
  if (narrow.value !== narrowMedia.matches) results.value = !narrowMedia.matches && layout.results
  wide.value = wideMedia.matches
  narrow.value = narrowMedia.matches
  // What the keyboard of a phone leaves of the window.
  const room = visualViewport?.height || innerHeight
  height.value = Math.max(280, Math.round(room)) + 'px'
  typing.value = narrow.value && innerHeight - room * (visualViewport?.scale || 1) > 140
}
function toggleLibrary() {
  menu.value = ''
  if (wide.value) layout.library = !layout.library
  else drawer.value = !drawer.value
}
function toggleResults() {
  results.value = !results.value
  if (!narrow.value) layout.results = results.value
}
function openTab(name) {
  tab.value = name
  wanted.value = ''
  if (!results.value) toggleResults()
  if (name === 'c') translate()
}
const toggleMenu = name => { menu.value = menu.value === name ? '' : name }
function close(event) {
  if (event.key !== 'Escape') return
  drawer.value = false
  menu.value = ''
}
function outside(event) {
  if (menu.value && !event.target.closest('.pg-more')) menu.value = ''
}

async function readHash() {
  const hash = location.hash.slice(1)
  let damaged = ''
  if (/^(code|files)=/.test(hash)) {
    try {
      const shared = await decode(hash)
      return show(shared.files, { title: 'Shared program', argument: shared.argument, notice: 'This program comes from a link. Press Run to start it.' })
    } catch { damaged = 'This link is damaged' }
  } else if (examples.some(entry => entry.name === hash)) return openExample(hash)
  const last = programs.value.find(entry => entry.id === program.value) || programs.value[0]
  if (last) show({ ...last.files }, { title: last.name, program: last.id, origin: last.origin, argument: last.argument })
  else openExample(examples[0].name)
  if (damaged) notice.value = damaged
}

onMounted(async () => {
  try { Object.assign(layout, JSON.parse(localStorage.getItem(layoutKey))) } catch {}
  results.value = layout.results
  wideMedia = matchMedia('(min-width: 1200px)')
  narrowMedia = matchMedia(narrowQuery)
  const saved = loadPrograms()
  programs.value = saved.programs
  program.value = saved.last
  addEventListener('hashchange', readHash)
  addEventListener('resize', measure)
  addEventListener('keydown', close)
  addEventListener('pointerdown', outside)
  visualViewport?.addEventListener('resize', measure)
  measure()
  const { createEditor } = await import('./editor.mjs')
  if (!host.value) return
  editor = createEditor(host.value, {
    changed(text) { files.value[active.value] = text; changed() },
    moved: (line, column) => { cursor.value = [line, column] },
    run: () => start(),
    define: (file, line, column) => jump({ file, line, column })
  })
  editor.wrap(wrap.value)
  await readHash()
})
onBeforeUnmount(() => {
  removeEventListener('hashchange', readHash)
  removeEventListener('resize', measure)
  removeEventListener('keydown', close)
  removeEventListener('pointerdown', outside)
  visualViewport?.removeEventListener('resize', measure)
  clearTimeout(timer)
  runner.close()
  native.close()
  editor?.destroy()
})
</script>

<template>
  <main ref="root" class="pg" :class="{ typing, folded: !results }" :style="{ height }">
    <h1 class="hidden">Playground</h1>
    <div class="pg-bar">
      <a class="pg-logo" :href="withBase('/')" aria-label="Rook home"><img :src="withBase('/rook-light.svg')" width="32" height="32" alt=""><span>Playground</span></a>
      <button type="button" class="pg-list" aria-label="Programs" title="Programs and examples" :aria-expanded="library" @click="toggleLibrary"><Icon name="panel-left" /></button>
      <button v-if="state === 'idle'" type="button" class="pg-run" title="Ctrl+Enter" :disabled="!title" @click="start()"><Icon name="play" />Run</button>
      <button v-else type="button" class="pg-run" @click="runner.stop()"><Icon name="square" />Stop</button>
      <strong class="pg-title" :title="title">{{ title }}</strong>
      <p role="status">{{ notice }}</p>
      <button type="button" class="pg-share" @click="share"><Icon name="link" />Copy link</button>
      <div class="pg-more">
        <button type="button" aria-label="More" title="More" :aria-expanded="menu === 'more'" @click="toggleMenu('more')"><Icon name="ellipsis" /></button>
        <div v-if="menu === 'more'" class="pg-menu">
          <button type="button" class="pg-share-too" @click="share"><Icon name="link" />Copy link</button>
          <button v-if="hasTests" type="button" @click="start('test')"><Icon name="check" />Run the tests</button>
          <button type="button" @click="download"><Icon name="download" />Download this file</button>
          <button type="button" @click="menu = ''; editor.format()"><Icon name="braces" />Format the code</button>
          <a :href="withBase('/documentation/toolchain.html#browser-playground')" target="_blank" rel="noopener"><Icon name="book-open" />Playground help</a>
          <a :href="withBase('/playground/licenses.txt')" target="_blank"><Icon name="file-text" />Licenses</a>
        </div>
      </div>
      <div class="pg-more">
        <button type="button" aria-label="Rook pages" title="Rook pages" :aria-expanded="menu === 'site'" @click="toggleMenu('site')"><Icon name="grip" /></button>
        <nav v-if="menu === 'site'" class="pg-menu" aria-label="Rook">
          <a v-for="page in nav" :key="page.href" :href="withBase(page.href)" :aria-current="page.href === '/playground.html' ? 'page' : undefined"><Icon :name="page.icon" />{{ page.text }}</a>
          <hr>
          <a :href="repository"><Icon name="arrow-up-right" />GitHub</a>
          <a :href="withBase('/changelog.html')"><Icon name="tag" />{{ release.label }}</a>
        </nav>
      </div>
    </div>
    <div class="pg-work">
      <div v-if="drawer && !wide" class="pg-shade" @click="drawer = false"></div>
      <aside v-if="library" class="pg-library" aria-label="Programs">
        <div class="pg-library-head">
          <strong>Programs</strong>
          <button v-if="!wide" type="button" aria-label="Close the list of programs" @click="drawer = false"><Icon name="x" /></button>
        </div>
        <button type="button" class="pg-new" @click="newProgram"><Icon name="plus" />New program</button>
        <h2 v-if="programs.length">Yours</h2>
        <div v-for="entry in programs" :key="entry.id" class="pg-entry" :class="{ on: entry.id === program }">
          <button type="button" @click="openProgram(entry.id)">{{ entry.name }}</button>
          <button type="button" :aria-label="'Rename ' + entry.name" title="Rename" @click="rename(entry)"><Icon name="pencil" /></button>
          <button type="button" :aria-label="'Delete ' + entry.name" title="Delete" @click="removeProgram(entry)"><Icon name="trash-2" /></button>
        </div>
        <h2>Examples</h2>
        <input v-model="find" type="search" placeholder="Find an example" aria-label="Find an example">
        <div v-for="entry in found" :key="entry.name" class="pg-entry" :class="{ on: entry.name === example }">
          <button type="button" @click="pickExample(entry.name)">{{ entry.title }}</button>
        </div>
        <p v-if="!found.length">No example has this name.</p>
      </aside>
      <div ref="panes" class="pg-panes" :style="{ '--editor': layout.editor + 'fr', '--rest': 100 - layout.editor + 'fr' }">
        <section class="pg-editor" aria-label="Code">
          <div class="pg-head">
            <div class="pg-tabs" role="tablist" aria-label="Files">
              <span v-for="(_, name) in files" :key="name" class="pg-tab" :class="{ on: name === active }" role="presentation">
                <button type="button" role="tab" :aria-selected="name === active" :class="{ bad: problems.some(p => p.error && p.file === name) }" @click="openFile(name)">{{ name }}</button>
                <button v-if="name !== 'main.rk'" type="button" class="pg-small" :aria-label="'Remove ' + name" :title="'Remove ' + name" @click="removeFile(name)"><Icon name="x" /></button>
              </span>
              <button type="button" class="pg-small" aria-label="Add a file" title="Add a file" @click="addFile"><Icon name="plus" /></button>
            </div>
            <div class="pg-more">
              <button type="button" aria-label="Settings" title="Settings" :aria-expanded="menu === 'settings'" @click="toggleMenu('settings')"><Icon name="settings" /><span>Settings</span></button>
              <div v-if="menu === 'settings'" class="pg-menu"><label><input v-model="wrap" type="checkbox">Wrap lines</label></div>
            </div>
          </div>
          <div ref="host" class="pg-code"></div>
          <div class="pg-symbols" aria-label="Symbols">
            <button v-for="symbol in symbols" :key="symbol" type="button" @pointerdown.prevent @click="editor.insert(symbol)">{{ symbol }}</button>
          </div>
        </section>
        <div class="pg-split" role="separator" aria-orientation="vertical" tabindex="0" aria-label="Width of the editor" :aria-valuenow="Math.round(layout.editor)" aria-valuemin="20" aria-valuemax="80" @pointerdown="resize" @keydown="resize"></div>
        <section class="pg-panel" aria-label="Results">
          <div class="pg-head">
            <div class="pg-tabs" role="tablist" aria-label="Results">
              <button type="button" role="tab" :aria-selected="tab === 'output'" @click="openTab('output')">Output</button>
              <button type="button" role="tab" :aria-selected="tab === 'problems'" :class="{ bad: mistakes }" @click="openTab('problems')">Problems<i v-if="problems.length">{{ problems.length }}</i></button>
              <button type="button" role="tab" :aria-selected="tab === 'c'" @click="openTab('c')">C</button>
            </div>
            <button type="button" class="pg-fold" :aria-label="results ? 'Fold the results' : 'Show the results'" :title="results ? 'Fold the results' : 'Show the results'" :aria-expanded="results" @click="toggleResults"><Icon name="chevron-down" /></button>
          </div>
          <template v-if="results">
            <div v-if="tab === 'output' && output.length || tab === 'c' && code" class="pg-tools">
              <label><Icon name="search" /><input v-model="wanted" type="search" placeholder="Find" aria-label="Find in the results"></label>
              <button type="button" aria-label="Copy the results" @click="copyResult"><Icon name="copy" />Copy</button>
            </div>
            <div v-if="tab === 'output'" ref="log" class="pg-output" tabindex="0" role="log" aria-label="Output">
              <pre v-if="lines.length"><span v-for="(line, n) in lines" :key="n" :class="{ bad: line.error }">{{ (n ? '\n' : '') + line.text }}</span></pre>
              <p v-else-if="output.length">No line has this text.</p>
              <p v-if="footer">{{ footer }}</p>
              <p v-else-if="state === 'loading' && !ready">Loading the compiler. The first run downloads 0.8 MB.</p>
              <p v-else-if="state === 'idle'">Press Run to see the output. A program without <code>main</code> runs its tests.</p>
            </div>
            <div v-else-if="tab === 'c'" class="pg-output" tabindex="0" role="region" aria-label="C">
              <pre v-if="code">{{ lines.map(line => line.text).join('\n') }}</pre>
              <p v-else>{{ mistakes ? 'Fix the errors to see the C code.' : 'Translating' }}</p>
            </div>
            <div v-else class="pg-problems" tabindex="0" aria-label="Problems">
              <button v-for="(problem, n) in problems" :key="n" type="button" :class="problem.error ? 'bad' : 'odd'" @click="jump(problem)">{{ (problem.file ? `${problem.file}:${problem.line}:${problem.column}: ` : '') + problem.text }}</button>
              <p v-if="!problems.length">No problems.</p>
            </div>
          </template>
        </section>
      </div>
    </div>
    <div class="pg-status">
      <span class="pg-state" role="status" :class="[state, { bad: mistakes }]">{{ status }}</span>
      <button type="button" class="pg-keys" @click="shortcuts.showModal()"><Icon name="keyboard" />Shortcuts</button>
      <span class="pg-place">Line {{ cursor[0] }}, column {{ cursor[1] }}</span>
    </div>
    <dialog ref="shortcuts" class="pg-shortcuts" @click="$event.target === shortcuts && shortcuts.close()">
      <h2>Keyboard shortcuts</h2>
      <dl><template v-for="[key, text] in shortcutList" :key="key"><dt><kbd>{{ key }}</kbd></dt><dd>{{ text }}</dd></template></dl>
      <p>On a Mac, use Cmd instead of Ctrl.</p>
      <form method="dialog"><button class="btn">Close</button></form>
    </dialog>
  </main>
</template>
