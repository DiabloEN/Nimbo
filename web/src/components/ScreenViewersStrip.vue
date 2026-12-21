<script setup lang="ts">
import { computed } from 'vue';
import { t } from '../i18n';

const props = defineProps<{
  viewers: { identity: string; name: string; avatar?: string }[];
}>();
const visible = computed(() => props.viewers.slice(0, 3));
const hidden = computed(() => props.viewers.slice(3));
const nameFor = (name: string) => name || t('WebScreenViewer');
</script>

<template>
  <div v-if="viewers.length" class="screen-viewers" :aria-label="t('WebScreenViewers')">
    <button
      v-for="viewer in visible"
      :key="viewer.identity"
      type="button"
      class="screen-viewer-avatar"
      :aria-label="nameFor(viewer.name)"
    >
      <img v-if="viewer.avatar" :src="viewer.avatar" alt="" />
      <span v-else>{{ nameFor(viewer.name).trim().slice(0, 2).toUpperCase() }}</span>
      <span class="viewer-names" aria-hidden="true">{{ nameFor(viewer.name) }}</span>
    </button>
    <button
      v-if="hidden.length"
      type="button"
      class="viewer-overflow"
      :aria-label="hidden.map((viewer) => nameFor(viewer.name)).join(', ')"
    >
      +{{ hidden.length }}
      <span class="viewer-names" aria-hidden="true">
        <span v-for="viewer in hidden" :key="viewer.identity">{{ nameFor(viewer.name) }}</span>
      </span>
    </button>
  </div>
</template>

<style scoped>
.screen-viewers {
  position: absolute;
  top: 10px;
  left: 10px;
  z-index: 4;
  display: flex;
  align-items: center;
  padding: 3px;
  background: #181818db;
  border-radius: 15px;
}
.screen-viewers button {
  position: relative;
  display: grid;
  place-items: center;
  flex: none;
  width: 24px;
  height: 24px;
  padding: 0;
  border: 0;
  border-radius: 50%;
  background: #424242;
  color: #eee;
  font-size: 10px;
  line-height: 1;
  cursor: pointer;
}
.screen-viewer-avatar + .screen-viewer-avatar {
  margin-left: -6px;
}
.screen-viewer-avatar img {
  width: 100%;
  height: 100%;
  border-radius: 50%;
  object-fit: cover;
}
.screen-viewers .viewer-overflow {
  margin-left: 4px;
  width: 36px;
  border-radius: 12px;
  background: #282828;
}
.screen-viewers button:hover,
.screen-viewers button:focus-visible {
  z-index: 2;
  background: #555;
  outline: 0;
}
.screen-viewers button:hover img,
.screen-viewers button:focus-visible img {
  filter: brightness(1.3);
}
.viewer-names {
  display: none;
  position: absolute;
  top: 28px;
  left: 0;
  z-index: 5;
  width: max-content;
  max-width: 128px;
  max-height: 120px;
  padding: 6px 8px;
  overflow-y: auto;
  border-radius: 7px;
  background: #282828;
  color: #eee;
  line-height: 1.4;
  overflow-wrap: anywhere;
  text-align: left;
  box-shadow: 0 3px 10px #0008;
}
.viewer-names > span { display: block; }
.screen-viewers button:hover .viewer-names,
.screen-viewers button:focus .viewer-names { display: block; }
@media (max-width: 700px) {
  .screen-viewers { top: 4px; left: 4px; }
}
</style>
