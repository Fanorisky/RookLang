<script setup>
import { withBase } from 'vitepress'
import { highlightRook } from './highlight.mjs'
import RookIcon from './RookIcon.vue'

const sample = `enum Pickup { Coin(value: Int), Key, Heart }

fn points(item: Pickup) -> Int {
    return match item {
        Coin(n) => n
        Key => 50
        Heart => 0
    }
}

fn main() {
    let items = [Coin(10), Key, Heart, Coin(5)]
    var score = 0
    for item in items { score += points(item) }
    print("Score \${score}")
}`

const highlighted = highlightRook(sample)

const targets = [
  { name: 'CastleVM', icon: 'castlevm', state: 'Available', note: 'Bytecode runtime for development' },
  { name: 'Native C11', icon: 'c11', state: 'Available', note: 'Native executable from the same source' },
  { name: 'Linux', icon: 'linux', state: 'Available', note: 'Desktop build and run' },
  { name: 'macOS', icon: 'macos', state: 'Available', note: 'Desktop build with Homebrew GCC' },
  { name: 'Windows', icon: 'windows', state: 'Available', note: 'Desktop build with MinGW-w64' },
  { name: 'Web', icon: 'web', state: 'Castrel', note: 'Game host and wasm32 Emscripten plugins' },
  { name: 'Android', icon: 'android', state: 'Emulator', note: 'Castrel packaging. Checks used emulators' },
  { name: 'iOS', icon: 'ios', state: 'Later', note: 'Not supported yet' }
]

async function copyHome(event) {
  const button = event.currentTarget
  const text = button.closest('.listing').querySelector('code').innerText
  await navigator.clipboard.writeText(text)
  button.textContent = 'Copied'
  setTimeout(() => { button.textContent = 'Copy' }, 1500)
}
</script>

<template>
  <main>
    <section class="hero">
      <div class="site-wrap hero-row">
        <img :src="withBase('/rook.svg')" alt="" class="hero-mark">
        <div>
          <h1>Rook</h1>
          <p>A statically typed language for applications and games. Run a program on CastleVM during development, then compile the same source to a native executable through C11.</p>
          <div class="hero-actions">
            <a class="btn" :href="withBase('/download.html')">Build from source</a>
            <a class="text-link" :href="withBase('/targets.html')">See targets</a>
            <a class="text-link" :href="withBase('/documentation/language.html')">Language guide</a>
          </div>
          <p class="hero-note">Public preview: plugin SDK <code>plugin-sdk-v1.0.0-rc.1</code></p>
        </div>
      </div>
    </section>

    <section class="band">
      <div class="site-wrap">
        <div class="band-head">
          <h2>Targets</h2>
          <a :href="withBase('/targets.html')">All targets</a>
        </div>
        <p class="band-lead">One Rook program can run on CastleVM or compile through C11. Desktop hosts are Linux, macOS, and Windows with MinGW-w64. Web and Android packaging go through Castrel. iOS is listed for later.</p>
        <ul class="target-grid">
          <li v-for="target in targets" :key="target.name" :class="{ later: target.state === 'Later' }">
            <span class="icon-tile"><RookIcon :name="target.icon" /></span>
            <strong>{{ target.name }}</strong>
            <span class="target-state">{{ target.state }}</span>
            <small>{{ target.note }}</small>
          </li>
        </ul>
      </div>
    </section>

    <section class="band band-white">
      <div class="site-wrap split">
        <div>
          <h2>Example</h2>
          <p>The program prints <code>Score 65</code>. Add a variant to <code>Pickup</code> and the compiler identifies the missing case in <code>points</code>.</p>
          <ul class="feature-list">
            <li><span class="icon-tile"><RookIcon name="castlevm" /></span><span><code>rook run</code> executes the program on CastleVM.</span></li>
            <li><span class="icon-tile"><RookIcon name="c11" /></span><span><code>rook build --native</code> writes a C11 executable.</span></li>
            <li><span class="icon-tile"><RookIcon name="castrel" /></span><span><a href="https://fanorisky.github.io/CastrelEngine/">Castrel Engine</a> adds graphics, audio, and input.</span></li>
            <li><span class="icon-tile"><RookIcon name="plugin" /></span><span>Native plugins build from pinned source after an explicit trust flag.</span></li>
          </ul>
        </div>
        <figure class="listing">
          <figcaption>
            <span>score.rook</span>
            <button type="button" @click="copyHome">Copy</button>
          </figcaption>
          <pre><code v-html="highlighted"></code></pre>
        </figure>
      </div>
    </section>

    <section class="band band-accent">
      <div class="site-wrap">
        <h2>Manuals</h2>
        <div class="manual-grid">
          <a :href="withBase('/documentation/language.html')"><span class="icon-tile"><RookIcon name="book" /></span><strong>Language guide</strong><span>Bindings, types, functions, and matching</span></a>
          <a :href="withBase('/documentation/toolchain.html')"><span class="icon-tile"><RookIcon name="tools" /></span><strong>Projects and tools</strong><span>Create, test, run, and compile a project</span></a>
          <a :href="withBase('/documentation/plugins.html')"><span class="icon-tile"><RookIcon name="plugin" /></span><strong>Native plugins</strong><span>Typed components and the registry</span></a>
          <a :href="withBase('/documentation/embedding.html')"><span class="icon-tile"><RookIcon name="castlevm" /></span><strong>Embedding</strong><span>Host the compiler or CastleVM from C and C++</span></a>
        </div>
      </div>
    </section>

    <section class="band band-white">
      <div class="site-wrap">
        <h2>Changes</h2>
        <div class="change-list">
          <a :href="withBase('/changelog.html')"><strong>Native plugin SDK 1.0.0</strong><span>Typed native packages, frozen registry bundles, and ABI 1.0.</span></a>
          <a :href="withBase('/changelog.html')"><strong>Rook 2.0.0</strong><span>Async tasks, HTTP, packages, and C11 compilation on Linux, macOS, and Windows.</span></a>
        </div>
      </div>
    </section>
  </main>
</template>
