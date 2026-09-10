import { defineConfig } from 'vitepress'
import rookGrammar from './rook-grammar.mjs'
import rookTheme from './rook-theme.mjs'

const base = process.env.ROOK_SITE_BASE || '/RookLang/'
const siteUrl = 'https://fanorisky.github.io/RookLang/'

export default defineConfig({
  title: 'Rook',
  titleTemplate: ':title · Rook',
  description: 'A general-purpose language with static types',
  base,
  lang: 'en-US',
  appearance: false,
  markdown: {
    languages: [rookGrammar],
    theme: rookTheme,
    // Names the file of a block such as ```rook [src/main.rook]
    config(md) {
      const { fence } = md.renderer.rules
      const titles = { output: 'Output', expand: 'Output of rook expand' }
      md.renderer.rules.fence = (tokens, index, ...rest) => {
        const name = /\[(?:\w+:)?([\w./]+)\]/.exec(tokens[index].info)?.[1]
        return (name ? `<p class="code-file">${titles[name] || name}</p>` : '') + fence(tokens, index, ...rest)
      }
    }
  },
  scrollOffset: { selector: ['.manual-bar', '.site-header'], padding: 20 },
  cleanUrls: false,
  srcExclude: ['README.md'],
  head: [
    ['link', { rel: 'icon', type: 'image/svg+xml', href: base + 'rook.svg' }],
    ['meta', { name: 'theme-color', content: '#ffffff' }],
    ['style', {}, `
      @font-face { font-family: "Archivo"; src: url("${base}fonts/Archivo-Variable.woff2") format("woff2"); font-weight: 100 900; font-stretch: 62% 125%; font-style: normal; font-display: swap; }
      @font-face { font-family: "IBM Plex Sans"; src: url("${base}fonts/IBMPlexSans-Regular.woff2") format("woff2"); font-weight: 400; font-style: normal; font-display: swap; }
      @font-face { font-family: "IBM Plex Sans"; src: url("${base}fonts/IBMPlexSans-Medium.woff2") format("woff2"); font-weight: 500; font-style: normal; font-display: swap; }
      @font-face { font-family: "IBM Plex Sans"; src: url("${base}fonts/IBMPlexSans-SemiBold.woff2") format("woff2"); font-weight: 600; font-style: normal; font-display: swap; }
      @font-face { font-family: "IBM Plex Mono"; src: url("${base}fonts/IBMPlexMono-Regular.woff2") format("woff2"); font-weight: 400; font-style: normal; font-display: swap; }
    `]
  ],
  transformHead({ pageData, title, description }) {
    const pageTitle = pageData.frontmatter.title || title
    const pageDescription = pageData.frontmatter.description || description
    const path = pageData.relativePath.replace(/(^|\/)index\.md$/, '$1').replace(/\.md$/, '.html')
    const url = siteUrl + path
    return [
      ['meta', { name: 'description', content: pageDescription }],
      ['meta', { property: 'og:title', content: pageTitle }],
      ['meta', { property: 'og:description', content: pageDescription }],
      ['meta', { property: 'og:type', content: 'website' }],
      ['meta', { property: 'og:url', content: url }],
      ['meta', { property: 'og:image', content: siteUrl + 'media/social.png' }],
      ['meta', { name: 'twitter:card', content: 'summary_large_image' }],
      ['link', { rel: 'canonical', href: url }]
    ]
  }
})
