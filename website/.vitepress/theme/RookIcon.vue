<script setup>
defineProps({
  name: { type: String, required: true }
})
</script>

<template>
  <svg class="icon" viewBox="0 0 32 32" aria-hidden="true">
    <g v-if="name === 'castlevm'" fill="none" stroke="currentColor" stroke-width="1.8">
      <rect x="5" y="7" width="22" height="18" rx="2" />
      <path d="M10 13h12M10 17h8M10 21h10" />
    </g>
    <g v-else-if="name === 'c11'" fill="none" stroke="currentColor" stroke-width="1.8">
      <path d="M12 8 6 16l6 8M20 8l6 8-6 8" />
    </g>
    <g v-else-if="name === 'linux'" fill="none" stroke="currentColor" stroke-width="1.8">
      <rect x="5" y="6" width="22" height="16" rx="1.5" />
      <path d="M9 11h6M9 15h10M12 26h8M16 22v4" />
    </g>
    <g v-else-if="name === 'macos'" fill="none" stroke="currentColor" stroke-width="1.8">
      <rect x="5" y="7" width="22" height="15" rx="1.5" />
      <path d="M11 25h10M16 22v3" />
    </g>
    <g v-else-if="name === 'windows'" fill="none" stroke="currentColor" stroke-width="1.8">
      <rect x="5" y="6" width="22" height="20" rx="1.5" />
      <path d="M5 11h22M16 11v15" />
    </g>
    <g v-else-if="name === 'web'" fill="none" stroke="currentColor" stroke-width="1.8">
      <circle cx="16" cy="16" r="10" />
      <path d="M6 16h20M16 6c3 3.2 3 16.8 0 20M16 6c-3 3.2-3 16.8 0 20" />
    </g>
    <g v-else-if="name === 'android' || name === 'ios' || name === 'phone'" fill="none" stroke="currentColor" stroke-width="1.8">
      <rect x="10" y="4" width="12" height="24" rx="2.5" />
      <path d="M14 7h4M15 25h2" />
    </g>
    <g v-else-if="name === 'plugin'" fill="none" stroke="currentColor" stroke-width="1.8">
      <path d="M12 6v5H7v4h5v5h4v-5h5v-4h-5V6z" />
      <path d="M20 18h6v8h-8v-4" />
    </g>
    <g v-else-if="name === 'castrel'" fill="none" stroke="currentColor" stroke-width="1.8">
      <path d="M6 22 16 6l10 16H6z" />
      <path d="M12 22v4h8v-4" />
    </g>
    <g v-else-if="name === 'book'" fill="none" stroke="currentColor" stroke-width="1.8">
      <path d="M7 6h8a3 3 0 0 1 3 3v17H10a3 3 0 0 0-3 3V6z" />
      <path d="M25 6h-8a3 3 0 0 0-3 3v17h8a3 3 0 0 1 3 3V6z" />
    </g>
    <g v-else-if="name === 'tools'" fill="none" stroke="currentColor" stroke-width="1.8">
      <path d="M8 20 20 8l4 4-12 12H8z" />
      <path d="M18 10l4 4" />
    </g>
    <g v-else-if="name === 'later'" fill="none" stroke="currentColor" stroke-width="1.8">
      <circle cx="16" cy="16" r="10" />
      <path d="M16 10v7l4 2" />
    </g>
    <g v-else fill="none" stroke="currentColor" stroke-width="1.8">
      <circle cx="16" cy="16" r="9" />
    </g>
  </svg>
</template>
