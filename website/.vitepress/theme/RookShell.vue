<script setup>
import { copyText } from './copy.mjs'

defineProps({
  title: { type: String, default: 'Terminal' },
  text: { type: String, required: true }
})
</script>

<template>
  <figure class="code">
    <figcaption>
      <span>{{ title }}</span>
      <button type="button" @click="copyText($event, text)">Copy</button>
    </figcaption>
    <pre tabindex="0"><code>{{ text }}</code></pre>
  </figure>
</template>
