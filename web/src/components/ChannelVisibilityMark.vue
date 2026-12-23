<script setup lang="ts">
import { t } from '../i18n';
</script>
<template>
  <span
    class="channel-visibility-mark"
    role="img"
    :aria-label="t('RestrictedChannel')"
    :title="t('RestrictedChannel')"
  >
    <svg width="11" height="11" viewBox="0 0 16 16" fill="none" aria-hidden="true">
      <path
        d="M2 2l12 12M2 6a11 11 0 0 0-1 2s2 4 7 4c1 0 2-.2 3-.7M5 4.7A9 9 0 0 1 8 4c5 0 7 4 7 4s-.6 1.2-1.8 2.2M7 7a1.7 1.7 0 0 0 2 2"
        stroke="currentColor"
        stroke-width="1.4"
        stroke-linecap="round"
        stroke-linejoin="round"
      />
    </svg>
  </span>
</template>
<style scoped>
.channel-visibility-mark {
  position: absolute;
  right: -5px;
  bottom: -4px;
  width: 13px;
  height: 13px;
  display: grid;
  place-items: center;
  background: var(--channel-mark-background, var(--sidebar));
  color: #ccc;
  border-radius: 4px;
}
</style>
