<script setup>
import { withBase } from 'vitepress'
import RookIcon from './RookIcon.vue'

const runtimes = [
  { name: 'CastleVM', icon: 'castlevm', state: 'Available', note: 'Run .rbc bytecode during development. The same type checker, verifier, and runtime are shared with native builds.' },
  { name: 'Native C11', icon: 'c11', state: 'Available', note: 'rook build --native writes a C11 executable from the same source.' }
]

const hosts = [
  { name: 'Linux', icon: 'linux', state: 'Available', note: 'Build and run the compiler, CastleVM, and native programs. CI covers Linux x86_64 with glibc.' },
  { name: 'macOS', icon: 'macos', state: 'Available', note: 'Build with Homebrew GCC, Ninja, and nlohmann-json. Set CC and CXX to the versioned GCC tools.' },
  { name: 'Windows', icon: 'windows', state: 'Available', note: 'Build with MSYS2 MinGW-w64 and x86-64 GCC. The resulting programs use the MinGW runtime.' }
]

const games = [
  { name: 'Web', icon: 'web', state: 'Castrel', note: 'Castrel hosts games in the browser. Plugin staging uses the wasm32-web-emscripten resolver target. Castrel checked static registration in a Chromium WebGL2 session.' },
  { name: 'Android', icon: 'android', state: 'Emulator', note: 'Castrel packages Android builds and stages NDK API 28 plugins. Current checks used emulators, including ARM APKs under translation. This is not physical-device evidence.' }
]

const later = [
  { name: 'iOS', icon: 'ios', state: 'Later', note: 'The plugin manual states that iOS is unsupported. There is no Rook or Castrel iOS target in this preview.' },
  { name: 'Other cross-native hosts', icon: 'later', state: 'Later', note: 'Arbitrary cross-native builds are unsupported. Use the named desktop hosts, or stage plugins for a documented Castrel target.' }
]

const tuples = [
  ['x86_64-linux-gnu, aarch64-linux-gnu', 'glibc, shared object or static'],
  ['x86_64-windows-gnu', 'MinGW-w64 DLL or static'],
  ['x86_64-windows-cygwin', 'Cygwin DLL or static'],
  ['aarch64-apple-darwin, x86_64-apple-darwin', 'macOS dylib or static'],
  ['aarch64-android-bionic28, armv7-android-bionic28, x86_64-android-bionic28', 'NDK API 28, static'],
  ['wasm32-web-emscripten', 'Emscripten, static']
]
</script>

<template>
  <main>
    <section class="page-hero">
      <div class="site-wrap">
        <h1>Targets</h1>
        <p>Rook runs on CastleVM and compiles through C11. The lists below separate the language runtimes, the machines that build the toolchain, the Castrel game hosts, and the platforms that are still later work.</p>
      </div>
    </section>

    <section class="band">
      <div class="site-wrap">
        <h2>Run and compile</h2>
        <ul class="target-cards">
          <li v-for="item in runtimes" :key="item.name">
            <span class="icon-tile"><RookIcon :name="item.icon" /></span>
            <div>
              <div class="target-title">
                <strong>{{ item.name }}</strong>
                <span class="target-state">{{ item.state }}</span>
              </div>
              <p>{{ item.note }}</p>
            </div>
          </li>
        </ul>
      </div>
    </section>

    <section class="band band-white">
      <div class="site-wrap">
        <h2>Build the toolchain</h2>
        <p class="band-lead">These are the desktop hosts named by the Rook build notes. Start from <a :href="withBase('/download.html')">Build from source</a>.</p>
        <ul class="target-cards">
          <li v-for="item in hosts" :key="item.name">
            <span class="icon-tile"><RookIcon :name="item.icon" /></span>
            <div>
              <div class="target-title">
                <strong>{{ item.name }}</strong>
                <span class="target-state">{{ item.state }}</span>
              </div>
              <p>{{ item.note }}</p>
            </div>
          </li>
        </ul>
      </div>
    </section>

    <section class="band">
      <div class="site-wrap">
        <h2>Game and plugin hosts</h2>
        <p class="band-lead">Graphics, audio, and mobile or browser packaging come from <a href="https://fanorisky.github.io/CastrelEngine/">Castrel Engine</a>. A CPU name in the plugin resolver is not the same as a verified device.</p>
        <ul class="target-cards">
          <li v-for="item in games" :key="item.name">
            <span class="icon-tile"><RookIcon :name="item.icon" /></span>
            <div>
              <div class="target-title">
                <strong>{{ item.name }}</strong>
                <span class="target-state">{{ item.state }}</span>
              </div>
              <p>{{ item.note }}</p>
            </div>
          </li>
        </ul>
      </div>
    </section>

    <section class="band band-white">
      <div class="site-wrap">
        <h2>Later</h2>
        <p class="band-lead">These names are listed so the target map stays complete. They are not available in the current preview.</p>
        <ul class="target-cards">
          <li v-for="item in later" :key="item.name" class="later">
            <span class="icon-tile"><RookIcon :name="item.icon" /></span>
            <div>
              <div class="target-title">
                <strong>{{ item.name }}</strong>
                <span class="target-state">{{ item.state }}</span>
              </div>
              <p>{{ item.note }}</p>
            </div>
          </li>
        </ul>
      </div>
    </section>

    <section class="band">
      <div class="site-wrap">
        <h2>Plugin resolver tuples</h2>
        <p class="band-lead">Native plugins declare these toolchain tuples. Consult each plugin test matrix before shipping. See the <a :href="withBase('/documentation/plugins.html')">plugin manual</a>.</p>
        <div class="tuple-table">
          <table>
            <thead>
              <tr><th>Toolchain tuple</th><th>Registration</th></tr>
            </thead>
            <tbody>
              <tr v-for="row in tuples" :key="row[0]">
                <td><code>{{ row[0] }}</code></td>
                <td>{{ row[1] }}</td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>
    </section>
  </main>
</template>
