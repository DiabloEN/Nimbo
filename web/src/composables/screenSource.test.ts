import { beforeEach, describe, expect, it } from 'vitest';
import { locale } from '../i18n';
import { screenSurface, screenTrackName, screenSourceLabel } from './screenSource';
describe('screen source labels', () => {
  beforeEach(() => {
    locale.value = 'ru';
  });
  it('updates the source label when the display language changes', () => {
    const name = screenTrackName('window');
    expect(screenSourceLabel(screenSurface(name))).toBe('окно');
    locale.value = 'en';
    expect(screenSourceLabel(screenSurface(name))).toBe('window');
    expect(screenSourceLabel(screenSurface('screen'))).toBe('stream');
  });
  it.each([
    ['browser', 'вкладка'],
    ['window', 'окно'],
    ['monitor', 'экран'],
  ])('preserves %s across publication', (source, label) => {
    expect(screenSourceLabel(screenSurface(screenTrackName(source)))).toBe(label);
  });
  it('does not guess the capture source for older clients or arbitrary track names', () => {
    for (const name of [
      undefined,
      'screen',
      'screen_share',
      'private document title',
      'nimbo-screen:unknown',
    ]) {
      expect(screenSurface(name)).toBeUndefined();
      expect(screenSourceLabel(screenSurface(name))).toBe('трансляция');
    }
    expect(screenTrackName('private document title')).toBe('nimbo-screen');
  });
});
