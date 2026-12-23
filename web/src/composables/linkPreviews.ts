import { linkParts } from './chatLinks';
import { readServerLink } from './serverLinks';

export type LinkCard = {
  title?: string;
  description?: string;
  image?: string;
  price?: string;
  siteName?: string;
  fallback?: boolean;
  reason?: string;
  imageReason?: string;
};

const serviceSegments = new Set([
  'api', 'invite', 'invitation', 'invitations', 'connect', 'enroll', 'auth', 'login', 'signin',
  'oauth', 'authorize', 'callback', 'session', 'sessions', 'reset', 'reset-password', 'magic-link', 'token', 'tokens',
  'password', 'verify', 'verification', 'recovery',
]);
const trackingKeys = new Set([
  'context', 'gclid', 'fbclid', 'yclid', 'from', 'ref', 'referrer', 'source', 'campaign', 'mc_cid', 'mc_eid', 'igsh', 'si', 'spm',
]);
const publicQueryKeys = new Set(['id', 'item', 'itemid', 'item_id', 'product', 'productid', 'product_id', 'p', 'page', 'sku']);
const secretKeys = new Set(['auth', 'key', 'code', 'sig', 'ticket', 'sso', 'state', 'nonce']);

function secretKey(key: string) {
  const normalized = key.toLowerCase().replace(/[-_.]/g, '');
  return secretKeys.has(normalized) || /token|password|secret|session|credential|signature|apikey|authorization|passwd|jwt/.test(normalized);
}

function decoded(value: string) {
  try { return decodeURIComponent(value); } catch { return value; }
}

function opaqueSegment(part: string) {
  return /^[a-fA-F0-9-]{24,}$/.test(part) || (/^[A-Za-z0-9_-]{24,}$/.test(part) && (part.match(/[-_]/g)?.length || 0) <= 1);
}

function publicHost(hostname: string) {
  const host = hostname.toLowerCase().replace(/\.$/, '');
  if (!host.includes('.') || /\.(?:local|localhost|internal)$/.test(host) || host.includes(':')) return false;
  const octets = host.split('.');
  if (octets.length !== 4 || octets.some(part => !/^\d+$/.test(part))) return true;
  const a = Number(octets[0]), b = Number(octets[1]);
  return a !== 0 && a !== 10 && a !== 127 && a < 224 && !(a === 169 && b === 254) &&
    !(a === 172 && b >= 16 && b <= 31) && !(a === 192 && (b === 168 || b === 0)) &&
    !(a === 100 && b >= 64 && b <= 127) && !(a === 198 && (b === 18 || b === 19));
}

export function youtubeVideoId(url: URL) {
  const parts = url.pathname.split('/').filter(Boolean);
  let id = '';
  if (url.hostname === 'youtu.be' && parts.length === 1) id = parts[0] || '';
  if (['www.youtube.com', 'm.youtube.com', 'youtube.com'].includes(url.hostname))
    id = url.pathname === '/watch' ? url.searchParams.get('v') || '' :
      parts.length === 2 && ['embed', 'shorts', 'live'].includes(parts[0] || '') ? parts[1] || '' : '';
  return /^[\w-]{11}$/.test(id) ? id : '';
}

// A local card can be rendered without sending a possible bearer credential to a preview endpoint.
export function linkPreviewPolicy(href: string): 'local' | 'none' | 'fallback' | 'fetch' {
  const url = new URL(href);
  if (readServerLink(href)) return 'local';
  const path = decoded(url.pathname).toLowerCase();
  const fragment = decoded(url.hash.slice(1)).toLowerCase();
  if (/^\/[A-Za-z0-9_-]{16}$/.test(decoded(url.pathname)) || fragment.startsWith('/i/') || fragment.includes('=') ||
      [path, fragment].some(value => value.split('/').some(part => serviceSegments.has(part))) ||
      [...url.searchParams.keys()].some(secretKey) || url.username || url.password || !publicHost(url.hostname)) return 'none';
  if (!['http:', 'https:'].includes(url.protocol)) return 'none';
  if (url.port || href.length > 8192) return 'fallback';
  if (youtubeVideoId(url)) return 'fetch';
  if (path.split('/').some(opaqueSegment)) return 'fallback';
  for (const [key, value] of url.searchParams) {
    const name = key.toLowerCase();
    if (trackingKeys.has(name) || name.startsWith('utm_')) continue;
    if (!publicQueryKeys.has(name) || !/^\d{1,20}$/.test(value) || url.searchParams.getAll(key).length !== 1) return 'fallback';
  }
  return 'fetch';
}

function compactText(value: string, limit: number) {
  return Array.from(value.replace(/[\u0000-\u001f\u007f\u202a-\u202e\u2066-\u2069]/g, '').replace(/\s+/g, ' ').trim()).slice(0, limit).join('');
}

export function fallbackLinkCard(href: string): LinkCard {
  const url = new URL(href);
  const siteName = compactText(url.hostname.toLowerCase().replace(/^www\./, ''), 80);
  let title = siteName;
  const parts = decoded(url.pathname).split('/').filter(Boolean);
  for (const candidate of parts.reverse()) {
    const part = candidate.replace(/(?:[-_]\d{6,}|\.[a-zA-Z]{2,5})$/, '');
    if (!part || /^\d{1,20}$/.test(part) || opaqueSegment(part)) continue;
    const readable = compactText(part.replace(/[-_]/g, ' '), 140);
    if (!readable) continue;
    title = readable.charAt(0).toUpperCase() + readable.slice(1);
    break;
  }
  return { title, siteName, fallback:true };
}

export function messagePreviewLinks(text: string) {
  const seen = new Set<string>();
  return linkParts(text).filter((part): part is {text:string;href:string} => {
    if (!part.href || linkPreviewPolicy(part.href) === 'none' || seen.has(part.href)) return false;
    seen.add(part.href);
    return true;
  }).slice(0, 4);
}

export function previewImageSource(image: string | undefined) {
  if (image && image.length <= 220 * 1024 && /^data:image\/(?:jpeg|png);base64,[A-Za-z0-9+/]+={0,2}$/.test(image)) return image;
}
