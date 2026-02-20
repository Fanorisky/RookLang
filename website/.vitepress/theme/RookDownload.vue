<script setup>
import { withBase } from 'vitepress'
import RookIcon from './RookIcon.vue'

async function copyBlock(event) {
  const button = event.currentTarget
  const text = button.closest('.listing').querySelector('code').innerText
  await navigator.clipboard.writeText(text)
  button.textContent = 'Copied'
  setTimeout(() => { button.textContent = 'Copy' }, 1500)
}
</script>

<template>
  <main>
    <section class="page-hero">
      <div class="site-wrap">
        <h1>Build Rook from source</h1>
        <p>Rook builds from source on Linux, macOS, and Windows with Cygwin. The repository includes CastleVM as a submodule. The current public preview is <code>plugin-sdk-v1.0.0-rc.1</code>.</p>
      </div>
    </section>

    <section class="band">
      <div class="site-wrap download-body">
        <h2>Get the source</h2>
        <figure class="listing">
          <figcaption><span>shell</span><button type="button" @click="copyBlock">Copy</button></figcaption>
          <pre><code>git clone --recurse-submodules https://github.com/<wbr>Fanorisky/<wbr>RookLang.git
cd RookLang</code></pre>
        </figure>

        <h2><span class="icon-tile"><RookIcon name="linux" /></span> Linux</h2>
        <p>On Debian or Ubuntu, install a C++20 compiler, a C11 compiler, CMake 3.20 or newer, Ninja, nlohmann/json, Python 3, Git, and OpenSSL.</p>
        <figure class="listing">
          <figcaption><span>shell</span><button type="button" @click="copyBlock">Copy</button></figcaption>
          <pre><code>sudo apt install build-essential cmake ninja-build nlohmann-json3-dev python3 git openssl
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 2
ctest --test-dir build --output-on-failure -j 2
build/rook run examples/hello.rook</code></pre>
        </figure>
        <p>The example prints <code>Hello, Rook!</code> and <code>fib(10) = 55</code>.</p>

        <div class="host-pair">
          <section>
            <h2><span class="icon-tile"><RookIcon name="macos" /></span> macOS</h2>
            <p>macOS builds use Homebrew GCC, Ninja, and nlohmann-json. Set <code>CC</code> and <code>CXX</code> to the matching versioned GCC and G++ executables.</p>
          </section>
          <section>
            <h2><span class="icon-tile"><RookIcon name="windows" /></span> Windows</h2>
            <p>Windows builds run inside Cygwin with x86-64 GCC, Ninja, CMake, and nlohmann-json. Executables from that toolchain need the Cygwin runtime.</p>
          </section>
        </div>

        <h2>Create a project</h2>
        <figure class="listing">
          <figcaption><span>shell</span><button type="button" @click="copyBlock">Copy</button></figcaption>
          <pre><code>export PATH="$PWD/build:$PATH"
rook new hello
rook test hello
rook run hello
rook build hello --native
hello/out/hello</code></pre>
        </figure>
        <p>See the <a :href="withBase('/documentation/toolchain.html')">toolchain guide</a> for packages and editor integration, and the <a :href="withBase('/targets.html')">targets page</a> for CastleVM, C11, Castrel hosts, and later platforms. Use <a href="https://fanorisky.github.io/CastrelEngine/">Castrel Engine</a> when the program needs graphics, audio, or input.</p>

        <h2>Releases</h2>
        <p>Tagged archives are published on <a href="https://github.com/Fanorisky/RookLang/releases">GitHub Releases</a>. The standalone plugin headers live in the <a href="https://github.com/Fanorisky/CastleVM/releases/tag/plugin-sdk-v1.0.0">CastleVM plugin SDK</a>.</p>
      </div>
    </section>
  </main>
</template>
