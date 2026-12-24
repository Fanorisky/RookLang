<script setup>
import { nextTick, onMounted, ref } from 'vue'
import { withBase } from 'vitepress'

const playing = ref(false)
const canExpand = ref(false)
const frame = ref(null)

onMounted(() => { canExpand.value = !!document.fullscreenEnabled })

async function play() {
  playing.value = true
  await nextTick()
  frame.value.focus()
}

async function expand() {
  try {
    await frame.value.requestFullscreen()
    await screen.orientation.lock('landscape')
  } catch {}
  frame.value.focus()
}
</script>

<template>
  <div class="player">
    <div class="player-screen">
      <iframe
        v-if="playing"
        ref="frame"
        :src="withBase('/play/moonkeep/index.html')"
        title="Moonkeep, a platform game written in Rook"
        allow="fullscreen; autoplay; gamepad"
        allowfullscreen
      ></iframe>
      <button v-else type="button" class="player-start" @click="play">
        <img :src="withBase('/media/moonkeep.webp')" width="384" height="216" alt="Moonkeep title screen: a small knight below a moonlit castle">
        <span class="btn">Play Moonkeep</span>
      </button>
    </div>
    <div class="player-bar">
      <p><b>Keyboard</b> Left, Right, Space to jump</p>
      <p><b>Phone</b> on-screen stick and jump button</p>
      <button v-if="playing && canExpand" type="button" @click="expand">Full screen</button>
      <p v-else-if="!playing">Loads about 6 MB</p>
    </div>
  </div>
</template>
