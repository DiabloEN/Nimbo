import { validRoleColor } from '../composables/roles';

const recentKey = 'nimbo.roles.recent-colors';
const starterColors = [
  '#ff9999', '#ffb680', '#ffda76', '#b6ea86', '#72dfb5',
  '#70d9ee', '#84baff', '#a6a5ff', '#d5a0ff', '#fa9dcb',
];

function storedColors(): string[] {
  try {
    const items: unknown = JSON.parse(localStorage.getItem(recentKey) ?? '[]');
    return Array.isArray(items)
      ? [...new Set(items.filter((c): c is string => typeof c === 'string' && !!c && validRoleColor(c)).map(c => c.toLowerCase()))].slice(0, 10)
      : [];
  } catch {
    return [];
  }
}
export function recentColors(): string[] {
  return [...new Set([...storedColors(), ...starterColors])].slice(0, 10);
}

export function rememberColor(value?: string) {
  if (!value || !validRoleColor(value)) return;
  const list = [...new Set([value.toLowerCase(), ...storedColors()])].slice(0, 10);
  try {
    localStorage.setItem(recentKey, JSON.stringify(list));
  } catch {
    // Role changes must still work if the browser blocks local history.
  }
}

export function hexFromHSV(h: number, s: number, v: number) {
  const channel = (n: number) => {
    const k = (n + h / 60) % 6;
    const value = v * (1 - s * Math.max(0, Math.min(k, 4 - k, 1)));
    return Math.round(value * 255).toString(16).padStart(2, '0');
  };
  return '#' + channel(5) + channel(3) + channel(1);
}

export function hsvFromHex(hex: string, lastHue = 205) {
  const [r, g, b] = [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16) / 255);
  const v = Math.max(r, g, b);
  const delta = v - Math.min(r, g, b);
  if (!delta) return { h: lastHue, s: 0, v };
  const hue = v === r ? (g - b) / delta : v === g ? 2 + (b - r) / delta : 4 + (r - g) / delta;
  return { h: (hue * 60 + 360) % 360, s: delta / v, v };
}
