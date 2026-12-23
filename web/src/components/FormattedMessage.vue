<script setup lang="ts">
import { t } from '../i18n';
import { computed, onBeforeUnmount, ref } from 'vue';
import { chatLines } from '../composables/chatFormat';
import { linkParts, visibleLinkEnd } from '../composables/chatLinks';
import { messageParts, type Mention } from '../composables/mentions';
import type { Member } from '../composables/useWorkspace';
const props = defineProps<{ text: string; format?: string; mentions?: Mention[]; self?: Member }>();
function styled(text: string, start: number) {
  const spans = [];
  for (let i = 0; i < text.length; ) {
    const flags = Number(props.format?.[start + i]) & 3;
    let end = i + 1;
    while (end < text.length && (Number(props.format?.[start + end]) & 3) === flags) end++;
    spans.push({ text: text.slice(i, end), flags });
    i = end;
  }
  return spans;
}
const blocks = computed(() => {
  function row(line: ReturnType<typeof chatLines>[number]) {
    const mentions = props.mentions
      ?.filter((m) => m.start >= line.start && m.end <= line.start + line.text.length)
      .map((m) => ({ ...m, start: m.start - line.start, end: m.end - line.start }));
    let pos = line.start;
    return messageParts(line.text, mentions, props.self).flatMap((part) => {
      const links = part.mention ? [{ text: part.text, href: undefined }] : linkParts(part.text);
      return links.map((link) => {
        const standalone = !!link.href && line.text.trim() === link.text;
        const end = standalone ? visibleLinkEnd(link.text) : link.text.length;
        const spans = [
          ...styled(link.text.slice(0, end), pos).map((span) => ({ ...span, omitted: false })),
          ...styled(link.text.slice(end), pos + end).map((span) => ({ ...span, omitted: true })),
        ];
        pos += link.text.length;
        return { ...part, text: link.text, href: link.href, spans, standalone, shortened: end < link.text.length };
      });
    });
  }
  const result: { tag: 'p' | 'ul' | 'ol'; start?: number; rows: ReturnType<typeof row>[] }[] = [];
  for (const line of chatLines(props.text, props.format)) {
    const tag = !line.prefix ? 'p' : line.prefix === '* ' ? 'ul' : 'ol';
    const start = tag === 'ol' ? Number.parseInt(line.prefix) : undefined;
    let block = result.at(-1);
    if (
      !block ||
      block.tag !== tag ||
      (tag === 'ol' && start !== block.start! + block.rows.length)
    ) {
      block = { tag, start, rows: [] };
      result.push(block);
    }
    block.rows.push(row(line));
  }
  return result;
});

const focusedUrl = ref<{ text: string; left: string; top?: string; bottom?: string }>();
function hideUrl() {
  focusedUrl.value = undefined;
  document.removeEventListener('scroll', hideUrl, true);
  window.removeEventListener('resize', hideUrl);
}
function showFocusedUrl(event: FocusEvent, text: string, shortened: boolean) {
  const anchor = event.currentTarget as HTMLAnchorElement;
  if (!anchor.matches(':focus-visible') || (!shortened && anchor.scrollWidth <= anchor.clientWidth)) return;
  const rect = anchor.getBoundingClientRect();
  focusedUrl.value = {
    text,
    left: Math.max(8, Math.min(rect.left, innerWidth - 608)) + 'px',
    ...(rect.top > innerHeight / 2
      ? { bottom: innerHeight - rect.top + 6 + 'px' }
      : { top: rect.bottom + 6 + 'px' }),
  };
  document.addEventListener('scroll', hideUrl, true);
  window.addEventListener('resize', hideUrl);
}
onBeforeUnmount(hideUrl);
</script>
<template>
  <div class="formatted-message">
    <component v-for="(block, i) in blocks" :key="i" :is="block.tag" :start="block.start">
      <component
        v-for="(row, j) in block.rows"
        :key="j"
        :is="block.tag === 'p' ? 'span' : 'li'"
        :data-chat-row="
          block.tag === 'ol' ? block.start! + j + '. ' : block.tag === 'ul' ? '* ' : ''
        "
      >
        <component
          v-for="(part, k) in row"
          :key="k"
          :is="part.href ? 'a' : 'span'"
          :href="part.href"
          :target="part.href ? '_blank' : undefined"
          :rel="part.href ? 'noopener noreferrer nofollow' : undefined"
          :referrerpolicy="part.href ? 'no-referrer' : undefined"
          :class="{ 'message-mention': part.mention, 'personal-mention': part.personal, 'standalone-url': part.standalone, 'shortened-url': part.shortened }"
          :title="part.href ? part.text : part.personal ? t('WebYouWereMentioned') : undefined"
          :aria-label="part.href ? part.text : undefined"
          @contextmenu="part.href && $event.stopPropagation()"
          @focus="part.href && showFocusedUrl($event, part.text, part.shortened)"
          @blur="hideUrl"
          @keydown.esc="hideUrl"
          ><span
            v-for="(span, n) in part.spans"
            :key="n"
            :class="{ bold: span.flags & 1, italic: span.flags & 2, 'url-tail': span.omitted }"
            >{{ span.text }}</span
          ></component
        >
      </component>
    </component>
  </div>
  <Teleport to="body">
    <div v-if="focusedUrl" class="full-url-tooltip" role="tooltip" :style="{ left: focusedUrl.left, top: focusedUrl.top, bottom: focusedUrl.bottom }">{{ focusedUrl.text }}</div>
  </Teleport>
</template>
<style scoped>
.formatted-message {
  white-space: pre-wrap;
  overflow-wrap: anywhere;
  padding-right: 10px;
}
p,
ul,
ol {
  margin: 4px 0 0;
}
ul,
ol {
  padding-inline-start: 1.75em;
  line-height: 1.46;
}
li + li {
  margin-top: 2px;
}
ul {
  list-style-type: disc;
}
ol {
  list-style-type: decimal;
}
p > [data-chat-row] {
  display: block;
  min-height: 1lh;
}
.bold {
  font-weight: 700;
}
.italic {
  font-style: italic;
  font-synthesis: style;
}
a,
a:visited {
  color: #888888;
  text-decoration: underline;
  text-underline-offset: 3px;
  overflow-wrap: anywhere;
}
.standalone-url {
  display: inline-block;
  max-width: min(600px, 100%);
  vertical-align: bottom;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
.url-tail {
  display: none;
}
.shortened-url::after {
  content: '…';
}
.full-url-tooltip {
  position: fixed;
  z-index: 250;
  box-sizing: border-box;
  max-width: min(600px, calc(100vw - 16px));
  max-height: 40vh;
  overflow: auto;
  overflow-wrap: anywhere;
  padding: 8px 10px;
  border-radius: 10px;
  background: #252525;
  color: #eee;
  font-size: 12px;
  line-height: 18px;
  box-shadow: 0 10px 32px #0007;
  pointer-events: none;
}
a:hover,
a:focus-visible {
  color: #dddddd;
}
a:focus-visible {
  outline: none;
}
.message-mention {
  color: #c3e5df;
  background: #2d403d;
  border-radius: 4px;
  padding: 1px 2px;
}
.personal-mention {
  background: #285b9d;
  color: #f1f7ff;
  font-weight: 500;
}
</style>
