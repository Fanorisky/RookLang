<script setup>
import { computed, ref } from 'vue'
import { withBase } from 'vitepress'
import RookShell from './RookShell.vue'
import { data as packages } from './packages.data.mjs'

const query = ref('')
const found = computed(() => {
  const words = query.value.toLowerCase().split(/\s+/).filter(Boolean)
  return packages.filter((item) => {
    const text = `${item.name} ${item.description} ${item.slug}`.toLowerCase()
    return words.every((word) => text.includes(word))
  })
})
const record = `{
  "name": "noise",
  "version": "1.0.0",
  "description": "Seeded 2D noise for terrain",
  "source": "github:you/rook-noise",
  "commit": "<40-character commit>",
  "integrity": "sha256:<hash from verify>"
}`
</script>

<template>
  <main>
    <section class="page-hero">
      <div class="wrap">
        <h1>Packages</h1>
        <p>Libraries you can add to a Rook project with one command. Each release is fixed to a Git commit and a content hash.</p>
        <div class="package-search">
          <label for="package-search">Search packages</label>
          <input id="package-search" v-model="query" type="search" placeholder="Name or description" autocomplete="off">
        </div>
      </div>
    </section>
    <section class="band">
      <div class="wrap">
        <p class="small" aria-live="polite">{{ found.length }} {{ found.length === 1 ? 'package' : 'packages' }}</p>
        <ul class="packages">
          <li v-for="item in found" :id="item.name" :key="item.name">
            <div>
              <h2>{{ item.name }} <span>{{ item.version }}</span></h2>
              <p>{{ item.description }}</p>
              <p class="small">
                <a :href="item.tree">{{ item.slug }} at {{ item.commit }}</a>
                <template v-if="item.older.length"><br>Older versions: {{ item.older.join(', ') }}</template>
                <template v-if="item.native"><br>Contains native code. Builds need <code>--trust-plugins</code>.</template>
              </p>
            </div>
            <RookShell :text="`rook add registry:${item.name}`" />
          </li>
        </ul>
        <p v-if="!found.length">No package matches this search.</p>
      </div>
    </section>
    <section class="band mist">
      <div class="wrap split">
        <div>
          <h2>Publish a package</h2>
          <ol class="steps">
            <li>Push your library to a public GitHub repository and tag the release.</li>
            <li>Run <code>rook package verify</code> in a clean checkout. It checks the library and prints its hash.</li>
            <li>Add a record like this one to the registry. GitHub guides you to a pull request, where automated checks install the package from your commit.</li>
          </ol>
          <div class="actions"><a class="btn" href="https://github.com/Fanorisky/RookLang/edit/main/registry/index.json">Add your package</a></div>
          <p class="small">Read the <a :href="withBase('/documentation/toolchain.html#publish-a-package')">publishing rules</a> first. The list is also available as <a :href="withBase('/registry/index.json')">JSON</a>.</p>
        </div>
        <RookShell title="registry/index.json" :text="record" />
      </div>
    </section>
  </main>
</template>
