<script setup lang="ts">
import { computed, nextTick, onBeforeUnmount, ref, watch } from 'vue';
import { t } from '../i18n';
import { validRoleColor } from '../composables/roles';
import { hexFromHSV, hsvFromHex, recentColors, rememberColor } from './roleColors';

const props = defineProps<{ modelValue: string; disabled: boolean }>();
const emit = defineEmits<{ 'update:modelValue': [string]; preview: [string | undefined] }>();
const trigger = ref<HTMLButtonElement>();
const panel = ref<HTMLElement>();
const input = ref<HTMLInputElement>();
const open = ref(false);
const history = ref<string[]>([]);
const draft = ref('');
const hsv = ref({ h: 205, s: 0, v: 1 });
const normalized = computed(() => draft.value.replace(/^#?([a-f0-9]{6})$/i, '#$1').toLowerCase());
const valid = computed(() => validRoleColor(normalized.value));
const swatch = computed(() => /^#[a-f0-9]{6}$/i.test(props.modelValue) ? props.modelValue : '#ededed');
watch([open, normalized, valid], ([visible, value, allowed]) => {
  emit('preview', visible && allowed ? value : undefined);
}, { flush: 'sync' });
function pick(value: string) {
  draft.value = value;
  if (!value) hsv.value = hsvFromHex('#ededed', hsv.value.h);
  if (/^#[a-f0-9]{6}$/.test(normalized.value)) hsv.value = hsvFromHex(normalized.value, hsv.value.h);
}
function place() {
  if (!panel.value || !trigger.value) return;
  const { top, bottom, left } = trigger.value.getBoundingClientRect();
  const { offsetWidth: w, offsetHeight: h } = panel.value;
  panel.value.style.left = Math.max(8, Math.min(left, innerWidth - w - 8)) + 'px';
  panel.value.style.top = Math.max(8, bottom + h + 16 <= innerHeight ? bottom + 8 : top - h - 8) + 'px';
}
function outside(e: Event) {
  if (!panel.value?.contains(e.target as Node) && !trigger.value?.contains(e.target as Node)) close();
}
function close(focus = false) {
  open.value = false;
  document.removeEventListener('pointerdown', outside, true);
  document.removeEventListener('focusin', outside, true);
  window.removeEventListener('resize', place);
  window.removeEventListener('scroll', place, true);
  if (focus) trigger.value?.focus();
}
onBeforeUnmount(() => close());
async function toggle() {
  if (open.value) return close();
  history.value = recentColors();
  pick(props.modelValue);
  open.value = true;
  await nextTick();
  if (!panel.value) return;
  place();
  input.value?.focus({ preventScroll: true });
  document.addEventListener('pointerdown', outside, true);
  document.addEventListener('focusin', outside, true);
  window.addEventListener('resize', place);
  window.addEventListener('scroll', place, true);
}
function apply() {
  if (!valid.value) return;
  emit('update:modelValue', normalized.value);
  rememberColor(normalized.value);
  close(true);
}
const clamp = (n: number) => Math.min(1, Math.max(0, n));
function update() {
  const { h, s, v } = hsv.value;
  draft.value = hexFromHSV(h, s, v);
}
function drag(e: PointerEvent) {
  const target = e.currentTarget as HTMLElement;
  if (e.type === 'pointerdown' && e.button === 0) target.setPointerCapture(e.pointerId);
  if (!target.hasPointerCapture(e.pointerId)) return;
  const rect = target.getBoundingClientRect();
  hsv.value.s = clamp((e.clientX - rect.left) / rect.width);
  hsv.value.v = clamp(1 - (e.clientY - rect.top) / rect.height);
  update();
}
function move(e: KeyboardEvent) {
  const step = e.shiftKey ? 0.1 : 0.01;
  const c = hsv.value;
  if (e.key === 'ArrowLeft') c.s = clamp(c.s - step);
  else if (e.key === 'ArrowRight') c.s = clamp(c.s + step);
  else if (e.key === 'ArrowDown') c.v = clamp(c.v - step);
  else if (e.key === 'ArrowUp') c.v = clamp(c.v + step);
  else return;
  e.preventDefault();
  update();
}
</script>

<template>
  <button ref="trigger" type="button" class="role-color-picker" :disabled="disabled"
    :aria-label="t('RoleNicknameColor')" aria-haspopup="dialog" :aria-expanded="open" @click="toggle">
    <span :style="{ background: swatch }" />
  </button>
  <Teleport to="body">
    <div v-if="open" ref="panel" role="dialog" :aria-label="t('RoleNicknameColor')" class="role-picker-panel"
      @keydown.esc.stop.prevent="close(true)">
      <div tabindex="0" class="spectrum" :aria-label="t('RoleNicknameColor')" role="group"
        :style="{ backgroundColor: 'hsl(' + hsv.h + ' 100% 50%)' }"
        @pointerdown="drag" @pointermove="drag" @keydown="move">
        <i :style="{ left: hsv.s * 100 + '%', top: (1 - hsv.v) * 100 + '%' }" />
      </div>
      <input type="range" min="0" max="359" class="hue" :aria-label="t('RoleHue')"
        :value="hsv.h" @input="hsv.h = ($event.target as HTMLInputElement).valueAsNumber; update()" />
      <div class="recent">
        <button v-for="color in history" :key="color" type="button" :title="color" :aria-label="color"
          :style="{ background: color }" @click="pick(color)" />
        <button type="button" class="reset-color" :title="t('RoleDefaultColor')" :aria-label="t('RoleDefaultColor')"
          @click="pick('')">×</button>
      </div>
      <div class="hex">
        <input ref="input" :value="draft" maxlength="7" aria-label="HEX" :aria-invalid="!valid"
          placeholder="#RRGGBB"
          :title="valid ? undefined : t('RoleColorContrast')" autocomplete="off"
          @input="pick(($event.target as HTMLInputElement).value)" @keydown.enter.prevent="apply" />
        <button type="button" :disabled="!valid" @click="apply">{{ t('Apply') }}</button>
      </div>
    </div>
  </Teleport>
</template>

<style scoped>
.role-color-picker { width:38px; height:34px; min-height:0; display:grid; place-items:center; background:#202020; padding:0; border-radius:8px }
.role-color-picker span { width:24px; height:16px; border-radius:4px }
.role-picker-panel { position:fixed; z-index:400; width:244px; max-width:calc(100vw - 16px); max-height:calc(100dvh - 16px); overflow:auto; display:grid; grid-template-columns:minmax(0,1fr); gap:10px; padding:12px; background:#262626; border-radius:12px; box-shadow:0 12px 32px #0006 }
.spectrum { height:150px; position:relative; overflow:hidden; touch-action:none; cursor:crosshair; border-radius:5px; background-image:linear-gradient(transparent,black),linear-gradient(to right,white,transparent) }
.spectrum i { position:absolute; width:8px; height:8px; transform:translate(-50%,-50%); border-radius:50%; background:white; box-shadow:0 1px 4px #0008; pointer-events:none }
.hue { margin:4px 0; width:100%; min-height:0; height:8px; padding:0; appearance:none; cursor:pointer; border-radius:4px; background:linear-gradient(to right,red,#ff0,lime,cyan,blue,#f0f,red) }
.hue::-webkit-slider-thumb { appearance:none; width:6px; height:16px; border-radius:3px; background:white }
.hue::-moz-range-thumb { width:6px; height:16px; border:none; border-radius:3px; background:white }
.hex { display:flex; align-items:center; gap:8px; min-width:0 }
.hex input,.hex button { min-width:0; width:auto; min-height:0; height:34px; margin:0; padding:0 8px; border-radius:8px; background:#3b3b3b; font-size:12px }
.hex input { flex:1; background:#171717; font-size:13px }
.hex input[aria-invalid=true] {color:#efaaaa}
.recent {display:grid; grid-template-columns:repeat(11,minmax(0,1fr)); gap:4px; align-items:center}
.recent button {min-width:0; width:100%; aspect-ratio:1; height:auto; min-height:0; padding:0; border-radius:5px}
.recent .reset-color {background:#3b3b3b;color:#bcbcbc;font-size:16px;line-height:1;display:grid;place-items:center}
.role-picker-panel :is(input,button,.spectrum):is(:focus-visible,:hover),.role-color-picker:is(:focus-visible,:hover) {filter:brightness(1.18)}
</style>
