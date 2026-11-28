export type Locale = 'en' | 'ru';
export type Language = Locale | 'system';

export function parseLanguage(value: unknown): Language {
  return value === 'en' || value === 'ru' ? value : 'system';
}

export function resolveLanguage(preference: Language, languages: readonly string[]): Locale {
  if (preference !== 'system') return preference;
  for (const tag of languages) {
    const language = tag.toLowerCase().split('-')[0];
    if (language === 'ru' || language === 'en') return language;
  }
  return 'en';
}
