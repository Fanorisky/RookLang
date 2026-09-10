<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import { Content, onContentUpdated, useData, withBase } from 'vitepress'
import Icon from './Icon.vue'
import PageActions from './PageActions.vue'
import { groups, manuals } from './manuals.mjs'

const { page } = useData()
const path = computed(() => page.value.relativePath)
const outline = ref([])
const current = ref('')
const pagesOpen = ref(false)
const partsOpen = ref(false)
const far = ref(false)
const query = ref('')
const nav = ref(null)

const isActive = (item) => path.value === `documentation/${item.name}.md`
const position = computed(() => manuals.findIndex(isActive))
const previous = computed(() => manuals[position.value - 1])
const next = computed(() => manuals[position.value + 1])
const shown = computed(() => {
  const words = query.value.toLowerCase().split(/\s+/).filter(Boolean)
  return groups.map((group) => ({ ...group, pages: group.pages.filter((item) => words.every((word) => `${group.title} ${item.title}`.toLowerCase().includes(word))) }))
    .filter((group) => group.pages.length)
})

function readOutline() {
  outline.value = [...document.querySelectorAll(path.value === 'documentation/library.md' ? '.doc-body h3[id]' : '.doc-body h2[id]')].map((heading) => ({
    id: heading.id,
    text: [...heading.childNodes].filter((node) => !node.classList?.contains('header-anchor')).map((node) => node.textContent).join('').trim()
  }))
  follow()
}

// Marks the last section that starts above the reader.
function follow() {
  far.value = scrollY > innerHeight
  const line = parseFloat(getComputedStyle(document.documentElement).scrollPaddingTop) + 8
  let found = ''
  for (const { id } of outline.value) {
    const heading = document.getElementById(id)
    if (heading && heading.getBoundingClientRect().top <= line) found = id
  }
  if (outline.value.length && innerHeight + scrollY >= document.documentElement.scrollHeight - 2 && scrollY > 0) found = outline.value.at(-1).id
  current.value = found
}
watch(current, async () => {
  await nextTick()
  const link = document.querySelector('.outline a.active')
  const box = link?.closest('.outline')
  if (!box) return
  if (link.offsetTop < box.scrollTop) box.scrollTop = link.offsetTop - 40
  else if (link.offsetTop + link.offsetHeight > box.scrollTop + box.clientHeight) box.scrollTop = link.offsetTop + link.offsetHeight - box.clientHeight + 40
})
watch(path, () => {
  pagesOpen.value = partsOpen.value = false
  query.value = ''
})

function key(event) {
  if (event.key === 'Escape') pagesOpen.value = partsOpen.value = false
}
function outside(event) {
  if (partsOpen.value && !event.target.closest('.manual-bar')) partsOpen.value = false
}
const up = () => scrollTo({ top: 0, behavior: matchMedia('(prefers-reduced-motion: reduce)').matches ? 'auto' : 'smooth' })

onContentUpdated(readOutline)
onMounted(() => {
  readOutline()
  document.documentElement.classList.add('manual')
  nav.value.querySelector('a.active')?.scrollIntoView({ block: 'nearest' })
  addEventListener('scroll', follow, { passive: true })
  addEventListener('resize', follow)
  addEventListener('keydown', key)
  addEventListener('pointerdown', outside)
})
onBeforeUnmount(() => {
  document.documentElement.classList.remove('manual')
  removeEventListener('scroll', follow)
  removeEventListener('resize', follow)
  removeEventListener('keydown', key)
  removeEventListener('pointerdown', outside)
})
</script>

<template>
  <div>
    <div class="manual-bar">
      <button type="button" class="manual-pages" :aria-expanded="pagesOpen" @click="pagesOpen = true; partsOpen = false"><Icon name="menu" />Pages</button>
      <button v-if="outline.length > 1" type="button" class="manual-parts" :aria-expanded="partsOpen" @click="partsOpen = !partsOpen">On this page<Icon name="chevron-down" /></button>
      <nav v-if="partsOpen" aria-label="On this page">
        <a v-for="item in outline" :key="item.id" :href="'#' + item.id" :class="{ active: item.id === current }" @click="partsOpen = false">{{ item.text }}</a>
      </nav>
    </div>
    <div v-if="pagesOpen" class="manual-shade" @click="pagesOpen = false"></div>
    <div class="manual-shell">
      <aside ref="nav" class="manual-nav" :class="{ open: pagesOpen }" aria-label="Pages">
        <div class="manual-nav-head"><strong>Pages</strong><button type="button" aria-label="Close the list of pages" @click="pagesOpen = false"><Icon name="x" /></button></div>
        <label class="manual-filter"><Icon name="search" /><input v-model="query" type="search" placeholder="Filter pages" aria-label="Filter pages"></label>
        <section v-for="group in shown" :key="group.title">
          <p>{{ group.title }}</p>
          <a v-for="item in group.pages" :key="item.href" :href="withBase(item.href)" :class="{ active: isActive(item) }" :aria-current="isActive(item) ? 'page' : undefined">{{ item.title }}</a>
        </section>
        <p v-if="!shown.length" class="manual-none" role="status">No page has this name. Press / to search the text of all pages.</p>
      </aside>
      <div class="manual-main">
        <article class="doc-body">
          <Content />
        </article>
        <PageActions :source="manuals[position]?.source" :name="manuals[position]?.name" />
        <nav v-if="previous || next" class="pager" aria-label="Manual pages">
          <a v-if="previous" :href="withBase(previous.href)"><small>Previous page</small>{{ previous.title }}</a>
          <span v-else></span>
          <a v-if="next" :href="withBase(next.href)"><small>Next page</small>{{ next.title }}</a>
        </nav>
      </div>
      <div class="outline">
        <nav v-if="outline.length > 1" aria-label="On this page">
          <p>On this page</p>
          <a v-for="item in outline" :key="item.id" :href="'#' + item.id" :class="{ active: item.id === current }">{{ item.text }}</a>
        </nav>
        <PageActions :source="manuals[position]?.source" :name="manuals[position]?.name" />
      </div>
    </div>
    <button v-if="far" type="button" class="back-to-top" aria-label="Back to top" @click="up"><Icon name="arrow-up" /></button>
  </div>
</template>
