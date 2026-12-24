<script setup>
import { computed, ref } from 'vue'
import { withBase } from 'vitepress'
import RookCode from './RookCode.vue'
import RookShell from './RookShell.vue'
import RookPlayer from './RookPlayer.vue'
import { sample } from './samples.mjs'
import { release } from './release.mjs'

const tabs = [
  { name: 'Types', ...sample('shapes') },
  { name: 'Server', ...sample('server'), output: '', note: 'Serves http://127.0.0.1:8080/score' },
  { name: 'Game', ...sample('square'), output: '', note: 'Opens a window. Needs the Castrel SDK.' },
  { name: 'Tests', ...sample('score', 'test') }
]
const active = ref(0)
const tab = computed(() => tabs[active.value])

function moveTab(event, step) {
  active.value = (active.value + step + tabs.length) % tabs.length
  event.currentTarget.parentElement.children[active.value].focus()
}

const missing = sample('missing')

const kernels = [
  ['Particles', 0.4551, 0.3955],
  ['Method calls', 0.9076, 0.8542],
  ['Arithmetic', 2.0453, 2.0056],
  ['3D vectors', 0.1095, 0.1099],
  ['Function calls', 1.0118, 1.0279],
  ['Growing arrays', 0.2115, 0.2418],
  ['Game replay', 0.6782, 0.8429],
  ['Matrices', 0.1216, 0.1668],
  ['Retained objects', 1.8899, 5.4808]
].map(([name, c, rook]) => ({ name, c, rook, ratio: rook / c }))
const scale = 3

const commands = [
  ['rook new', 'Start an app, a library, a game or a native plugin'],
  ['rook run --watch', 'Run the source and reload when it changes'],
  ['rook test', 'Run each test in its own virtual machine'],
  ['rook debug', 'Step through source lines'],
  ['rook run --profile', 'Count calls, allocations and pauses'],
  ['rook add', 'Add a package and pin its exact commit'],
  ['rook build --native', 'Compile to an executable through C11'],
  ['rook lsp', 'Give your editor completions and errors']
]

const platforms = [
  ['Linux', 'Ready-made SDK for x86_64, or build from source'],
  ['Windows', 'Build from source with MinGW-w64'],
  ['Android', 'Games through Castrel. Tested on emulators so far'],
  ['Web', 'Games through Castrel, on WebAssembly and WebGL2']
]
</script>

<template>
  <main>
    <section class="hero">
      <div class="wrap hero-grid">
        <div class="hero-copy">
          <h1>A typed language for games and applications</h1>
          <p>Rook runs your program on a virtual machine while you work. When it is ready, the same source compiles to a native executable.</p>
          <div class="actions">
            <a class="btn" :href="withBase('/download.html')">Get Rook</a>
            <a class="btn btn-quiet" href="#play">Play a Rook game</a>
          </div>
          <p class="hero-note">{{ release.label }}. Free and open source under the MIT license.</p>
        </div>
        <div class="hero-code">
          <div class="tabs" role="tablist" aria-label="Example programs">
            <button
              v-for="(item, n) in tabs"
              :id="'tab-' + n"
              :key="item.name"
              type="button"
              role="tab"
              aria-controls="hero-panel"
              :aria-selected="n === active"
              :tabindex="n === active ? 0 : -1"
              @click="active = n"
              @keydown.right.prevent="moveTab($event, 1)"
              @keydown.left.prevent="moveTab($event, -1)"
            >{{ item.name }}</button>
          </div>
          <div id="hero-panel" role="tabpanel" :aria-labelledby="'tab-' + active">
            <RookCode :key="tab.file" :title="tab.file" :source="tab.source" :command="tab.command" :output="tab.output || tab.note" />
          </div>
        </div>
      </div>
      <div class="skyline" aria-hidden="true" :style="{ backgroundImage: `url(${withBase('/media/skyline.png')})` }">
        <i class="knight" :style="{ backgroundImage: `url(${withBase('/media/knight.png')})` }"></i>
        <i class="shard" :style="{ backgroundImage: `url(${withBase('/media/shard.png')})` }"></i>
      </div>
    </section>

    <section id="play" class="band night">
      <div class="wrap">
        <div class="lead">
          <h2>This game is written in Rook</h2>
          <p>Moonkeep is a platformer built with <a href="https://fanorisky.github.io/CastrelEngine/">Castrel Engine</a>. Here its Rook bytecode runs in your browser, on the same virtual machine that runs it on a desktop.</p>
        </div>
        <RookPlayer />
        <p class="after"><a :href="withBase('/games.html')">See more games made with Rook</a></p>
      </div>
    </section>

    <section class="band">
      <div class="wrap split">
        <div>
          <h2>Add a case and the compiler finds what you missed</h2>
          <p>Here <code>Shape</code> gains a <code>Triangle</code>, but <code>area</code> still handles only two shapes. Rook stops the build and names the missing one, with its file and line.</p>
          <p>Types are checked before anything runs. Most of the time you don't write them, because Rook infers them from the code.</p>
          <p><a :href="withBase('/tour.html')">Take the language tour</a></p>
        </div>
        <RookCode title="missing.rook" :source="missing.source.split('\n\n').slice(0, 2).join('\n\n')" mark="Triangle" :command="missing.command" :output="missing.output" error />
      </div>
    </section>

    <section class="band mist">
      <div class="wrap">
        <div class="lead">
          <h2>One source, two ways to run it</h2>
          <p>Develop on CastleVM, where a program starts straight from source. Ship portable bytecode, or let your C compiler turn it into an executable.</p>
        </div>
        <div class="paths">
          <div class="path-source"><strong>main.rook</strong><span>Your program</span></div>
          <div class="path-ends">
            <div><code>rook run</code><strong><img :src="withBase('/castlevm.svg')" width="44" height="44" alt="">CastleVM</strong><span>Fast to start, with live reload, a debugger and a profiler</span></div>
            <div><code>rook build --native</code><strong>Native executable</strong><span>Compiled through C11 and optimized by your C compiler</span></div>
          </div>
        </div>
        <div class="bench">
          <div>
            <h3>Native Rook next to C</h3>
            <p>Time taken by the native build, as a multiple of the same program in C11. Shorter is faster.</p>
            <p>Number-heavy code lands close to C. Programs that keep many objects alive pay for garbage collection.</p>
            <p class="small">Medians of 30 runs on one shared Linux x86-64 VM with GCC 14.2, so expect other numbers on your machine. A tenth kernel, short-lived allocation, is left out because Rook removes its allocations entirely. <a href="https://github.com/Fanorisky/RookLang/blob/main/benchmarks/RESULTS.md">Read the full results</a></p>
          </div>
          <div class="bars">
            <div class="bars-ref" aria-hidden="true"><span>C11 = 1×</span></div>
            <div v-for="k in kernels" :key="k.name" class="bar" tabindex="0" :aria-label="`${k.name}: ${k.ratio.toFixed(2)} times C11. Rook ${k.rook.toFixed(2)} ms, C11 ${k.c.toFixed(2)} ms`">
              <span>{{ k.name }}</span>
              <div class="track"><i :style="{ width: 100 * k.ratio / scale + '%' }"></i><b :style="{ left: 100 * Math.max(1, k.ratio) / scale + '%' }">{{ k.ratio.toFixed(2) }}×</b></div>
              <em role="tooltip">Rook {{ k.rook.toFixed(2) }} ms, C11 {{ k.c.toFixed(2) }} ms</em>
            </div>
          </div>
        </div>
      </div>
    </section>

    <section class="band">
      <div class="wrap">
        <div class="lead">
          <h2>One command does the whole job</h2>
          <p>Projects, packages, tests, debugging and builds all go through <code>rook</code>. The standard library covers collections, JSON, files, processes, and HTTP with TLS.</p>
        </div>
        <dl class="commands">
          <div v-for="[name, text] in commands" :key="name"><dt><code>{{ name }}</code></dt><dd>{{ text }}</dd></div>
        </dl>
        <p class="after"><a :href="withBase('/documentation/toolchain.html')">Read about projects and tools</a></p>
      </div>
    </section>

    <section class="band night start">
      <div class="wrap split">
        <div>
          <h2>Make something with it</h2>
          <dl class="platforms">
            <div v-for="[name, text] in platforms" :key="name"><dt>{{ name }}</dt><dd>{{ text }}</dd></div>
          </dl>
          <div class="actions">
            <a class="btn" :href="withBase('/download.html')">Get Rook</a>
            <a class="btn btn-quiet" :href="withBase('/documentation/language.html')">Read the language guide</a>
          </div>
        </div>
        <RookShell title="Your first project" text="rook new hello
rook run hello
rook test hello
rook build hello --native
hello/out/hello" />
      </div>
    </section>
  </main>
</template>
