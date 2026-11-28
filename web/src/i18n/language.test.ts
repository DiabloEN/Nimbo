import { describe, expect, it } from 'vitest';
import { parseLanguage, resolveLanguage } from './language';
import { parseProfile } from '../composables/profileFile';
import { locale, t } from './index';

const profile = { format: 'nimbo-profile', version: 1, name: 'Обновить', avatar: '', servers: [] };
describe('portable language preference', () => {
  it('checks supported browser languages in preference order and falls back to English', () => {
    expect(resolveLanguage('system', ['de', 'ru-RU', 'en-US'])).toBe('ru');
    expect(resolveLanguage('system', ['en-GB', 'ru'])).toBe('en');
    expect(resolveLanguage('system', ['de', 'fr'])).toBe('en');
    expect(resolveLanguage('en', ['ru'])).toBe('en');
    expect(resolveLanguage('ru', ['en'])).toBe('ru');
  });
  it.each(['en', 'ru', 'system'])('preserves %s across import and export', (language) => {
    expect(parseProfile(JSON.stringify({ ...profile, language }))).toEqual({
      ...profile,
      language,
    });
  });
  it('accepts older profiles and normalizes unknown preferences', () => {
    expect(parseProfile(JSON.stringify(profile))).toEqual(profile);
    expect(parseLanguage(undefined)).toBe('system');
    expect(parseProfile(JSON.stringify({ ...profile, language: 'unknown' })).language).toBe(
      'system',
    );
  });
  it('inserts author text and percent signs literally', () => {
    locale.value = 'en';
    expect(t('WebCamera1', 'Обновить $& %2')).toBe('Camera: Обновить $& %2');
    locale.value = 'ru';
    expect(t('Update')).toBe('Обновить');
  });
});
