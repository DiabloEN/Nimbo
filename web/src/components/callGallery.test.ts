import { describe, expect, it } from 'vitest';
import { fitGallery } from './callGallery';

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
    expect(fitGallery(828, 740, 4)).toMatchObject({ tile: 407, tileHeight: 363 });
  });
  it('takes no space in an empty or hidden gallery', () => {
    expect(fitGallery(0, 500, 9).tile).toBe(0);
    expect(fitGallery(500, 500, 0).rows).toBe(0);
  });
});
