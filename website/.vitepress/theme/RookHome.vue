<script setup>
import { computed, ref } from 'vue'
import { withBase } from 'vitepress'
import RookCode from './RookCode.vue'
import RookShell from './RookShell.vue'
import RookRunner from './RookRunner.vue'
import { examples, ledger, sample } from './samples.mjs'
import { data as registry } from './packages.data.mjs'
import { install, release } from './release.mjs'

const live = examples.slice(0, 3)
const packages = ['sqlite', 'mathx', 'scoreboard'].map((name) => registry.find((item) => item.name === name)).filter(Boolean)

const uses = [
  {
    title: 'Command-line tools',
    text: 'Read arguments and files, print results and return an exit code. This one counts repeated words.',
    code: { ...sample('words'), command: 'rook run words.rk -- notes.txt' },
    link: ['/playground.html#words', 'Run it in the playground']
  },
  {
    title: 'HTTP services',
    text: 'Handle requests with ordinary async functions. The http module serves and fetches over HTTP and HTTPS.',
    code: { ...sample('notes'), command: 'curl -d "Call Rani" localhost:8080/notes' },
    link: ['/documentation/application.html#http-and-tls', 'Read about HTTP and TLS']
  },
  {
    title: 'Automation',
    text: 'Start other programs and wait for them without blocking. This script stops at the first step that fails.',
    code: sample('release'),
    link: ['/documentation/application.html#bytes-and-processes', 'Read about processes']
  },
  {
    title: 'Databases',
    text: 'Add the SQLite package and query it with typed functions. Packages can wrap any C or C++ library this way.',
    code: ledger,
    link: ['/packages.html', 'Browse packages']
  }
]
const use = ref(0)
const current = computed(() => uses[use.value])

const overdue = sample('overdue')

const kernels = [
  ['Object trees', 11.652, 5.430],
  ['Retained objects', 0.575, 0.426],
  ['Input replay', 0.439, 0.434],
  ['Function calls', 0.993, 0.991],
  ['Arithmetic', 1.968, 1.967],
  ['Method calls', 0.921, 0.930],
  ['Particles', 0.204, 0.210],
  ['3D vectors', 0.060, 0.063],
  ['Recursion', 0.950, 1.042],
  ['Growing arrays', 0.092, 0.127],
  ['Matrices', 0.045, 0.067]
].map(([name, c, rook]) => ({ name, c, rook, ratio: rook / c }))
const scale = 2

const claims = [
  ['Compiled from the first run', 'There is no build step to wait for. Each function becomes machine code when it is first called, on 64-bit Linux, Windows and Android.'],
  ['Small objects cost little', 'An object that never leaves its function takes no memory from the heap. The others are placed one after the other, and memory that nothing uses is taken back as a whole.'],
  ['Nothing extra to install', 'The compiler is part of the runtime and depends on no other library. In a browser, it produces WebAssembly.']
]

const app = '/documentation/application.html'
const modules = [
  ['core', 'Option and Result, for values that may be missing or fail', '/documentation/collections.html#optional-values-and-results'],
  ['collections', 'Maps, queues, and map, filter, fold and find', '/documentation/collections.html'],
  ['json', 'Parse and write JSON, with exact numbers', app + '#json'],
  ['http', 'HTTP clients and servers, with TLS', app + '#http-and-tls'],
  ['fs', 'Read, write and remove files', app + '#files-and-paths'],
  ['path', 'Join and split file paths', app + '#files-and-paths'],
  ['thread', 'Parallel workers and typed channels', app + '#worker-threads'],
  ['process', 'Run programs and collect their output', app + '#bytes-and-processes'],
  ['bytes', 'Binary data and UTF-8 conversion', app + '#bytes-and-processes'],
  ['env', 'Arguments and environment variables', app + '#environment-and-time'],
  ['time', 'Clocks and delays', app + '#environment-and-time']
]

const commands = [
  ['rook new', 'Start an application, a library or a native plugin'],
  ['rook run --watch', 'Run the source and reload when it changes'],
  ['rook test', 'Run each test in its own virtual machine'],
  ['rook debug', 'Step through source lines'],
  ['rook run --profile', 'Count calls, allocations and pauses'],
  ['rook add', 'Add a package and pin its exact commit'],
  ['rook build --native', 'Compile to an executable through C11'],
  ['rook lsp', 'Give your editor completions and errors']
]
</script>

<template>
  <main>
    <section class="hero board">
      <div class="wrap hero-grid">
        <div class="hero-copy">
          <h1>A general-purpose language for tools, services and native apps</h1>
          <p>Rook checks your types, compiles your program to machine code the moment you run it, and builds the same source into a native executable when you ship.</p>
          <div v-if="release.published" class="actions">
            <a class="btn" :href="withBase('/download.html')">Get Rook</a>
            <a class="btn btn-quiet" :href="withBase('/tour.html')">Take the tour</a>
          </div>
          <div v-else class="actions">
            <a class="btn" :href="withBase('/playground.html')">Try in browser</a>
            <a class="btn btn-quiet" :href="withBase('/download.html')">Build from source</a>
          </div>
          <p class="hero-note">{{ release.label }}. Free and open source under the MIT license.</p>
        </div>
        <RookRunner :items="live" />
      </div>
      <div class="march" aria-hidden="true"><div class="wrap"><i></i><img :src="withBase('/rook-light.svg')" width="80" height="84" alt=""></div></div>
    </section>

    <section class="band">
      <div class="wrap">
        <h2>What you can write with it</h2>
        <div class="uses">
          <div class="use-list" role="tablist" aria-label="Kinds of programs">
            <button v-for="(entry, n) in uses" :key="entry.title" type="button" role="tab" :aria-selected="n === use" aria-controls="use-panel" @click="use = n">{{ entry.title }}</button>
          </div>
          <div id="use-panel" role="tabpanel" class="use-panel">
            <div class="use-text">
              <p>{{ current.text }}</p>
              <p><a :href="withBase(current.link[0])">{{ current.link[1] }}</a></p>
            </div>
            <RookCode :key="current.title" :title="current.code.file" :source="current.code.source" :command="current.code.command" :output="current.code.output" />
          </div>
        </div>
      </div>
    </section>

    <section class="band mist">
      <div class="wrap split">
        <div>
          <h2>Add a case and the compiler finds what you missed</h2>
          <p>Here <code>Status</code> gains <code>Overdue</code>, but <code>describe</code> still handles only two cases. Rook stops the build and names the missing one, with its file and line.</p>
          <p>Types are checked before anything runs. Most of the time you don't write them, because Rook infers them from the code. There is no null, so a missing value is always visible in the type.</p>
          <p><a :href="withBase('/playground.html#overdue')">Fix it in the playground</a></p>
        </div>
        <RookCode title="overdue.rk" :source="overdue.source.split('\n\n').slice(0, 2).join('\n\n')" mark="Overdue" :command="overdue.command" :output="overdue.output" error />
      </div>
    </section>

    <section class="band">
      <div class="wrap">
        <div class="lead">
          <h2>One source, two ways to run it</h2>
          <p>Develop on CastleVM, which starts straight from source and compiles as it runs. Ship portable bytecode, or let your C compiler turn it into an executable.</p>
        </div>
        <div class="paths">
          <div class="path-source"><strong>main.rk</strong><span>Your program</span></div>
          <div class="path-ends">
            <div><code>rook run</code><strong><img :src="withBase('/castlevm.svg')" width="44" height="44" alt="">CastleVM</strong><span>Machine code as you go, with live reload, a debugger and a profiler</span></div>
            <div><code>rook build --native</code><strong>Native executable</strong><span>Compiled through C11 and optimized by your C compiler</span></div>
          </div>
        </div>
        <dl class="claims">
          <div v-for="[name, text] in claims" :key="name"><dt>{{ name }}</dt><dd>{{ text }}</dd></div>
        </dl>
        <div class="bench">
          <div>
            <h3>Native Rook next to C</h3>
            <p>Time taken by the native build, as a multiple of the same program in C11. Shorter is faster.</p>
            <p>Most code runs at the speed of C. Programs that create many objects can be faster, because the C versions allocate and free each one with <code>malloc</code>.</p>
            <p class="small">Medians of 15 runs on one shared Linux x86-64 VM with GCC 13.3, so expect other numbers on your machine. Short-lived allocation is left out because Rook removes its allocations entirely, and so are the <code>Float32</code> versions of three kernels. Matrices take 2.4 times as long as C there. <a href="https://github.com/Fanorisky/RookLang/blob/main/benchmarks/RESULTS.md">Read the full results</a></p>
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

    <section class="band mist">
      <div class="wrap library">
        <div>
          <h2>In the standard library</h2>
          <p>These modules come with Rook and work the same from source, bytecode and native builds.</p>
          <ul class="index">
            <li v-for="[name, text, url] in modules" :key="name"><a :href="withBase(url)"><code>{{ name }}</code></a><span>{{ text }}</span></li>
          </ul>
          <p class="after"><a :href="withBase('/documentation/library.html')">See every module and function</a></p>
        </div>
        <div>
          <h2>Ready to add</h2>
          <p>Packages install with <code>rook add</code>, fixed to an exact commit and hash.</p>
          <ul class="index">
            <li v-for="item in packages" :key="item.name"><a :href="withBase('/packages.html#' + item.name)"><code>{{ item.name }}</code></a><span>{{ item.description }}</span></li>
          </ul>
          <p class="after"><a :href="withBase('/packages.html')">Search or publish packages</a></p>
          <p>Making a game? <a href="https://fanorisky.github.io/CastrelEngine/">Castrel Engine</a> is built on Rook.</p>
        </div>
      </div>
    </section>

    <section class="band">
      <div class="wrap">
        <div class="lead">
          <h2>One command does the whole job</h2>
          <p>Projects, packages, tests, debugging and builds all go through <code>rook</code>.</p>
        </div>
        <dl class="commands">
          <div v-for="[name, text] in commands" :key="name"><dt><code>{{ name }}</code></dt><dd>{{ text }}</dd></div>
        </dl>
        <p class="after"><a :href="withBase('/documentation/toolchain.html')">Read about projects and tools</a>, or let libraries write code with <a :href="withBase('/documentation/generators.html')">macros and generated code</a></p>
      </div>
    </section>

    <section class="band board start">
      <div class="wrap split">
        <div>
          <h2>{{ release.published ? 'Start your first project' : 'Run Rook locally' }}</h2>
          <p v-if="release.published">Install Rook with one command on Linux and Windows. On macOS, build it from source.</p>
          <p v-else>Clone the repository with CastleVM, build the compiler and run the example. The build guide lists the tools you need for Linux, Windows and macOS.</p>
          <div class="actions">
            <a class="btn" :href="withBase('/download.html')">{{ release.published ? 'Get Rook' : 'Build guide' }}</a>
            <a class="btn btn-quiet" :href="withBase('/documentation/language.html')">Read the language guide</a>
          </div>
        </div>
        <RookShell v-if="release.published" title="Terminal" :text="`${install.linux}
rook new hello
rook run hello
rook test hello
rook build hello --native`" />
        <RookShell v-else title="Linux" :text="install.source" />
      </div>
    </section>
  </main>
</template>
