<script setup>
import { withBase } from 'vitepress'
import RookRunner from './RookRunner.vue'
import { examples } from './samples.mjs'
</script>

<template>
  <main class="playground">
    <div class="playground-head">
      <h1>Playground</h1>
      <p>The Rook compiler and CastleVM run inside this page, so your code stays on your device.</p>
    </div>
    <RookRunner :items="examples" full />
    <div class="playground-notes">
      <p>Press Ctrl+Enter to run. A program without <code>main</code> runs its tests. Files last until the program ends, and network and process calls need Rook on your computer.</p>
      <p>This page runs the development version of Rook, which may be newer than the <a :href="withBase('/download.html')">download</a>. <a :href="withBase('/playground/licenses.txt')">Licenses</a></p>
    </div>
  </main>
</template>
