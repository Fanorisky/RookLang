<script setup>
import { ref } from 'vue'
import { withBase } from 'vitepress'
import Icon from './Icon.vue'
import { repository } from './site.mjs'

defineProps({ source: String, name: String })
const copied = ref(false)

async function copy() {
  try { await navigator.clipboard.writeText(location.origin + location.pathname) } catch { return }
  copied.value = true
  setTimeout(() => { copied.value = false }, 2000)
}
</script>

<template>
  <div class="page-actions">
    <p>This page</p>
    <a :href="`${repository}/edit/main/${source}`" target="_blank" rel="noreferrer"><Icon name="pencil" />Edit on GitHub</a>
    <a :href="withBase(`/generated/markdown/${name}.txt`)" target="_blank"><Icon name="file-text" />View as Markdown</a>
    <button type="button" @click="copy"><Icon :name="copied ? 'check' : 'link'" />{{ copied ? 'Copied' : 'Copy link' }}</button>
  </div>
</template>
