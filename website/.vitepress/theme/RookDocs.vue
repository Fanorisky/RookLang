<script setup>
import { withBase } from 'vitepress'

const groups = [
  { title: 'Learn the language', pages: [
    ['/tour.html', 'Language tour', 'Short programs with their output'],
    ['/playground.html', 'Playground', 'Edit and run Rook in your browser'],
    ['/documentation/language.html', 'Language guide', 'Types, functions, control flow, classes and imports'],
    ['/documentation/advanced.html', 'Advanced features', 'Matching, generics, traits, coroutines, async and macros']
  ] },
  { title: 'Use the libraries', pages: [
    ['/documentation/collections.html', 'Collections', 'Arrays, maps, queues, Option and Result'],
    ['/documentation/application.html', 'Application libraries', 'JSON, files, processes and HTTP']
  ] },
  { title: 'Build projects', pages: [
    ['/documentation/toolchain.html', 'Projects and tools', 'Packages, tests, debugging, native builds and editors'],
    ['/targets.html', 'Targets', 'Where Rook programs run and how each target was tested'],
    ['/documentation/sdk.html', 'SDK contents', 'What the SDK archive contains']
  ] },
  { title: 'Work with C and C++', pages: [
    ['/documentation/plugins.html', 'Native plugins', 'Typed Rook bindings for native code'],
    ['/documentation/embedding.html', 'Embedding', 'Host the compiler or CastleVM in your application']
  ] }
]
</script>

<template>
  <main>
    <section class="page-hero">
      <div class="wrap">
        <h1>Documentation</h1>
        <p>New to Rook? Take the <a :href="withBase('/tour.html')">language tour</a>, then read the guides in order.</p>
      </div>
    </section>
    <section class="band">
      <div class="wrap docs">
        <section v-for="group in groups" :key="group.title">
          <h2>{{ group.title }}</h2>
          <ul>
            <li v-for="[href, name, text] in group.pages" :key="href">
              <a :href="withBase(href)">{{ name }}</a>
              <span>{{ text }}</span>
            </li>
          </ul>
        </section>
      </div>
    </section>
  </main>
</template>
