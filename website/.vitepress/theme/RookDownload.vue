<script setup>
import { withBase } from 'vitepress'
import RookShell from './RookShell.vue'
import { release } from './release.mjs'

const archive = release.linux.split('/').pop()
const folder = archive.replace('.tar.gz', '')
</script>

<template>
  <main>
    <section class="page-hero">
      <div class="wrap">
        <h1>Get Rook</h1>
        <p v-if="release.stable">{{ release.label }} is the current release.</p>
        <p v-else>{{ release.label }} is available for Linux today. The stable 2.0.0 release is still being prepared, so details may change.</p>
      </div>
    </section>

    <section class="band">
      <div class="wrap split">
        <div>
          <h2>Linux x86_64</h2>
          <p>The SDK holds the compiler, CastleVM, the standard library and the headers. Unpack it anywhere and add its <code>bin</code> folder to your path.</p>
          <div class="actions">
            <a class="btn" :href="release.linux">Download the SDK</a>
            <span>{{ release.linuxSize }}, tar.gz</span>
          </div>
          <p class="small"><a :href="release.checksums">SHA-256 checksums</a>, <a :href="release.source">source archive</a> ({{ release.sourceSize }}), <a :href="release.page">release notes</a></p>
          <p class="small">To compile native executables you also need a C11 and C++20 toolchain, such as <code>build-essential</code> on Debian.</p>
        </div>
        <RookShell :text="`curl -LO ${release.linux}
tar xzf ${archive}
export PATH=&quot;$PWD/${folder}/bin:$PATH&quot;
rook --version`" />
      </div>
    </section>

    <section class="band mist">
      <div class="wrap split">
        <div>
          <h2>Windows</h2>
          <p>Build from source in an MSYS2 MinGW-w64 shell. Install the GCC, CMake, Ninja and nlohmann-json packages for that shell first, along with Git.</p>
          <p>The programs you build use the MinGW runtime.</p>
        </div>
        <RookShell title="MSYS2 MinGW-w64" text="git clone --recurse-submodules https://github.com/Fanorisky/RookLang.git
cd RookLang
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 2
./build/rook.exe run examples/hello.rook" />
      </div>
    </section>

    <section class="band">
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

    <section class="band mist">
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

    <section class="band">
      <div class="wrap thirds">
        <div>
          <h2>Android and web</h2>
          <p>Rook reaches both through Castrel Engine. See its <a href="https://github.com/Fanorisky/CastrelEngine/tree/main/android">Android</a> and <a href="https://github.com/Fanorisky/CastrelEngine/tree/main/web">web</a> build guides.</p>
        </div>
        <div>
          <h2>macOS</h2>
          <p>Builds from source with Homebrew GCC, Ninja and nlohmann-json. Point <code>CC</code> and <code>CXX</code> at the versioned GCC and G++.</p>
        </div>
        <div>
          <h2>Native plugins</h2>
          <p>Plugin authors can use the standalone headers in the <a href="https://github.com/Fanorisky/CastleVM/releases/tag/plugin-sdk-v1.0.0">CastleVM plugin SDK</a>.</p>
        </div>
      </div>
    </section>
  </main>
</template>
