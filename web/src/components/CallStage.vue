<script setup lang="ts">
import { t } from '../i18n';
import { computed, ref, watch, nextTick, onMounted, onBeforeUnmount } from 'vue';
import { useMiniPlayer } from '../composables/useMiniPlayer';
import AppIcon from './AppIcon.vue';
import ScreenAudioButton from './ScreenAudioButton.vue';
import ScreenViewersStrip from './ScreenViewersStrip.vue';
import type { VideoTile } from '../composables/useCall';
import { screenSourceLabel } from '../composables/screenSource';
import { CALL_GALLERY_GAP, fillParticipantGallery, fitGallery } from './callGallery';

type Person = {
  identity: string;
  name: string;
  local: boolean;
  ownProfile?: boolean;
  speaking: boolean;
  mic: boolean;
  avatar?: string;
  reconnecting?: boolean;
  canModerateMedia?: boolean;
};
const emit = defineEmits<{
  leave: [];
  'toggle-screen-audio': [];
  'toggle-screen-playback': [string];
  'person-menu': [Person, MouseEvent?];
  'moderate-media': [Person, string];
}>();
const props = defineProps<{
  people: Person[];
  tiles: VideoTile[];
  visible: boolean;
  followRemoteScreen?: boolean;
  moderationBusy?: boolean;
  mutedScreens?: Set<string>;
  audibleScreens?: Set<string>;
  screenAudio?: boolean;
  screenAudioAvailable?: boolean;
  screenAudioBusy?: boolean;
  screenViewers?: { identity: string; name: string }[];
  bindVideoHost: (id: string, host: HTMLElement | null) => void;
  refreshVideoLayout: () => void;
}>();
const floating = ref<HTMLElement | null>(null),
  enlargedHost = ref<HTMLElement | null>(null),
  expandedId = ref(''),
  minimized = ref(false);
const mini = useMiniPlayer(minimized);
const hosts = new Map<string, HTMLElement>();
const expanded = computed(() => props.tiles.find((t) => t.id === expandedId.value));
const cameraFor = (id: string) =>
  props.tiles.find((t) => t.participantId === id && t.source === 'camera');
const camerasFor = (id: string) =>
  props.tiles.filter((t) => t.participantId === id && t.source === 'camera').slice(0, 1);
const screensFor = (id: string) =>
  props.tiles.filter((t) => t.participantId === id && t.source === 'screen');
const screenEntries = computed(() =>
  props.people.flatMap((person) => screensFor(person.identity).map((tile) => ({ person, tile }))),
);

const stage = ref<HTMLElement | null>(null);
const personGallery = ref<HTMLElement | null>(null);
const screenGallery = ref<HTMLElement | null>(null);
const stageSize = ref({ width: 0, height: 0 });
const personSize = ref({ width: 0, height: 0 });
const screenSize = ref({ width: 0, height: 0 });
const stacked = computed(
  () => stageSize.value.width < 700 || stageSize.value.width < stageSize.value.height * (16 / 9),
);
const personLayout = computed(() => {
  const layout = screenEntries.value.length ? fitGallery : fillParticipantGallery;
  return layout(personSize.value.width, personSize.value.height, props.people.length);
});
const personScale = computed(() =>
  Math.min(personLayout.value.tile, (personLayout.value.tileHeight * 16) / 9),
);
const extendedPersonVideo = computed(() => {
  const { tile, tileHeight } = personLayout.value;
  return !screenEntries.value.length &&
    (tileHeight > tile + 1 / 16 || tile > (tileHeight * 16) / 9 + 1 / 16);
});
const screenLayout = computed(() => {
  const { width, height } = screenSize.value;
  const count = screenEntries.value.length;
  const fitted = fitGallery(width, height, count);
  if (count === 1) return { ...fitted, tile: width, line: width, tileHeight: height };
  // If many people share simultaneously, keep screen controls readable in a scrollable gallery.
  const minimum = Math.min(200, width, (height * 16) / 9);
  if (!count || fitted.tile >= minimum || minimum <= 0) return fitted;
  const tile = Math.floor(minimum * 16) / 16;
  const columns = Math.min(
    count,
    Math.max(1, Math.floor((width + fitted.gap) / (tile + fitted.gap))),
  );
  return {
    ...fitted,
    tile,
    tileHeight: (tile * 9) / 16,
    columns,
    rows: Math.ceil(count / columns),
    line: columns * tile + (columns - 1) * fitted.gap,
  };
});
function galleryStyle(layout: ReturnType<typeof fitGallery>, scale = layout.tile) {
  return {
    '--gallery-height': layout.tileHeight + 'px',
    '--gallery-line': `${layout.line}px`,
    '--gallery-tile': `${layout.tile}px`,
    '--gallery-scale': `${scale}px`,
    '--gallery-gap': `${layout.gap}px`,
  };
}
let stageObserver: ResizeObserver | undefined;
onMounted(() => {
  stageObserver = new ResizeObserver((entries) => {
    for (const { target, contentRect } of entries) {
      const size = { width: contentRect.width, height: contentRect.height };
      if (target === stage.value) stageSize.value = size;
      else if (target === personGallery.value) personSize.value = size;
      else if (target === screenGallery.value) screenSize.value = size;
    }
  });
  for (const element of [stage.value, personGallery.value, screenGallery.value]) {
    if (element) stageObserver.observe(element);
  }
});
watch([personLayout, screenLayout], () => void nextTick(props.refreshVideoLayout));
const viewers = computed(() =>
  (props.screenViewers || []).map((viewer) => {
    const person = props.people.find((entry) => entry.identity === viewer.identity);
    return { ...viewer, name: person?.name || viewer.name, avatar: person?.avatar };
  }),
);
function initials(name: string) {
  return name.trim().slice(0, 2).toUpperCase();
}
function host(id: string, element: unknown) {
  const node = element as HTMLElement | null;
  if (node) hosts.set(id, node);
  else hosts.delete(id);
  if (expandedId.value !== id) props.bindVideoHost(id, node);
}
function enlarge(tile: VideoTile, focus = true) {
  if (!enlargedHost.value) return;
  const previous = expandedId.value;
  if (previous && previous !== tile.id) props.bindVideoHost(previous, hosts.get(previous) || null);
  expandedId.value = tile.id;
  minimized.value = false;
  // Reuse the same video element/subscription in the large and floating views.
  props.bindVideoHost(tile.id, enlargedHost.value);
  void nextTick(() => {
    props.refreshVideoLayout();
    if (focus) floating.value?.querySelector<HTMLButtonElement>('header button')?.focus();
  });
}
function minimize(focus = false) {
  minimized.value = true;
  void nextTick(() => {
    props.refreshVideoLayout();
    if (focus) floating.value?.querySelector<HTMLButtonElement>('header button')?.focus();
  });
}
function close() {
  const id = expandedId.value;
  expandedId.value = '';
  minimized.value = false;
  if (id) props.bindVideoHost(id, hosts.get(id) || null);
  void nextTick(props.refreshVideoLayout);
}
watch(
  () => props.visible,
  (visible, previous) => {
    if (!visible && previous) {
      if (!expandedId.value) {
        const screen = props.tiles.find((t) => t.source === 'screen' && !t.local);
        if (screen) enlarge(screen, false);
      }
      if (expandedId.value) minimize();
    } else if (visible && minimized.value) close();
  },
);
watch(
  () => props.tiles.map((t) => t.id).join(','),
  () => {
    if (expandedId.value && !expanded.value) close();
  },
);
watch(
  () =>
    props.followRemoteScreen
      ? props.tiles.find((t) => t.source === 'screen' && !t.local)?.id
      : undefined,
  (id) => {
    const screen = id && props.tiles.find((t) => t.id === id);
    if (screen && !expandedId.value) {
      enlarge(screen, false);
      minimize();
    }
  },
);
onBeforeUnmount(() => {
  stageObserver?.disconnect();
  close();
  for (const id of hosts.keys()) props.bindVideoHost(id, null);
});
</script>

<template>
  <div
    ref="stage"
    class="call-grid call-stage-gallery"
    :class="{ 'sharing-stage': screenEntries.length, 'stacked-stage': stacked }"
    :style="{ '--call-gallery-gap': `${CALL_GALLERY_GAP}px` }"
  >
    <div
      ref="personGallery"
      class="call-person-gallery"
      :class="{ tiny: personScale < 114, micro: personScale < 68, 'extended-video': extendedPersonVideo }"
    >
      <div class="gallery-line" :style="galleryStyle(personLayout, personScale)">
        <article
          v-for="person in people"
          :key="person.identity"
          class="person-card"
          :class="{ speaking: person.speaking, 'with-camera': !!cameraFor(person.identity) }"
          :aria-label="person.name"
          @contextmenu.prevent="emit('person-menu', person, $event)"
        >
          <button
            v-if="person.local"
            class="person-leave"
            :aria-label="t('LeaveVoiceChannel')"
            :title="t('LeaveRoom2')"
            @click="emit('leave')"
          >
            <AppIcon name="exit" :size="18" /></button
          ><span v-if="person.reconnecting || person.speaking || !person.mic" class="person-state"
            ><span
              v-if="person.reconnecting"
              class="reconnecting-dot"
              :aria-label="t('WebReconnectingIndicator')"
              :title="t('WebReconnectingIndicator')"
            ></span
            ><span v-else-if="person.speaking" class="wave" :aria-label="t('WebSpeaking')"
              ><i></i><i></i><i></i><i></i></span
            ><AppIcon v-else-if="!person.mic" name="mic-off" :size="14"
          /></span>
          <template v-if="cameraFor(person.identity)"
            ><div
              v-for="tile in camerasFor(person.identity)"
              :key="tile.id"
              :ref="(el) => host(tile.id, el)"
              class="media-slot camera-slot"
              :aria-label="t('WebCamera1', person.name)"
            ></div
          ></template>
          <div v-else class="avatar">
            <img v-if="person.avatar" :src="person.avatar" alt="" /><template v-else>{{
              initials(person.name)
            }}</template>
          </div>
          <button
            v-if="!person.local"
            class="participant-volume"
            :aria-label="t('WebVolume1', person.name)"
            @click="emit('person-menu', person, $event)"
          >
            <AppIcon name="headphones" :size="16" />
          </button>
          <div v-if="person.canModerateMedia" class="media-admin-actions">
            <button
              v-if="person.mic"
              type="button"
              :disabled="moderationBusy"
              :aria-label="t('WebMuteMicrophone1', person.name)"
              :title="t('WebMuteParticipantSMicrophone')"
              @click="emit('moderate-media', person, 'mute_mic')"
            >
              <AppIcon name="mic-off" :size="16" /></button
            ><button
              v-if="cameraFor(person.identity)"
              type="button"
              :disabled="moderationBusy"
              :aria-label="t('WebTurnOffCamera1', person.name)"
              :title="t('WebTurnOffParticipantSCamera')"
              @click="emit('moderate-media', person, 'mute_camera')"
            >
              <AppIcon name="camera-off" :size="16" />
            </button>
          </div>
          <div class="person-caption">
            <strong
              >{{ person.name
              }}<span v-if="person.local || person.ownProfile"> {{ t('You') }}</span></strong
            >
          </div>
        </article>
      </div>
    </div>
    <div v-show="screenEntries.length" ref="screenGallery" class="call-screen-gallery">
      <div class="gallery-line" :style="galleryStyle(screenLayout)">
        <article v-for="{ person, tile } in screenEntries" :key="tile.id" class="screen-card">
          <div
            :ref="(el) => host(tile.id, el)"
            class="media-slot screen-slot"
            :class="{ 'capture-paused': tile.paused }"
            :aria-label="t('WebSharedScreenBy', person.name)"
          >
            <span v-if="tile.paused" class="capture-pause-note">{{ t('WebPausedStream') }}</span>
          </div>
          <ScreenViewersStrip v-if="tile.local && expandedId !== tile.id" :viewers="viewers" />
          <div v-if="person.canModerateMedia" class="media-admin-actions screen-admin-actions">
            <button
              type="button"
              :disabled="moderationBusy"
              :aria-label="t('WebStopSharing1', person.name)"
              :title="t('WebStopParticipantSScreenShare')"
              @click="emit('moderate-media', person, 'mute_screen')"
            >
              <AppIcon name="screen-off" :size="18" />
            </button>
          </div>
          <div class="screen-caption">
            <AppIcon name="screen" :size="16" /><span
              >{{ person.name }} · {{ screenSourceLabel(tile.displaySurface) }}</span
            ><ScreenAudioButton
              v-if="tile.local"
              :enabled="screenAudio"
              :available="screenAudioAvailable"
              :busy="screenAudioBusy"
              @toggle="emit('toggle-screen-audio')"
            />
          </div>
          <button
            class="expand-screen"
            :aria-label="t('WebExpandSharedScreenBy', person.name)"
            :title="t('ExpandStream')"
            @click="enlarge(tile)"
          >
            <AppIcon name="expand" :size="18" /><span>{{ t('Expand') }}</span>
          </button>
        </article>
      </div>
    </div>
  </div>
  <Teleport to="body">
    <section
      ref="floating"
      v-show="expanded"
      class="stream-viewer"
      :class="{ 'stream-mini': minimized }"
      :style="minimized ? mini.style.value : undefined"
      role="region"
      :aria-label="t('StreamViewer')"
      @keydown.esc.stop.prevent="minimized ? close() : minimize(true)"
    >
      <header>
        <h2 :class="{ 'drag-title': minimized }" @pointerdown="mini.start($event, 'move')">
          {{ expanded?.name }} · {{ screenSourceLabel(expanded?.displaySurface) }}
        </h2>
        <button
          v-if="expanded && !expanded.local && audibleScreens?.has(expanded.participantId)"
          type="button"
          class="icon-button"
          :aria-label="t('WebMuteStreamAudioForMe')"
          :aria-pressed="mutedScreens?.has(expanded.participantId)"
          :title="
            mutedScreens?.has(expanded.participantId) ? t('WebUnmuteForMe') : t('WebMuteForMe')
          "
          @click="emit('toggle-screen-playback', expanded.participantId)"
        >
          <AppIcon
            :name="mutedScreens?.has(expanded.participantId) ? 'sound-off' : 'sound'"
            :size="16"
          />
        </button>
        <button
          v-if="minimized && expanded?.local && screenAudioAvailable"
          type="button"
          class="icon-button"
          :disabled="screenAudioBusy"
          :aria-pressed="!!screenAudio"
          :aria-label="screenAudio ? t('WebMuteMyStreamAudio') : t('WebUnmuteMyStreamAudio')"
          :title="screenAudio ? t('WebMuteMyStreamAudio') : t('WebUnmuteMyStreamAudio')"
          @click="emit('toggle-screen-audio')"
        >
          <AppIcon :name="screenAudio ? 'sound' : 'sound-off'" :size="16" />
        </button>
        <button
          v-if="minimized"
          class="icon-button"
          :aria-label="t('ExpandStream')"
          :title="t('Expand')"
          @click="expanded && enlarge(expanded)"
        >
          <AppIcon name="expand" :size="18" /></button
        ><button
          v-else
          class="icon-button"
          :aria-label="t('MinimizeStream')"
          :title="t('SwitchToMiniPlayer')"
          @click="minimize(true)"
        >
          <svg width="18" height="18" viewBox="0 0 24 24" fill="none" aria-hidden="true">
            <path d="M5 17h14" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" />
          </svg></button
        ><button
          class="icon-button"
          :aria-label="t('CloseStreamViewer')"
          :title="t('CloseViewer')"
          @click="close"
        >
          <AppIcon name="close" :size="18" />
        </button>
      </header>
      <div class="stream-viewer-body" @pointerdown="mini.start($event, 'move')">
        <div
          ref="enlargedHost"
          class="media-slot enlarged-slot"
          :class="{ 'capture-paused': expanded?.paused }"
        >
          <span v-if="expanded?.paused" class="capture-pause-note">{{ t('WebPausedStream') }}</span>
        </div>
        <ScreenViewersStrip v-if="expanded?.local" :viewers="viewers" @pointerdown.stop />
      </div>
      <button
        v-if="minimized"
        type="button"
        class="mini-resize"
        :aria-label="t('WebResizeStream')"
        :title="t('Resize')"
        @pointerdown="mini.start($event, 'resize')"
        @keydown.left.prevent="mini.grow(-16)"
        @keydown.right.prevent="mini.grow(16)"
      >
        <svg width="14" height="14" viewBox="0 0 14 14" fill="none" aria-hidden="true">
          <path
            d="m3 11 8-8m-3 8 3-3"
            stroke="currentColor"
            stroke-width="1.5"
            stroke-linecap="round"
          />
        </svg>
      </button>
      <div v-if="expanded?.local && !minimized" class="screen-viewer-footer">
        <ScreenAudioButton
          :enabled="screenAudio"
          :available="screenAudioAvailable"
          :busy="screenAudioBusy"
          @toggle="emit('toggle-screen-audio')"
        />
      </div>
    </section>
  </Teleport>
</template>
<style scoped>
.call-stage-gallery {
  display: grid;
  grid-template: 'people' minmax(0, 1fr) / minmax(0, 1fr);
  width: 100%;
  height: 100%;
  min-width: 0;
  min-height: 0;
  gap: 0;
  align-items: stretch;
}
.call-stage-gallery.sharing-stage {
  grid-template: 'screens people' minmax(0, 1fr) / minmax(0, 3fr) minmax(0, 1fr);
  gap: var(--call-gallery-gap);
}
.call-stage-gallery.sharing-stage.stacked-stage {
  grid-template: 'screens' minmax(0, 3fr) 'people' minmax(0, 1fr) / minmax(0, 1fr);
}
.call-person-gallery,
.call-screen-gallery {
  display: flex;
  flex-direction: column;
  min-width: 0;
  min-height: 0;
  overflow: hidden;
  contain: size layout;
}
.call-person-gallery {
  grid-area: people;
}
.call-screen-gallery {
  grid-area: screens;
  overflow: auto;
}
.gallery-line {
  display: flex;
  flex: none;
  flex-wrap: wrap;
  justify-content: center;
  align-items: center;
  gap: var(--gallery-gap);
  width: var(--gallery-line);
  max-width: 100%;
  margin: auto;
}
.call-person-gallery .person-card,
.call-screen-gallery .screen-card {
  box-sizing: border-box;
  flex: 0 0 auto;
  width: var(--gallery-tile);
  height: var(--gallery-height);
  min-height: 0;
  min-width: 0;
  padding: 0;
  border-radius: clamp(5px, calc(var(--gallery-tile) * 0.06), 18px);
}
.call-person-gallery .person-card {
  display: flex;
  flex-direction: column;
  align-items: center;
  justify-content: center;
  gap: clamp(2px, calc(var(--gallery-scale) * 0.035), 14px);
  overflow: hidden;
}
.call-person-gallery .person-card .avatar {
  width: clamp(12px, calc(var(--gallery-scale) * 0.22), 80px);
  height: auto;
  aspect-ratio: 1;
  margin: 0;
  font-size: clamp(8px, calc(var(--gallery-scale) * 0.07), 25px);
}
.call-person-gallery .person-caption {
  max-width: 100%;
  width: 100%;
  min-width: 0;
  padding: 0 5%;
}
.call-person-gallery .person-caption strong {
  font-size: clamp(9px, calc(var(--gallery-scale) * 0.055), 15px);
  line-height: 1.25;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
.call-person-gallery .person-caption strong > span {
  font-size: 0.85em;
}
.call-person-gallery .with-camera .camera-slot :deep(video) {
  object-fit: cover;
}
.call-person-gallery.extended-video .with-camera .camera-slot :deep(video) {
  object-fit: contain;
}
.call-person-gallery .with-camera .camera-slot {
  position: absolute;
  inset: 0;
  width: 100%;
  height: 100%;
}
.call-person-gallery .with-camera .person-caption {
  position: absolute;
  bottom: 0;
  left: 0;
  text-align: left;
  padding: clamp(3px, calc(var(--gallery-scale) * 0.025), 12px) 5%;
  background: linear-gradient(transparent, #111d);
}
.call-person-gallery .person-state {
  top: 5%;
  right: 5%;
  padding: 3px;
  z-index: 1;
}
.call-person-gallery .person-state :deep(svg) {
  width: clamp(8px, calc(var(--gallery-scale) * 0.09), 14px);
  height: auto;
}
.call-person-gallery .person-leave,
.call-person-gallery .participant-volume {
  top: 5%;
  left: 5%;
}
.call-person-gallery.tiny .person-state {
  padding: 1px;
}
.call-person-gallery.tiny .person-leave,
.call-person-gallery.tiny .participant-volume,
.call-person-gallery.tiny .media-admin-actions button {
  width: clamp(13px, calc(var(--gallery-scale) * 0.23), 26px);
  height: clamp(13px, calc(var(--gallery-scale) * 0.23), 26px);
  border-radius: 5px;
}
.call-person-gallery.tiny .person-leave :deep(svg),
.call-person-gallery.tiny .participant-volume :deep(svg),
.call-person-gallery.tiny .media-admin-actions :deep(svg) {
  width: 70%;
  height: 70%;
}
.call-person-gallery.micro .person-caption strong {
  font-size: 8px;
}
.call-person-gallery.micro .person-caption strong > span {
  display: none;
}
.call-person-gallery.micro .person-card {
  gap: 1px;
}
.call-screen-gallery .screen-card {
  --screen-caption-height: clamp(30px, calc(var(--gallery-tile) * 0.1), 48px);
  overflow: visible;
  align-self: auto;
}
.call-screen-gallery .screen-slot {
  position: absolute;
  inset: 0 0 var(--screen-caption-height);
  aspect-ratio: auto;
  overflow: hidden;
  border-radius: clamp(5px, calc(var(--gallery-tile) * 0.06), 18px)
    clamp(5px, calc(var(--gallery-tile) * 0.06), 18px) 0 0;
}
.call-screen-gallery .screen-slot :deep(video) {
  object-fit: contain;
}
.call-screen-gallery .screen-caption {
  position: absolute;
  bottom: 0;
  left: 0;
  right: 0;
  height: var(--screen-caption-height);
  min-width: 0;
  padding: 0 clamp(4px, calc(var(--gallery-tile) * 0.035), 17px);
  gap: 4px;
  font-size: clamp(9px, calc(var(--gallery-tile) * 0.05), 12px);
}
.call-screen-gallery .screen-caption > span {
  min-width: 0;
}
.call-screen-gallery .screen-caption :deep(.screen-audio-toggle) {
  width: 26px;
  height: 26px;
  min-height: 26px;
}
.call-screen-gallery .expand-screen {
  opacity: 1;
  top: 5%;
  right: 5%;
  width: 32px;
  min-height: 32px;
  padding: 7px;
  border-radius: 8px;
}
.call-screen-gallery .expand-screen span {
  display: none;
}
.call-screen-gallery .screen-admin-actions {
  bottom: var(--screen-caption-height);
}
.person-leave {
  position: absolute;
  top: 10px;
  left: 10px;
  z-index: 5;
  display: grid;
  place-items: center;
  width: 32px;
  height: 32px;
  padding: 0;
  border-radius: 9px;
  background: #302124;
  color: #efaaaa;
  opacity: 0;
  transition: opacity 140ms;
}
.person-card:hover .person-leave,
.person-card:focus-within .person-leave {
  opacity: 1;
}
.person-leave:hover {
  background: #452a2e;
}
@media (hover: none) {
  .person-leave {
    opacity: 1;
  }
}

.capture-paused {
  position: relative;
}
.capture-pause-note {
  position: absolute;
  inset: 0;
  z-index: 1;
  display: grid;
  place-items: center;
  padding: 16px;
  background: #141414;
  color: #aaa;
  font-size: 12px;
  text-align: center;
  pointer-events: none;
}
.screen-viewer-footer {
  display: flex;
  align-items: center;
  gap: 12px;
  min-height: 32px;
  flex-shrink: 0;
}
.screen-viewer-footer p {
  font-size: 11px;
  color: var(--quiet);
  margin: 0;
}
.screen-viewer-footer .screen-audio-control {
  margin-left: auto;
}

.screen-viewer header h2 {
  flex: 1;
}
.screen-viewer-body {
  position: relative;
  display: flex;
  flex: 1;
  min-height: 0;
  min-width: 0;
}
.screen-viewer-body .enlarged-slot {
  flex: 1;
  min-width: 0;
}
.media-admin-actions {
  position: absolute;
  right: 10px;
  bottom: 40px;
  z-index: 4;
  display: flex;
  gap: 4px;
  padding: 4px;
  background: #202020e8;
  border-radius: 10px;
  opacity: 0;
  pointer-events: none;
  transition: opacity 100ms ease;
}
.media-admin-actions button {
  display: grid;
  place-items: center;
  width: 32px;
  height: 32px;
  padding: 0;
  border-radius: 8px;
  background: transparent;
  color: #ddd;
}
.media-admin-actions button:hover {
  background: #393939;
  color: #fff;
}
.person-card:hover .media-admin-actions,
.person-card:focus-within .media-admin-actions,
.screen-card:hover .media-admin-actions,
.screen-card:focus-within .media-admin-actions {
  opacity: 1;
  pointer-events: auto;
}
.screen-admin-actions {
  left: 10px;
  right: auto;
  bottom: 48px;
}
.person-card .media-admin-actions {
  bottom: 10px;
  flex-direction: row-reverse;
  padding: 0;
  background: transparent;
}
.person-card .participant-volume,
.person-card .media-admin-actions button {
  width: 30px;
  height: 30px;
  padding: 0;
  border-radius: 9px;
  background: #202020e8;
  color: #ddd;
}
.person-card .participant-volume:hover,
.person-card .media-admin-actions button:hover {
  background: #393939;
  color: #fff;
}
@media (hover: none) {
  .media-admin-actions {
    opacity: 1;
    pointer-events: auto;
  }
}

.stream-viewer {
  position: fixed;
  z-index: 35;
  left: 266px;
  right: 16px;
  top: 84px;
  bottom: 16px;
  display: flex;
  flex-direction: column;
  gap: 8px;
  padding: 10px;
  background: #161616;
  border-radius: 16px;
  box-shadow: 0 12px 44px #0009;
  min-width: 0;
  overflow: hidden;
}
.stream-viewer header {
  display: flex;
  align-items: center;
  gap: 5px;
  flex: none;
}
.stream-viewer h2 {
  flex: 1;
  min-width: 0;
  white-space: nowrap;
  text-overflow: ellipsis;
  overflow: hidden;
  font-size: 12px;
  font-weight: 500;
  margin: 0;
  padding-left: 5px;
}
.stream-viewer header button {
  width: 30px;
  height: 30px;
  padding: 6px;
  flex: none;
  background: #242424;
  border-radius: 9px;
}
.stream-viewer-body {
  display: flex;
  flex: 1;
  min-height: 0;
}
.stream-viewer .enlarged-slot {
  width: 100%;
  border-radius: 9px;
  overflow: hidden;
}
.stream-viewer :deep(video) {
  object-fit: contain;
}
.stream-mini {
  z-index: 8;
  left: auto;
  right: 24px;
  top: 88px;
  bottom: auto;
  width: min(320px, calc(100vw - 32px));
  padding: 8px;
  border-radius: 14px;
}
.stream-mini .drag-title,
.stream-mini .stream-viewer-body {
  cursor: grab;
  user-select: none;
  touch-action: none;
}
.stream-mini .stream-viewer-body :deep(video) {
  pointer-events: none;
}
.stream-mini .mini-resize {
  position: absolute;
  right: 2px;
  bottom: 2px;
  width: 22px;
  height: 22px;
  padding: 0;
  background: #181818d9;
  color: #ddd;
  display: grid;
  place-items: center;
  cursor: nwse-resize;
  touch-action: none;
}
.stream-mini .stream-viewer-body {
  flex: 1;
  aspect-ratio: 16/9;
  width: 100%;
}
.stream-mini .enlarged-slot {
  height: 100%;
}
:global(body:has(.app-shell.with-members) .stream-mini) {
  right: 230px;
}
@media (min-width: 801px) and (max-width: 1200px) {
  .stream-viewer:not(.stream-mini) {
    left: 236px;
  }
}
@media (max-width: 800px) {
  .stream-viewer:not(.stream-mini) {
    left: 16px;
    top: 170px;
    bottom: 16px;
  }
  .stream-mini {
    top: 170px;
    width: min(280px, calc(100vw - 32px));
  }
  :global(body:has(.app-shell.with-members) .stream-mini) {
    right: 16px;
  }
}
</style>
