<script setup lang="ts">
import { t } from '../i18n';
import { computed, onMounted, onBeforeUnmount, ref, watch } from 'vue';
import { readServerLink } from '../composables/serverLinks';
import { fallbackLinkCard, linkPreviewPolicy, previewImageSource, youtubeVideoId, type LinkCard } from '../composables/linkPreviews';
const props = defineProps<{
  href: string;
  source: string;
  channel: string;
  message: string;
  request: (path: string) => Promise<any>;
}>();
const root = ref<HTMLElement>();
const card = ref<LinkCard>({});
const policy = computed(() => linkPreviewPolicy(props.href));
const fallback = computed(() => fallbackLinkCard(props.href));
const localCard = computed(() => {
  const link = readServerLink(props.href);
  if (link) return link.code ? 'WebNimboInviteCard' : 'WebNimboServerCard';
});
const playing = ref(false);
const visible = ref(false);
const url = computed(() => new URL(props.href));
const youtube = computed(() => policy.value === 'fetch' ? youtubeVideoId(url.value) : '');
const linkTitle = computed(() => localCard.value ? t(localCard.value) :
  card.value.title || (youtube.value ? t('YoutubeVideo') : fallback.value.title));
const siteName = computed(() => card.value.siteName || fallback.value.siteName);
const previewImage = computed(() => localCard.value ? '/favicon.svg' : previewImageSource(card.value.image));
let observer: IntersectionObserver;
onMounted(() => {
  observer = new IntersectionObserver(
    (entries) => {
      if (entries.some((e) => e.isIntersecting)) {
        visible.value = true;
        observer.disconnect();
      }
    },
    { rootMargin: '160px' },
  );
  observer.observe(root.value!);
});
onBeforeUnmount(() => observer?.disconnect());
watch(
  () => [visible.value, props.href, props.channel, props.message],
  async (_, __, cleanup) => {
    let current = true;
    cleanup(() => {
      current = false;
    });
    card.value = {};
    playing.value = false;
    if (!visible.value || policy.value !== 'fetch') return;
    const q = new URLSearchParams({
      url: props.source,
      channel: props.channel,
      message: props.message,
    });
    try {
      const result = await props.request('/api/link-preview?' + q);
      if (current && result && typeof result === 'object') card.value = result;
    } catch {
      /* The original link remains usable when the publisher declines preview requests. */
    }
  },
);
</script>
<template>
  <div ref="root" class="preview-anchor">
    <div v-if="policy !== 'none'" class="link-card">
      <iframe
        v-if="playing && youtube"
        :src="'https://www.youtube-nocookie.com/embed/' + youtube + '?autoplay=1'"
        :title="t('YoutubeVideo')"
        referrerpolicy="strict-origin-when-cross-origin"
        allow="autoplay; fullscreen; picture-in-picture"
        allowfullscreen
      />
      <button
        v-else-if="youtube"
        type="button"
        class="video-preview"
        :aria-label="linkTitle ? t('PlayVideo') + ' ' + linkTitle : t('PlayYoutubeVideo')"
        @click="playing = true"
      >
        <img v-if="previewImage" alt="" :src="previewImage" @error="card.image = undefined" />
        <span class="video-title">{{ linkTitle || t('YoutubeVideo') }}</span>
        <span class="video-play" aria-hidden="true">▶</span>
      </button>
      <a v-else :href="href" target="_blank" rel="noopener noreferrer" referrerpolicy="no-referrer">
        <img v-if="previewImage" alt="" :src="previewImage" @error="card.image = undefined" />
        <div class="link-card-copy">
          <small>{{ siteName }}</small>
          <strong>{{ linkTitle }}</strong> <span v-if="card.price">{{ card.price }}</span>
          <p v-if="card.description">{{ card.description }}</p>
        </div>
      </a>
    </div>
  </div>
</template>
<style scoped>
.preview-anchor {
  min-height: 1px;
}
.link-card {
  width: min(100%, 420px);
  margin-top: 7px;
  border-radius: 13px;
  overflow: hidden;
  background: #1d1d1d;
}
.link-card a {
  display: flex;
  align-items: center;
  gap: 12px;
  padding: 12px;
  text-align: left;
  color: inherit;
  text-decoration: none;
}
.link-card-copy {
  min-width: 0;
  flex: 1;
  overflow-wrap: anywhere;
}
.video-preview {
  position: relative;
  display: grid;
  place-items: center;
  aspect-ratio: 16 / 9;
  width: 100%;
  padding: 0;
  border: 0;
  border-radius: inherit;
  overflow: hidden;
  background: #191919;
  color: white;
  cursor: pointer;
}
.video-preview img {
  position: absolute;
  inset: 0;
  width: 100%;
  height: 100%;
  object-fit: cover;
}
.video-title {
  position: absolute;
  inset: 0 0 auto;
  padding: 12px 14px 22px;
  background: linear-gradient(to bottom, rgb(0 0 0 / 82%), transparent);
  text-align: left;
  text-overflow: ellipsis;
  overflow: hidden;
  white-space: nowrap;
  font-weight: 600;
}
.video-play {
  position: relative;
  padding: 9px 17px 9px 19px;
  border-radius: 12px;
  background: rgb(0 0 0 / 76%);
  font-size: 21px;
  line-height: 1;
}
.video-preview:hover .video-play,
.video-preview:focus-visible .video-play {
  background: #111;
}
.video-preview:focus-visible {
  outline: 2px solid white;
  outline-offset: -3px;
}
.link-card a img {
  width: 96px;
  height: 72px;
  flex: 0 0 96px;
  object-fit: cover;
  border-radius: 8px;
}
.link-card strong,
.link-card small,
.link-card span {
  display: block;
}
.link-card p,
.link-card small {
  margin: 3px 0;
  color: var(--quiet);
}
.link-card small {
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
.link-card strong,
.link-card p {
  display: -webkit-box;
  -webkit-box-orient: vertical;
  -webkit-line-clamp: 2;
  overflow: hidden;
}
.link-card iframe {
  width: 100%;
  aspect-ratio: 16/9;
  display: block;
  border: 0;
}
</style>
