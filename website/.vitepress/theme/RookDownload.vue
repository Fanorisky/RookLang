<script setup>
import { withBase } from 'vitepress'
import RookShell from './RookShell.vue'
import { install, release } from './release.mjs'
</script>

<template>
  <main>
    <section class="page-hero">
      <div class="wrap">
        <h1>Get Rook</h1>
        <p v-if="release.published">{{ release.label }} is the current release. One command installs it, and another one keeps it current.</p>
        <template v-else>
          <p>Try Rook in your browser or build it locally. The Rook {{ release.version }} SDK archives are not yet published.</p>
          <div class="actions">
            <a class="btn" :href="withBase('/playground.html')">Open the playground</a>
            <a href="#source">Build from source</a>
          </div>
        </template>
      </div>
    </section>

    <section v-if="release.published" class="band">
      <div class="wrap split">
        <div>
          <h2>Linux x86_64</h2>
          <p>The command installs into <code>~/.rook</code> without root and adds it to your path. Open a new terminal when it is done.</p>
          <p>To compile native executables you also need a C11 and C++20 toolchain, such as <code>build-essential</code> on Debian.</p>
          <p class="small">Or unpack the <a :href="release.linux">archive</a> ({{ release.linuxSize }}) anywhere. <a :href="release.checksums">SHA-256 checksums</a>, <a :href="release.source">source archive</a> ({{ release.sourceSize }}), <a :href="release.page">release notes</a></p>
        </div>
        <RookShell :text="`${install.linux}
rook --version`" />
      </div>
    </section>

    <section v-if="release.published" class="band mist">
      <div class="wrap split">
        <div>
          <h2>Windows x86_64</h2>
          <p>Run the command in PowerShell. It installs for your user, so it needs no administrator rights.</p>
          <p>To compile native executables, use the GCC of an <a href="https://www.msys2.org/">MSYS2</a> MINGW64 shell.</p>
          <p class="small">Or unpack the <a :href="release.windows">archive</a> ({{ release.windowsSize }}) anywhere. <a :href="release.windowsChecksums">SHA-256 checksums</a></p>
        </div>
        <RookShell title="PowerShell" :text="`${install.windows}
rook --version`" />
      </div>
    </section>

    <section v-if="release.published" class="band">
      <div class="wrap split">
        <div>
          <h2>Stay current</h2>
          <p><code>rook upgrade</code> installs the newest release. The version before it stays on disk, so you can go back.</p>
          <p>Once a day, Rook looks for a new version and tells you about it. It never installs one by itself. <a :href="withBase('/documentation/toolchain.html#installation-and-updates')">Read about updates</a></p>
        </div>
        <RookShell :text="`rook upgrade --check
rook upgrade
rook upgrade --version ${release.version}
rook upgrade --notify off`" />
      </div>
    </section>

    <section id="source" class="band mist">
      <div class="wrap split">
        <div>
          <h2>Build from source on Linux</h2>
          <p>You need Git, C11 and C++20 compilers, CMake 3.20 or newer, Ninja and nlohmann/json 3.9 or newer. The tests also use Python 3.9 or newer and OpenSSL.</p>
          <p>The recursive clone includes CastleVM. For an existing checkout, run <code>git submodule update --init --recursive</code> before configuring CMake.</p>
          <p>The last command prints <code>Hello, Rook!</code> and <code>fib(10) = 55</code>. To run the tests, use <code>ctest --test-dir build --output-on-failure -j 2</code>.</p>
        </div>
        <RookShell title="Debian or Ubuntu" :text="`sudo apt install build-essential cmake ninja-build nlohmann-json3-dev python3 git openssl
${install.source}`" />
      </div>
    </section>

    <section class="band">
      <div class="wrap split">
        <div>
          <h2>Create your first project</h2>
          <p>Run these commands in the same terminal. A new project has a manifest, a main file and a test. The <a :href="withBase('/documentation/toolchain.html')">tools guide</a> covers packages and editor setup.</p>
        </div>
        <RookShell text="rook new hello
rook run hello
rook test hello
rook build hello --native
hello/out/hello" />
      </div>
    </section>

    <section class="band mist">
      <div class="wrap thirds">
        <div>
          <h2>Android and web</h2>
          <p>Rook reaches both through Castrel Engine. See its <a href="https://github.com/Fanorisky/CastrelEngine/tree/main/android">Android</a> and <a href="https://github.com/Fanorisky/CastrelEngine/tree/main/web">web</a> build guides.</p>
        </div>
        <div>
          <h2>macOS</h2>
          <p>Run <code>brew install gcc cmake ninja nlohmann-json openssl@3</code>. Set <code>CC</code> and <code>CXX</code> to the versioned Homebrew GCC and G++ executables, then follow the Linux instructions starting at <code>git clone</code>.</p>
        </div>
        <div>
          <h2>Windows</h2>
          <p>Use an <a href="https://www.msys2.org/">MSYS2</a> MINGW64 shell with Git, GCC, CMake and Ninja. Follow the <a href="https://github.com/Fanorisky/RookLang/blob/main/.github/windows.sh">Windows build script</a> to install the nlohmann/json headers before configuring Rook.</p>
        </div>
      </div>
    </section>
  </main>
</template>
