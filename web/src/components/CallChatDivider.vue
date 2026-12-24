<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref, watch } from 'vue';
import { t } from '../i18n';

// Chat has an 8 px outer margin. The stage has 8 px on both sides, including
// the existing gutter where the divider lives. Store only the user's choice.
const storageKey = 'nimbo-call-chat-width';
const minChat = 280;
const minStage = 360;
const margin = 8;
const emit = defineEmits<{ layout: [track: number | null] }>();
const divider = ref<HTMLElement>();
const available = ref(0);
const viewport = ref(window.innerWidth);
const maximum = computed(() => Math.floor(available.value) - minStage - 3 * margin);
const stacked = computed(() => viewport.value <= 690 || maximum.value < minChat);
const preferred = ref<number>();
const width = computed(() => {
  const initial = Math.min(410, Math.max(304, viewport.value * 0.24)) - margin;
  return Math.max(minChat, Math.min(maximum.value, preferred.value ?? initial));
});
const dragging = ref(false);
let drag: { id: number; startX: number; width: number; previous?: number } | undefined;
let observer: ResizeObserver;

function store(value?: number) {
  preferred.value = value;
  try {
    if (value === undefined) localStorage.removeItem(storageKey);
    else localStorage.setItem(storageKey, String(value));
  } catch {
    // Keep resizing usable when local storage is unavailable.
  }
}
function start(event: PointerEvent) {
  if (!event.isPrimary || event.button !== 0 || drag || stacked.value) return;
  const handle = divider.value!;
  handle.setPointerCapture(event.pointerId);
  handle.focus({ preventScroll: true });
  drag = { id: event.pointerId, startX: event.clientX, width: width.value, previous: preferred.value };
  dragging.value = true;
}
function move(event: PointerEvent) {
  if (!drag || event.pointerId !== drag.id || stacked.value) return;
  const next = Math.round(drag.width + drag.startX - event.clientX);
  preferred.value = Math.max(minChat, Math.min(maximum.value, next));
}
function finish(event: PointerEvent) {
  if (event.pointerId !== drag?.id) return;
  if (event.clientX !== drag.startX) move(event);
  const changed = width.value !== drag.width;
  const previous = drag.previous;
  drag = undefined;
  dragging.value = false;
  if (changed) store(width.value);
  else preferred.value = previous;
}
function cancel() {
  if (!drag) return;
  preferred.value = drag.previous;
  drag = undefined;
  dragging.value = false;
}
function keyboard(event: KeyboardEvent) {
  if (drag || stacked.value) return;
  const step = event.shiftKey ? 40 : 8;
  const keys: Record<string, number> = {
    ArrowLeft: width.value + step,
    ArrowRight: width.value - step,
    Home: minChat,
    End: maximum.value,
  };
  if (event.key === 'Enter') store();
  else if (Object.hasOwn(keys, event.key)) {
    store(Math.round(Math.max(minChat, Math.min(maximum.value, keys[event.key]!))));
  } else return;
  event.preventDefault();
  event.stopPropagation();
}
function measure() {
  viewport.value = window.innerWidth;
  available.value = divider.value!.parentElement!.getBoundingClientRect().width;
}
watch([stacked, width], () => {
  if (stacked.value) cancel();
  emit('layout', stacked.value ? null : width.value + margin);
});
onMounted(() => {
  try {
    const saved = Number(localStorage.getItem(storageKey));
    if (Number.isFinite(saved) && saved >= minChat) preferred.value = saved;
  } catch {
    // Fall back to the standard responsive width.
  }
  measure();
  observer = new ResizeObserver(measure);
  observer.observe(divider.value!.parentElement!);
  window.addEventListener('resize', measure);
  window.addEventListener('blur', cancel);
  emit('layout', stacked.value ? null : width.value + margin);
});
onBeforeUnmount(() => {
  observer.disconnect();
  window.removeEventListener('resize', measure);
  window.removeEventListener('blur', cancel);
});
</script>

<template>
  <div
    ref="divider"
    v-show="!stacked"
    class="call-chat-divider"
    :class="{ dragging }"
    role="separator"
    tabindex="0"
    aria-orientation="vertical"
    aria-controls="room-conversation"
    :aria-label="t('CallChatWidth')"
    :title="t('CallChatResizeHint')"
    :aria-valuemin="minChat"
    :aria-valuemax="Math.max(minChat, maximum)"
    :aria-valuenow="Math.round(width)"
    @pointerdown="start"
    @pointermove="move"
    @pointerup="finish"
    @lostpointercapture="cancel"
    @pointercancel="cancel"
    @dblclick="store()"
    @keydown="keyboard"
  />
</template>

<style scoped>
.call-chat-divider {
  grid-area: 1 / 1 / -1 / 2;
  justify-self: end;
  align-self: stretch;
  display: grid;
  place-items: center;
  z-index: 3;
  width: 8px;
  cursor: col-resize;
  touch-action: none;
  user-select: none;
  outline: none;
}
.call-chat-divider::before {
  content: '';
  width: 3px;
  height: min(52px, 35%);
  background: #525252;
  border-radius: 3px;
  transition: background 120ms;
}
.call-chat-divider:is(:hover, :focus-visible, .dragging)::before {
  background: #aaa;
}
</style>
