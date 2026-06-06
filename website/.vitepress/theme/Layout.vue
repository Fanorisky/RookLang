<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import { Content, onContentUpdated, useData, withBase } from 'vitepress'
import RookHome from './RookHome.vue'
import RookDownload from './RookDownload.vue'
import RookDocs from './RookDocs.vue'
import RookTargets from './RookTargets.vue'
import RookTour from './RookTour.vue'
import RookPlayground from './RookPlayground.vue'
import RookPackages from './RookPackages.vue'
import { release } from './release.mjs'

const { page } = useData()
const menuOpen = ref(false)
const manualOpen = ref(false)
const searchOpen = ref(false)
const query = ref('')
const index = ref([])
const searchInput = ref(null)
const outline = ref([])

const nav = [
  { text: 'Playground', href: '/playground.html' },
  { text: 'Tour', href: '/tour.html' },
  { text: 'Docs', href: '/documentation/' },
  { text: 'Packages', href: '/packages.html' },
  { text: 'Download', href: '/download.html' }
]

const footer = [
  { title: 'Learn', links: [
    ['Playground', '/playground.html'],
    ['Language tour', '/tour.html'],
    ['Language guide', '/documentation/language.html'],
    ['Projects and tools', '/documentation/toolchain.html'],
    ['Native plugins', '/documentation/plugins.html']
  ] },
  { title: 'Use', links: [
    ['Download', '/download.html'],
    ['Packages', '/packages.html'],
    ['Targets', '/targets.html'],
    ['Changelog', '/changelog.html']
  ] },
  { title: 'Project', links: [
    ['GitHub', 'https://github.com/Fanorisky/RookLang'],
    ['Castrel Engine', 'https://fanorisky.github.io/CastrelEngine/'],
    ['CastleVM', 'https://github.com/Fanorisky/CastleVM'],
    ['Report a bug', 'https://github.com/Fanorisky/RookLang/issues']
  ] }
]

const manuals = [
  { text: 'Introduction', href: '/documentation/' },
  { text: 'Language guide', href: '/documentation/language.html' },
  { text: 'Collections', href: '/documentation/collections.html' },
  { text: 'Advanced features', href: '/documentation/advanced.html' },
  { text: 'Application libraries', href: '/documentation/application.html' },
  { text: 'Projects and tools', href: '/documentation/toolchain.html' },
  { text: 'Native plugins', href: '/documentation/plugins.html' },
  { text: 'SDK contents', href: '/documentation/sdk.html' },
  { text: 'Embedding', href: '/documentation/embedding.html' }
]

const path = computed(() => page.value.relativePath)
const isTour = computed(() => path.value === 'tour.md')
const isPlayground = computed(() => path.value === 'playground.md')
const isPackages = computed(() => path.value === 'packages.md')
const isHome = computed(() => path.value === 'index.md')
const isDownload = computed(() => path.value === 'download.md')
const isTargets = computed(() => path.value === 'targets.md')
const isDocsHome = computed(() => path.value === 'documentation/index.md')
const isManual = computed(() => path.value.startsWith('documentation/') && !isDocsHome.value)
const isChangelog = computed(() => path.value === 'changelog.md')
const isMissing = computed(() => page.value.isNotFound || path.value === '404.md')

const manualIndex = computed(() => manuals.findIndex((item) => manualActive(item)))
const previousManual = computed(() => manualIndex.value > 0 ? manuals[manualIndex.value - 1] : null)
const nextManual = computed(() => manualIndex.value >= 0 && manualIndex.value < manuals.length - 1 ? manuals[manualIndex.value + 1] : null)

const results = computed(() => {
  const q = query.value.trim().toLowerCase()
  if (q.length < 2) return []
  return index.value
    .filter((item) => item.haystack.includes(q) || item.title.toLowerCase().includes(q))
    .sort((a, b) => b.title.toLowerCase().includes(q) - a.title.toLowerCase().includes(q))
    .slice(0, 8)
})

watch(path, async () => {
  menuOpen.value = false
  manualOpen.value = false
  searchOpen.value = false
  query.value = ''
  await nextTick()
})

async function toggleSearch() {
  searchOpen.value = !searchOpen.value
  menuOpen.value = false
  await nextTick()
  searchInput.value?.focus()
}

function shortcut(event) {
  if (event.key === 'Escape') {
    searchOpen.value = false
    menuOpen.value = false
  } else if (event.key === '/' && !searchOpen.value && !event.target.closest?.('input, textarea, select')) {
    event.preventDefault()
    toggleSearch()
  }
}

function readOutline() {
  outline.value = isManual.value
    ? [...document.querySelectorAll('.doc-body h2[id]')].map((heading) => ({
        id: heading.id,
        text: [...heading.childNodes].filter((node) => !node.classList?.contains('header-anchor')).map((node) => node.textContent).join('').trim()
      }))
    : []
}

onContentUpdated(readOutline)
onBeforeUnmount(() => removeEventListener('keydown', shortcut))

onMounted(async () => {
  addEventListener('keydown', shortcut)
  readOutline()
  try {
    const response = await fetch(withBase('/generated/search-index.json'))
    if (response.ok) index.value = await response.json()
  } catch {
    index.value = []
  }
})

function href(item) {
  return withBase(item.href)
}

function isActive(item) {
  if (item.href === '/documentation/') return path.value.startsWith('documentation/')
  return path.value === item.href.replace(/^\//, '').replace(/\.html$/, '.md')
}

function manualActive(item) {
  if (item.href === '/documentation/') return isDocsHome.value
  return path.value === 'documentation/' + item.href.split('/').pop().replace('.html', '.md')
}
</script>

<template>
  <div class="site">
    <a class="skip" href="#content">Skip to content</a>
    <header class="site-header">
      <div class="wrap header-row">
        <a class="brand" :href="withBase('/')">
          <img :src="withBase('/rook.svg')" width="40" height="40" alt="">
          <span>Rook</span>
        </a>
        <nav class="site-nav" :class="{ open: menuOpen }" aria-label="Main">
          <a
            v-for="item in nav"
            :key="item.text"
            :href="href(item)"
            :class="{ active: isActive(item) }"
          >{{ item.text }}</a>
          <a href="https://github.com/Fanorisky/RookLang">GitHub</a>
        </nav>
        <div class="header-tools">
          <button class="search-button" type="button" :aria-expanded="searchOpen" @click="toggleSearch">Search</button>
          <button class="menu-button" type="button" :aria-expanded="menuOpen" aria-label="Menu" @click="menuOpen = !menuOpen; searchOpen = false">
            <span></span><span></span><span></span>
          </button>
        </div>
      </div>
      <div v-if="searchOpen" class="search-panel">
        <div class="wrap">
          <label class="search-label" for="rook-search">Search the documentation</label>
          <input id="rook-search" ref="searchInput" v-model="query" type="search" placeholder="Language, plugins, targets" autocomplete="off">
          <ul v-if="results.length" class="search-results">
            <li v-for="item in results" :key="item.url">
              <a :href="withBase(item.url)">
                <strong>{{ item.title }}</strong>
                <span>{{ item.summary }}</span>
              </a>
            </li>
          </ul>
          <p v-else-if="query.trim().length >= 2" class="search-empty">No matching pages.</p>
        </div>
      </div>
    </header>

    <div id="content">
      <RookHome v-if="isHome && !isMissing" />
      <RookTour v-else-if="isTour && !isMissing" />
      <RookPlayground v-else-if="isPlayground && !isMissing" />
      <RookPackages v-else-if="isPackages && !isMissing" />
      <RookDownload v-else-if="isDownload && !isMissing" />
      <RookTargets v-else-if="isTargets && !isMissing" />
      <RookDocs v-else-if="isDocsHome && !isMissing" />

      <div v-else-if="isManual && !isMissing" class="manual-shell">
        <aside class="manual-nav" :class="{ open: manualOpen }">
          <button class="manual-toggle" type="button" :aria-expanded="manualOpen" @click="manualOpen = !manualOpen">All guides</button>
          <p>Guides</p>
          <a
            v-for="item in manuals"
            :key="item.href"
            :href="withBase(item.href)"
            :class="{ active: manualActive(item) }"
          >{{ item.text }}</a>
          <a :href="withBase('/targets.html')">Targets</a>
        </aside>
        <div class="manual-main">
          <article class="doc-body">
            <Content />
          </article>
          <nav v-if="previousManual || nextManual" class="pager" aria-label="Manual pages">
            <a v-if="previousManual" :href="withBase(previousManual.href)">{{ previousManual.text }}</a>
            <span v-else></span>
            <a v-if="nextManual" :href="withBase(nextManual.href)">{{ nextManual.text }}</a>
          </nav>
        </div>
        <nav v-if="outline.length > 1" class="outline" aria-label="On this page">
          <p>On this page</p>
          <a v-for="item in outline" :key="item.id" :href="'#' + item.id">{{ item.text }}</a>
        </nav>
      </div>

      <template v-else-if="isChangelog && !isMissing">
        <section class="page-hero">
          <div class="wrap">
            <h1>Changelog</h1>
            <p>Release notes for Rook and the native plugin SDK.</p>
          </div>
        </section>
        <article class="doc-body plain-doc changelog">
          <Content />
        </article>
      </template>

      <article v-else-if="!isMissing" class="doc-body plain-doc">
        <Content />
      </article>

      <section v-else class="missing">
        <div class="wrap">
          <h1>Page not found</h1>
          <p><a :href="withBase('/')">Return to the Rook homepage</a></p>
        </div>
      </section>
    </div>

    <footer class="site-footer">
      <div class="wrap footer-grid">
        <div>
          <a class="brand" :href="withBase('/')"><img :src="withBase('/rook-light.svg')" width="32" height="32" alt=""><span>Rook</span></a>
          <p>{{ release.label }}<br>MIT License</p>
        </div>
        <nav v-for="group in footer" :key="group.title" :aria-label="group.title">
          <p>{{ group.title }}</p>
          <a v-for="[text, url] in group.links" :key="text" :href="url.startsWith('/') ? withBase(url) : url">{{ text }}</a>
        </nav>
      </div>
    </footer>
  </div>
</template>
