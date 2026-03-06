<script setup>
import { computed } from 'vue'
import { highlightRook } from './highlight.mjs'
import { copyText } from './copy.mjs'

const props = defineProps({
  title: { type: String, required: true },
  source: { type: String, required: true },
  command: { type: String, default: '' },
  output: { type: String, default: '' },
  error: { type: Boolean, default: false },
  mark: { type: String, default: '' }
})
const lines = computed(() => props.source.split('\n').map((line) => ({
  html: highlightRook(line) || ' ',
  marked: props.mark !== '' && line.includes(props.mark)
})))
</script>

<template>
  <figure class="code">
    <figcaption>
      <span>{{ title }}</span>
      <button type="button" @click="copyText($event, source)">Copy</button>
    </figcaption>
    <pre tabindex="0"><code><span v-for="(line, n) in lines" :key="n" class="line" :class="{ marked: line.marked }" v-html="line.html"></span></code></pre>
    <div v-if="command" class="run" :class="{ error }">
      <p><span aria-hidden="true">$ </span>{{ command }}</p>
      <pre v-if="output" tabindex="0">{{ output }}</pre>
    </div>
  </figure>
</template>
