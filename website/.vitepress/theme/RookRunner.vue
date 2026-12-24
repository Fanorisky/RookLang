<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, ref } from 'vue'
import { withBase } from 'vitepress'
import { highlightRook } from './highlight.mjs'
import { copyText } from './copy.mjs'
import { run, stop } from './runner.mjs'

const props = defineProps({
  items: { type: Array, required: true },
  full: { type: Boolean, default: false }
})

const active = ref(0)
const source = ref(props.items[0].source)
const item = computed(() => props.items[active.value])
const custom = ref(false)
const lines = ref([])
const live = ref(false)
const state = ref('idle')
const footer = ref('')

const html = computed(() => highlightRook(source.value) + '\n')
const edited = computed(() => custom.value || source.value !== item.value.source)
const failing = computed(() => item.value.output.includes(': error:'))

function pick(n) {
  stop()
  active.value = n
  custom.value = false
  source.value = item.value.source
  live.value = false
  footer.value = ''
}

function moveTab(event, step) {
  pick((active.value + step + props.items.length) % props.items.length)
  event.currentTarget.parentElement.children[active.value].focus()
}

async function start(mode) {
  const program = item.value
  lines.value = []
  live.value = true
  footer.value = ''
  state.value = 'loading'
  const tests = !/^\s*(async\s+)?fn\s+main\b/m.test(source.value) || (program.mode === 'test' && !custom.value)
  const request = {
    mode: mode || (tests ? 'test' : 'run'),
    name: custom.value ? 'main.rook' : program.file,
    source: source.value,
    argument: custom.value ? '' : program.argument,
    files: custom.value ? {} : { ...program.files }
  }
  const result = await run(request, {
    started: () => { state.value = 'running' },
    lines: (more) => { lines.value.push(...more) }
  })
  state.value = 'idle'
  if (result.message) footer.value = result.message
  else if (mode === 'c') footer.value = result.status ? 'Could not compile' : 'The C11 that a native build compiles'
  else footer.value = `${result.status ? 'Finished with an error' : 'Finished'} in ${Math.max(1, Math.round(result.time))} ms`
}

function keys(event) {
  if (event.key === 'Enter' && (event.ctrlKey || event.metaKey)) {
    event.preventDefault()
    start()
  } else if (event.key === 'Enter' && !event.shiftKey && !event.isComposing) {
    event.preventDefault()
    const before = source.value.slice(0, event.target.selectionStart)
    const indent = before.split('\n').pop().match(/^ */)[0] + (/\{\s*$/.test(before) ? '    ' : '')
    insert(event.target, '\n' + indent)
  } else if (event.key === 'Tab' && !event.shiftKey && event.target.dataset.released !== 'yes') {
    event.preventDefault()
    insert(event.target, '    ')
  }
  event.target.dataset.released = event.key === 'Escape' ? 'yes' : 'no'
}

async function insert(field, text) {
  const { selectionStart: from, selectionEnd: to } = field
  source.value = source.value.slice(0, from) + text + source.value.slice(to)
  await nextTick()
  field.setSelectionRange(from + text.length, from + text.length)
}

function encode(text) {
  let bytes = ''
  for (const byte of new TextEncoder().encode(text)) bytes += String.fromCharCode(byte)
  return btoa(bytes).replaceAll('+', '-').replaceAll('/', '_').replace(/=+$/, '')
}

function decode(text) {
  const bytes = atob(text.replaceAll('-', '+').replaceAll('_', '/'))
  return new TextDecoder().decode(Uint8Array.from(bytes, (c) => c.charCodeAt(0)))
}

const link = computed(() => withBase('/playground.html') + (edited.value ? '#code=' + encode(source.value) : '#' + item.value.name))

function share(event) {
  const url = new URL(link.value, location.href)
  history.replaceState(history.state, '', url.hash)
  copyText(event, url.href)
}

function readHash() {
  const hash = location.hash.slice(1)
  if (hash.startsWith('code=')) {
    try {
      source.value = decode(hash.slice(5))
      custom.value = true
      live.value = true
      lines.value = []
      footer.value = 'Press Run to see the output'
    } catch {
      custom.value = false
    }
    return
  }
  const n = props.items.findIndex((entry) => entry.name === hash)
  if (n >= 0) pick(n)
}

onMounted(() => {
  if (!props.full) return
  readHash()
  addEventListener('hashchange', readHash)
})
onBeforeUnmount(() => {
  if (props.full) removeEventListener('hashchange', readHash)
  stop()
})
</script>

<template>
  <div class="runner" :class="{ full }">
    <div class="runner-bar">
      <div v-if="!full" class="tabs" role="tablist" aria-label="Example programs">
        <button
          v-for="(entry, n) in items"
          :key="entry.name"
          type="button"
          role="tab"
          :aria-selected="n === active"
          :tabindex="n === active ? 0 : -1"
          @click="pick(n)"
          @keydown.right.prevent="moveTab($event, 1)"
          @keydown.left.prevent="moveTab($event, -1)"
        >{{ entry.title }}</button>
      </div>
      <label v-else class="picker">
        <span>Example</span>
        <select :value="custom ? -1 : active" @change="pick(+$event.target.value)">
          <option v-if="custom" :value="-1">Your program</option>
          <option v-for="(entry, n) in items" :key="entry.name" :value="n">{{ entry.title }}</option>
        </select>
      </label>
      <div v-if="full" class="runner-tools">
        <button type="button" class="tool" @click="share">Copy link</button>
        <button type="button" class="tool" :disabled="state !== 'idle'" @click="start('c')">Show C</button>
        <button v-if="state === 'idle'" type="button" class="btn run-button" @click="start()">Run</button>
        <button v-else type="button" class="btn run-button" @click="stop()">Stop</button>
      </div>
    </div>
    <div class="runner-panes">
      <div class="editor">
        <div class="editor-inner">
          <pre aria-hidden="true"><code v-html="html"></code></pre>
          <textarea
            v-model="source"
            :aria-label="'Edit ' + (custom ? 'main.rook' : item.file) + '. Press Escape, then Tab, to leave the editor.'"
            spellcheck="false"
            autocapitalize="off"
            autocomplete="off"
            autocorrect="off"
            wrap="off"
            @keydown="keys"
          ></textarea>
        </div>
      </div>
      <div class="screen" tabindex="0" role="region" aria-label="Program output" aria-live="polite">
        <pre v-if="live"><span v-for="(line, n) in lines" :key="n" :class="{ bad: line.error }">{{ (n ? '\n' : '') + line.text }}</span></pre>
        <pre v-else><span :class="{ bad: failing }">{{ item.output }}</span></pre>
        <p v-if="state === 'loading'">Loading the compiler. The first run downloads 0.7 MB.</p>
        <p v-else-if="state === 'running'">Running</p>
        <p v-else-if="footer">{{ footer }}</p>
      </div>
    </div>
    <div v-if="!full" class="runner-foot">
      <button v-if="state === 'idle'" type="button" class="btn run-button" @click="start()">Run</button>
      <button v-else type="button" class="btn run-button" @click="stop()">Stop</button>
      <span>Edit the code, then run it. It compiles in your browser.</span>
      <a :href="link">Open in the playground</a>
    </div>
  </div>
</template>
