import { ref } from 'vue';
import shared from './shared.json';
import web from './web.json';
import settings from './settings.json';
import chat from './chat.json';

import { resolveLanguage, type Locale } from './language';

const strings = { ...shared, ...web, ...settings, ...chat };
export type MessageKey = keyof typeof strings;

export const locale = ref<Locale>(resolveLanguage('system', globalThis.navigator?.languages ?? []));
export function t(key: MessageKey, ...values: (string | number)[]): string {
  const text = strings[key][locale.value === 'ru' ? 0 : 1].trim();
  return text.replace(/%(\d+)/g, (token, index) => String(values[Number(index) - 1] ?? token));
}

// API errors and pending UI notices are stored independently of the display language.
// Use this only for application messages, never for chat text, nicknames or custom labels.
const englishMessages = new Map(Object.values(strings).map(([ru, en]) => [ru.trim(), en.trim()]));
function englishMessage(message: string): string {
  const exact = englishMessages.get(message.trim());
  if (exact) return exact;

  // A few older APIs and local validators include values in their diagnostic text.
  for (const key of [
    'TotalAttachmentSizeUpTo1Mb',
    'WebChooseNonemptyFilesUpTo1MB',
    'WebAccessToThe1WasDeniedOrCancelledCheck',
  ] as const) {
    const [before, after] = strings[key][0].split('%1');
    if (message.startsWith(before) && message.endsWith(after)) {
      const value = message.slice(before.length, message.length - after.length);
      return t(key, englishMessages.get(value) ?? value);
    }
  }
  return message;
}

export function uiMessage(message: string | undefined): string {
  if (!message || locale.value === 'ru') return message || '';
  const callSuffix = strings.Web12TheCallContinues[0].replace('%1%2', '');
  if (message.endsWith(callSuffix)) {
    const raw = message.slice(0, -callSuffix.length);
    const code = raw.match(/ \([A-Za-z]+Error\)$/)?.[0] ?? '';
    return t('Web12TheCallContinues', englishMessage(raw.slice(0, raw.length - code.length)), code);
  }
  const shortcutPrefix = strings.ThisShortcutIsAlreadyAssigned[0];
  if (message.startsWith(shortcutPrefix)) {
    return (
      t('ThisShortcutIsAlreadyAssigned') +
      ' ' +
      englishMessage(message.slice(shortcutPrefix.length))
    );
  }
  return englishMessage(message);
}
