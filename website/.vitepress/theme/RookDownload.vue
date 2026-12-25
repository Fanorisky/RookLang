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
        <p>{{ release.label }} is the current release. One command installs it, and another one keeps it current.</p>
      </div>
    </section>

    <section class="band">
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

    <section class="band mist">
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

    <section class="band">
      <div class="wrap split">
        <div>
          <h2>Stay current</h2>
          <p><code>rook upgrade</code> installs the newest release. The version before it stays on disk, so you can go back.</p>
          <p>Once a day, Rook looks for a new version and tells you about it. It never installs one by itself. <a :href="withBase('/documentation/toolchain.html#installation-and-updates')">Read about updates</a></p>
        </div>
        <RookShell text="rook upgrade --check
rook upgrade
rook upgrade --version 3.0.0
rook upgrade --notify off" />
      </div>
    </section>

    <section class="band mist">
      <div class="wrap split">
        <div>
          <h2>Build from source on Linux</h2>
          <p>You need a C++20 and a C11 compiler, CMake 3.20 or newer, Ninja and nlohmann/json. The tests also use Python 3, Git and OpenSSL.</p>
          <p>The last command prints <code>Hello, Rook!</code> and <code>fib(10) = 55</code>.</p>
        </div>
        <RookShell title="Debian or Ubuntu" text="sudo apt install build-essential cmake ninja-build nlohmann-json3-dev python3 git openssl
git clone --recurse-submodules https://github.com/Fanorisky/RookLang.git
cd RookLang
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 2
ctest --test-dir build --output-on-failure -j 2
build/rook run examples/hello.rook" />
      </div>
    </section>

    <section class="band">
      <div class="wrap split">
        <div>
          <h2>Create your first project</h2>
          <p>A new project has a manifest, a main file and a test. The <a :href="withBase('/documentation/toolchain.html')">tools guide</a> covers packages and editor setup.</p>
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
          <h2>macOS and Windows sources</h2>
          <p>macOS builds from source with Homebrew GCC, Ninja and nlohmann-json. Point <code>CC</code> and <code>CXX</code> at the versioned GCC and G++. On Windows, use the same commands in an MSYS2 MINGW64 shell.</p>
        </div>
        <div>
          <h2>Native plugins</h2>
          <p>Plugin authors can use the standalone headers in the <a href="https://github.com/Fanorisky/CastleVM/releases/tag/plugin-sdk-v1.0.0">CastleVM plugin SDK</a>.</p>
        </div>
      </div>
    </section>
  </main>
</template>
