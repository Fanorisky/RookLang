<script setup>
import { withBase } from 'vitepress'
import RookIcon from './RookIcon.vue'
</script>

<template>
  <main>
    <section class="page-hero">
      <div class="site-wrap">
        <h1>Documentation</h1>
        <p>Start with the language guide, then the command-line tools. Native plugins, embedding, and the target map have their own pages.</p>
      </div>
    </section>
    <section class="band">
      <div class="site-wrap docs-grid">
        <section>
          <h2><span class="icon-tile"><RookIcon name="book" /></span> Language</h2>
          <a :href="withBase('/documentation/language.html')">Language guide</a>
          <a :href="withBase('/documentation/collections.html')">Collections and Option</a>
          <a :href="withBase('/documentation/advanced.html')">Advanced features</a>
          <a :href="withBase('/documentation/application.html')">Application libraries</a>
        </section>
        <section>
          <h2><span class="icon-tile"><RookIcon name="tools" /></span> Tools</h2>
          <a :href="withBase('/documentation/toolchain.html')">Projects and tools</a>
          <a :href="withBase('/documentation/plugins.html')">Native plugins</a>
          <a :href="withBase('/documentation/sdk.html')">Linux SDK</a>
        </section>
        <section>
          <h2><span class="icon-tile"><RookIcon name="castlevm" /></span> Hosts</h2>
          <a :href="withBase('/targets.html')">Targets</a>
          <a :href="withBase('/documentation/embedding.html')">Embedding Rook and CastleVM</a>
          <a :href="withBase('/download.html')">Build from source</a>
          <a :href="withBase('/changelog.html')">Changelog</a>
        </section>
      </div>
    </section>
  </main>
</template>
