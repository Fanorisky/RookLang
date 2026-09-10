<script setup>
import icons from '../generated/icons.json'

defineProps({ name: { type: String, required: true } })
</script>

<template><svg class="icon" viewBox="0 0 24 24" aria-hidden="true" v-html="icons[name]"></svg></template>
