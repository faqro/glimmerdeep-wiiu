// Renders the 8 hand-authored DLC skin sheets (96x24, 6 frames of 16x24) from the Phaser repo's
// customSkinArt.ts exactly like PixelArtGenerator.buildCustomSkinSheet, without Electron/Phaser.
// Writes _tmp/raw_sprites/player_<id>.png and adds them to manifest.json when that file exists, so
// pack_wii_assets.py can pack them (extract_phaser_assets.mjs already emits them when the Phaser repo has the skins).
import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import { createRequire } from 'node:module';

const require = createRequire(import.meta.url);
const rootDir = path.resolve(import.meta.dirname, '..');
const phaserRoot = path.resolve(rootDir, '..', 'glimmerdeep');
const { rolldown } = require(path.join(phaserRoot, 'node_modules', 'rolldown'));

const tmpDir = path.join(rootDir, '_tmp', 'extractor');
const outDir = path.join(rootDir, '_tmp', 'raw_sprites');
fs.mkdirSync(tmpDir, { recursive: true });
fs.mkdirSync(outDir, { recursive: true });

const bundle = await rolldown({
  input: path.join(phaserRoot, 'src', 'assets', 'customSkinArt.ts'),
});
await bundle.write({ file: path.join(tmpDir, 'custom_skins.cjs'), format: 'cjs' });
await bundle.close();
const { CUSTOM_SKINS } = require(path.join(tmpDir, 'custom_skins.cjs'));

const FW = 16;
const FH = 24;
const OUTLINE = '#100d24';

const hex = (h) => [parseInt(h.slice(1, 3), 16), parseInt(h.slice(3, 5), 16), parseInt(h.slice(5, 7), 16)];

function buildSheet(art) {
  const W = FW * 6;
  const rgba = Buffer.alloc(W * FH * 4);
  const px = (x, y, color, w = 1, h = 1) => {
    const [r, g, b] = hex(color);
    for (let yy = y; yy < y + h; yy++) {
      for (let xx = x; xx < x + w; xx++) {
        if (xx < 0 || xx >= W || yy < 0 || yy >= FH) continue;
        const o = (yy * W + xx) * 4;
        rgba[o] = r; rgba[o + 1] = g; rgba[o + 2] = b; rgba[o + 3] = 255;
      }
    }
  };
  const drawGrid = (ox, oy, rows) => {
    rows.forEach((row, y) => {
      for (let x = 0; x < row.length; x++) {
        const ch = row[x];
        if (ch !== '.' && art.pal[ch]) px(ox + x, oy + y, art.pal[ch]);
      }
    });
  };

  const drawFrame = (frameIdx, bobY, legOffset, squash, downed) => {
    const ox = frameIdx * FW;
    if (downed) {
      px(ox + 2, 16, OUTLINE, 12, 6);
      px(ox + 3, 17, art.downedBody, 6, 4);
      px(ox + 9, 17, art.downedSkin, 4, 4);
      px(ox + 10, 18, OUTLINE, 1, 1);
      px(ox + 12, 18, OUTLINE, 1, 1);
      px(ox + 5, 13, '#ffe066', 2, 1);
      px(ox + 10, 12, '#ffe066', 2, 1);
      return;
    }
    const y = 3 + bobY + (squash ? 2 : 0);
    const body = squash ? art.body.filter((_, i) => i !== 3) : art.body;
    drawGrid(ox, y, art.head);
    drawGrid(ox, y + 12, body);
    const fy = y + 12 + body.length;
    const fwid = art.footW ?? 3;
    px(ox + (art.footL ?? 4) + legOffset, fy, art.foot, fwid, 2);
    px(ox + (art.footR ?? 9) - legOffset, fy, art.foot, fwid, 2);
  };

  drawFrame(0, 0, 0, false, false);
  drawFrame(1, 1, 0, false, false);
  drawFrame(2, 0, -1, false, false);
  drawFrame(3, 1, 1, false, false);
  drawFrame(4, 0, 0, true, false);
  drawFrame(5, 0, 0, false, true);
  return { W, rgba };
}

function crc32(b) {
  let crc = 0xffffffff;
  for (let n = 0; n < b.length; n++) {
    let c = (crc ^ b[n]) & 0xff;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    crc = (crc >>> 8) ^ c;
  }
  return (crc ^ 0xffffffff) >>> 0;
}

function chunk(type, data) {
  const len = Buffer.alloc(4);
  len.writeUInt32BE(data.length);
  const t = Buffer.from(type);
  const c = Buffer.alloc(4);
  c.writeUInt32BE(crc32(Buffer.concat([t, data])));
  return Buffer.concat([len, t, data, c]);
}

function encodePng(w, h, rgba) {
  const raw = Buffer.alloc((w * 4 + 1) * h);
  for (let y = 0; y < h; y++) {
    rgba.copy(raw, y * (w * 4 + 1) + 1, y * w * 4, (y + 1) * w * 4);
  }
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(w, 0);
  ihdr.writeUInt32BE(h, 4);
  ihdr[8] = 8;
  ihdr[9] = 6;
  return Buffer.concat([
    Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
    chunk('IHDR', ihdr),
    chunk('IDAT', zlib.deflateSync(raw)),
    chunk('IEND', Buffer.alloc(0)),
  ]);
}

const manifestPath = path.join(outDir, 'manifest.json');
const manifest = fs.existsSync(manifestPath) ? JSON.parse(fs.readFileSync(manifestPath, 'utf8')) : null;

for (const [id, art] of Object.entries(CUSTOM_SKINS)) {
  const key = `player_${id}`;
  const { W, rgba } = buildSheet(art);
  fs.writeFileSync(path.join(outDir, `${key}.png`), encodePng(W, FH, rgba));
  if (manifest) {
    const entry = {
      key,
      w: W,
      h: FH,
      frames: Array.from({ length: 6 }, (_, i) => ({ name: String(i), x: i * FW, y: 0, w: FW, h: FH })),
    };
    const idx = manifest.findIndex((e) => e.key === key);
    if (idx >= 0) manifest[idx] = entry;
    else manifest.push(entry);
  }
}
if (manifest) fs.writeFileSync(manifestPath, JSON.stringify(manifest, null, 2));
console.log(`Wrote ${Object.keys(CUSTOM_SKINS).length} skin sheets to ${outDir}${manifest ? ' (manifest updated)' : ''}`);
