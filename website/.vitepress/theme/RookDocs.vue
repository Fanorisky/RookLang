<script setup>
import { withBase } from 'vitepress'
import { groups } from './manuals.mjs'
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
            <li v-for="{ href, title, text } in group.pages" :key="href">
              <a :href="withBase(href)">{{ title }}</a>
              <span>{{ text }}</span>
            </li>
          </ul>
        </section>
      </div>
    </section>
  </main>
</template>
