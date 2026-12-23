import { readFileSync, readdirSync } from 'node:fs';
import { join } from 'node:path';
import { createHash } from 'node:crypto';

// Approved camera photograph. Update only with an explicitly approved asset change.
const preview = 'effects/room-preview.png';
const digest = '71f7b6434bcae4846ee3055ea2c93500db457d3f07eba79a8082f0d66e606cf5';
// LANCZOS reductions of both adjoining halves of the approved original, WebP quality 88.
const derivatives = {
  'room-preview-1x': '05ff0070005bb73b8ae6ec21afce998c7c761ff3a0e224734e39f8162bc086e1',
  'room-preview-2x': '4e87d410513cfd8feeec49af37c4cee0f2b168bbaf47bf407139f5f35dd5f763',
  'room-preview-3x': 'ea2f7e07b6b4e4a9ced984b31bfffc080acdd4acc0c7aa273e7b5fb26f445e8d',
};
export function checkUIAssets(root, built = false) {
  const directory = join(root, 'web', built ? 'dist' : 'public');
  const actual = createHash('sha256')
    .update(readFileSync(join(directory, preview)))
    .digest('hex');
  if (actual !== digest) throw Error(`Approved camera photograph changed: ${directory}/${preview}`);
  const style = built
    ? readdirSync(join(directory, 'assets'))
        .filter((n) => n.endsWith('.css'))
        .map((n) => readFileSync(join(directory, 'assets', n), 'utf8'))
        .join('\n')
    : readFileSync(join(root, 'web/src/components/EffectPicker.vue'), 'utf8');
  if (!style.includes('/' + preview) || style.includes('/effects/room-preview.svg')) {
    throw Error('Camera effects must reference the approved photograph, not a substitute.');
  }
  for (const [name, hash] of Object.entries(derivatives)) {
    const file = built
      ? readdirSync(join(directory, 'assets')).find((file) => file.startsWith(name + '-') && file.endsWith('.webp'))
      : name + '.webp';
    const assetDirectory = built ? join(directory, 'assets') : join(root, 'web/src/assets/effects');
    if (!file || !style.includes(file) || createHash('sha256').update(readFileSync(join(assetDirectory, file))).digest('hex') !== hash) {
      throw Error('Approved camera derivative missing or changed: ' + name);
    }
  }
  console.log(`Approved UI assets verified (${built ? 'built' : 'source'}).`);
}
