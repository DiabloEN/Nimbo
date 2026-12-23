import { describe, expect, it } from 'vitest';
import { CALL_GALLERY_GAP, fillParticipantGallery, fitGallery } from './callGallery';

describe('call gallery', () => {
  it('fills the available height for a single person without a maximum width', () => {
    expect(fitGallery(1400, 600, 1)).toMatchObject({ columns: 1, rows: 1, tile: 1066.625 });
  });

  it('uses the widest possible equal tiles and fits all rows', () => {
    for (const [width, height] of [
      [1200, 650],
      [320, 450],
      [320, 90],
      [1900, 850],
      [620, 250],
    ]) {
      for (const count of [1, 2, 3, 5, 9, 25, 100]) {
        const layout = fitGallery(width, height, count);
        expect(layout.tile).toBeGreaterThan(0);
        expect(layout.line).toBeLessThanOrEqual(width);
        expect(layout.tileHeight).toBeLessThanOrEqual(layout.tile);
        expect(layout.tileHeight + 1 / 16).toBeGreaterThanOrEqual((layout.tile * 9) / 16);
        expect(
          layout.rows * layout.tileHeight + (layout.rows - 1) * layout.gap,
        ).toBeLessThanOrEqual(height);
        for (let cols = 1; cols <= count; cols++) {
          const rows = Math.ceil(count / cols);
          const possible = Math.min(
            (width - (cols - 1) * layout.gap) / cols,
            (((height - (rows - 1) * layout.gap) / rows) * 16) / 9,
          );
          expect(layout.tile + 1 / 16).toBeGreaterThanOrEqual(possible);
        }
      }
    }
  });

  it('fills the stage for a solo participant or a two by two grid', () => {
    expect(fitGallery(828, 740, 1)).toMatchObject({ tile: 828, tileHeight: 740 });
    expect(fitGallery(828, 740, 4)).toMatchObject({ tile: 410, tileHeight: 366 });
  });
  it('takes no space in an empty or hidden gallery', () => {
    expect(fitGallery(0, 500, 9).tile).toBe(0);
    expect(fitGallery(500, 500, 0).rows).toBe(0);
  });

  it('fills both edges of the regular participant scene without a square or 16:9 cap', () => {
    const sizes: [number, number][] = [[328, 694], [580, 697], [1142, 860], [1200, 250]];
    for (const [width, height] of sizes) {
      for (const count of [1, 2, 3, 4, 9, 25, 100]) {
        const layout = fillParticipantGallery(width, height, count);
        const fitted = fitGallery(width, height, count);
        expect(layout.columns).toBe(fitted.columns);
        expect(layout.rows).toBe(fitted.rows);
        expect(layout.line).toBeLessThanOrEqual(width);
        expect(width - layout.line).toBeLessThan(layout.columns / 16 + 1e-6);
        const filledHeight = layout.rows * layout.tileHeight + (layout.rows - 1) * layout.gap;
        expect(filledHeight).toBeLessThanOrEqual(height);
        expect(height - filledHeight).toBeLessThan(layout.rows / 16 + 1e-6);
      }
    }
    expect(fillParticipantGallery(328, 694, 1)).toMatchObject({ tile: 328, tileHeight: 694 });
    expect(fillParticipantGallery(1400, 600, 1)).toMatchObject({ tile: 1400, tileHeight: 600 });
  });

  it('uses the same eight-pixel gap for all rows and columns where space permits', () => {
    expect(CALL_GALLERY_GAP).toBe(8);
    for (const width of [1132, 888]) {
      expect(fillParticipantGallery(width, 810, 2)).toMatchObject({ rows: 2, columns: 1, gap: 8 });
      expect(fillParticipantGallery(width, 450, 2)).toMatchObject({ rows: 1, columns: 2, gap: 8 });
      expect(fillParticipantGallery(width, 810, 4)).toMatchObject({ rows: 2, columns: 2, gap: 8 });
    }
    expect(fitGallery(180, 160, 100).gap).toBe(8);
    const tiny = fitGallery(20, 20, 100);
    expect(tiny.gap).toBeLessThan(8);
    expect(tiny.tile).toBeGreaterThan(0);
  });
});
