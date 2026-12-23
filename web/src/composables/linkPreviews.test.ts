import { expect, it } from 'vitest';
import { fallbackLinkCard, linkPreviewPolicy, messagePreviewLinks, previewImageSource, youtubeVideoId } from './linkPreviews';

it('preserves source links and previews several distinct public URLs', () => {
  const link = 'https://shop.example/cars/ford_focus_2018_97000_km_1234567890?context=opaque';
  expect(messagePreviewLinks(`${link} ${link} http://site.example/abc https://site.example/other www.site.example/next https://site.example/extra`)
    .map(part => part.href)).toEqual([link, 'http://site.example/abc', 'https://site.example/other', 'https://www.site.example/next']);
  expect(fallbackLinkCard(link)).toEqual({title:'Ford focus 2018 97000 km',siteName:'shop.example',fallback:true});
});

it('protects private and credential routes, never requests malformed invitation candidates', () => {
  expect(linkPreviewPolicy('https://server.example:8443/AbCdEf0123456789')).toBe('local');
  expect(linkPreviewPolicy('https://server.example/AbCdEf0123456789?x=1')).toBe('none');
  expect(linkPreviewPolicy('https://server.example/#/invite/legacy-invite-token')).toBe('local');
  for (const link of ['https://site.example/reset-password/abc','https://site.example/?session_token=abc','https://site.example/#/connect/abc','http://127.0.0.1/item']) {
    expect(linkPreviewPolicy(link)).toBe('none');
  }
  expect(linkPreviewPolicy('https://shop.example/cars/abc?context=opaque')).toBe('fetch');
  expect(linkPreviewPolicy('https://shop.example/cars/abc?private_context=opaque')).toBe('fallback');
  expect(linkPreviewPolicy('http://shop.example/product?id=42')).toBe('fetch');
  expect(linkPreviewPolicy('https://shop.example:8443/product')).toBe('fallback');
  expect(linkPreviewPolicy('https://shop.example/0123456789abcdef0123456789abcdef')).toBe('fallback');
  expect(fallbackLinkCard('https://shop.example/0123456789abcdef0123456789abcdef').title).toBe('shop.example');
  expect(youtubeVideoId(new URL('https://youtu.be/AbCdEf01234?si=tracking'))).toBe('AbCdEf01234');
});

it('renders only bounded inline preview images from the API', () => {
  expect(previewImageSource('https://other.example/image.jpg')).toBeUndefined();
  expect(previewImageSource('data:image/svg+xml;base64,AAAA')).toBeUndefined();
  expect(previewImageSource('data:image/jpeg;base64,AAAA')).toBe('data:image/jpeg;base64,AAAA');
  expect(previewImageSource('data:image/jpeg;base64,'+'A'.repeat(220*1024))).toBeUndefined();
});
