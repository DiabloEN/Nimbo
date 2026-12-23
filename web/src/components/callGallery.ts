const aspectRatio = 16 / 9;
export const CALL_GALLERY_GAP = 8;

export function fitGallery(width: number, height: number, count: number) {
  if (width <= 0 || height <= 0 || count <= 0)
    return { columns: 1, rows: 0, tile: 0, gap: 0, line: 0, tileHeight: 0 };

  // Keep the agreed spacing unless the available area cannot hold even one
  // positive-size tile per participant with that gap.
  const columnsWithGap = Math.floor((width + CALL_GALLERY_GAP) / (CALL_GALLERY_GAP + 1 / 16));
  const rowsWithGap = Math.floor((height + CALL_GALLERY_GAP) / (CALL_GALLERY_GAP + 1 / 16));
  const gap = columnsWithGap * rowsWithGap >= count
    ? CALL_GALLERY_GAP
    : Math.floor(
        Math.min(CALL_GALLERY_GAP, Math.min(width, height) / Math.max(1, Math.sqrt(count) * 3)) * 16,
      ) / 16;
  let best = 0;
  let columns = 1;
  for (let candidate = 1; candidate <= count; candidate++) {
    const rows = Math.ceil(count / candidate);
    const tile = Math.min(
      (width - (candidate - 1) * gap) / candidate,
      ((height - (rows - 1) * gap) / rows) * aspectRatio,
    );
    if (tile > best) {
      best = tile;
      columns = candidate;
    }
  }

  // Round down to avoid a flex row wrapping at fractional device-pixel widths.
  const tile = Math.floor(best * 16) / 16;
  const rows = Math.ceil(count / columns);
  // Use spare vertical space up to a square without narrowing a 16:9 video.
  const tileHeight = Math.min(tile, Math.floor(((height - (rows - 1) * gap) / rows) * 16) / 16);
  return {
    columns,
    rows,
    tileHeight,
    tile,
    gap,
    line: columns * tile + (columns - 1) * gap,
  };
}

// A regular participant scene already has its outer spacing. Keep the fitted
// column/row arrangement, but extend its card backgrounds to those boundaries.
export function fillParticipantGallery(width: number, height: number, count: number) {
  const layout = fitGallery(width, height, count);
  if (!layout.tile) return layout;
  const tile = Math.floor(((width - (layout.columns - 1) * layout.gap) / layout.columns) * 16) / 16;
  const tileHeight = Math.floor(((height - (layout.rows - 1) * layout.gap) / layout.rows) * 16) / 16;
  return {
    ...layout,
    tile,
    tileHeight,
    line: layout.columns * tile + (layout.columns - 1) * layout.gap,
  };
}
