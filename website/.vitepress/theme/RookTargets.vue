<script setup>
import { withBase } from 'vitepress'

const groups = [
  { title: 'Run and compile', items: [
    ['CastleVM', 'Available', 'Runs source and portable .rbc bytecode during development.'],
    ['Native C11', 'Available', 'rook build --native compiles the same source to an executable.']
  ] },
  { title: 'Computers', lead: 'These systems run the compiler, CastleVM and native programs.', items: [
    ['Linux', 'Available', 'CI covers x86_64 with glibc. A ready-made SDK is on the download page.'],
    ['Windows', 'Available', 'Build with MSYS2 MinGW-w64 and x86-64 GCC. Programs use the MinGW runtime.'],
    ['macOS', 'Available', 'Build with Homebrew GCC, Ninja and nlohmann-json. Set CC and CXX to the versioned GCC tools.']
  ] },
  { title: 'Phones and browsers', lead: 'Castrel Engine packages games for these systems.', items: [
    ['Android', 'Early', 'Castrel builds APKs and stages plugins for NDK API 28. Tests so far used emulators, not physical phones.'],
    ['Web', 'Early', 'Games run on WebAssembly and WebGL2, tested in Chromium. The Platformer demo on this site is one.']
  ] },
  { title: 'Not supported', items: [
    ['iOS', 'No', 'Neither Rook nor Castrel has an iOS target.'],
    ['Other cross-compiling', 'No', 'Build on the system you target, or use a Castrel target above.']
  ] }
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
      <div class="wrap">
        <h1>Targets</h1>
        <p>Where Rook programs run today, and how far each target has been tested.</p>
      </div>
    </section>
    <section class="band">
      <div class="wrap targets">
        <section v-for="group in groups" :key="group.title">
          <div>
            <h2>{{ group.title }}</h2>
            <p v-if="group.lead">{{ group.lead }}</p>
          </div>
          <ul>
            <li v-for="[name, state, text] in group.items" :key="name">
              <strong><img v-if="name === 'CastleVM'" :src="withBase('/castlevm.svg')" width="36" height="36" alt="">{{ name }}</strong>
              <span class="state" :class="state.toLowerCase()">{{ state === 'No' ? 'Not available' : state }}</span>
              <p>{{ text }}</p>
            </li>
          </ul>
        </section>
      </div>
    </section>
    <section class="band mist">
      <div class="wrap">
        <h2>Native plugin targets</h2>
        <p class="sub">Plugins name the toolchains they support. Check a plugin's own tests before you ship it. The <a :href="withBase('/documentation/plugins.html')">plugin guide</a> has the details.</p>
        <div class="table">
          <table>
            <thead><tr><th>Toolchain</th><th>Registration</th></tr></thead>
            <tbody>
              <tr v-for="row in tuples" :key="row[0]">
                <td><code v-for="name in row[0].split(', ')" :key="name">{{ name }}</code></td>
                <td>{{ row[1] }}</td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>
    </section>
  </main>
</template>
