<script setup>
import { withBase } from 'vitepress'
import RookCode from './RookCode.vue'
import RookShell from './RookShell.vue'
import RookPlayer from './RookPlayer.vue'
import { sample } from './samples.mjs'

const tree = 'https://github.com/Fanorisky/CastrelEngine/tree/main/examples/'
const games = [
  { name: 'Neon Relay', image: 'relay-play', w: 384, h: 216, href: tree + 'relay', run: 'rook run examples/relay', text: 'A rhythm game. Switch lanes on the beat and collect twelve cells.', alt: 'A small ship on a neon road heading for a setting sun' },
  { name: 'Citadel', image: 'citadel', w: 384, h: 216, href: 'https://github.com/Fanorisky/CastrelEngine/blob/main/examples/citadel.rook', run: 'rook run examples/citadel.rook', text: 'A 3D castle drawn entirely by the software renderer, in a single file.', alt: 'A low-poly 3D castle on a floating island at dusk' },
  { name: 'Cloudstep Observatory', image: 'cloudstep', w: 880, h: 520, href: tree + 'gltf-gallery', run: 'rook run examples/gltf-gallery', text: 'A glTF scene of 153 nodes with PBR materials, lights, particles and bloom.', alt: 'A floating observatory with glowing crystals in front of a large moon' },
  { name: 'Castrel Workshop', image: 'workshop', w: 880, h: 520, href: tree + 'workshop', run: 'rook run examples/workshop', text: 'A particle editor with text fields, themes, and keyboard and gamepad control.', alt: 'A particle editor with sliders on the left and a glowing particle burst' }
]
const square = sample('square')
</script>

<template>
  <main>
    <section class="page-hero">
      <div class="wrap">
        <h1>Games made with Rook</h1>
        <p>Castrel Engine adds 2D and 3D graphics, sound, input, UI and saved data to Rook. These games come with it, and their source is open.</p>
      </div>
    </section>
    <section class="band night flush">
      <div class="wrap">
        <div class="lead">
          <h2>Moonkeep</h2>
          <p>Collect nine shards and reach the gate. Your best time is kept until you leave the page.</p>
        </div>
        <RookPlayer />
        <p class="after"><a :href="tree + 'moonkeep'">Read the source</a> or the <a :href="withBase('/play/moonkeep/licenses.txt')">licenses in this build</a></p>
      </div>
    </section>
    <section class="band">
      <div class="wrap">
        <h2>More to run on your computer</h2>
        <p class="sub">Clone Castrel Engine, build it, then run these from its folder.</p>
        <ul class="gallery">
          <li v-for="game in games" :key="game.name">
            <img :src="withBase('/media/' + game.image + '.webp')" :width="game.w" :height="game.h" :class="{ pixel: game.w < 400 }" :alt="game.alt" loading="lazy">
            <h3><a :href="game.href">{{ game.name }}</a></h3>
            <p>{{ game.text }}</p>
            <code>{{ game.run }}</code>
          </li>
        </ul>
      </div>
    </section>
    <section class="band mist">
      <div class="wrap split">
        <div>
          <h2>Start your own</h2>
          <p>The game template gives you a window, a moving square and a test. Run it with <code>--watch</code> and your edits appear without a restart.</p>
          <RookShell text="rook new demo --game
rook run demo --watch" />
          <p><a href="https://fanorisky.github.io/CastrelEngine/">Go to Castrel Engine</a></p>
        </div>
        <RookCode title="src/main.rook" :source="square.source" />
      </div>
    </section>
  </main>
</template>
