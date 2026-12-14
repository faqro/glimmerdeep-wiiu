import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { createRequire } from 'node:module';

const require = createRequire(import.meta.url);
const rootDir = path.resolve(import.meta.dirname, '..');
const phaserRoot = path.resolve(rootDir, '..', 'glimmerdeep');
const { rolldown } = require(path.join(phaserRoot, 'node_modules', 'rolldown'));
const electronExe = path.join(phaserRoot, 'node_modules', 'electron', 'dist', 'electron.exe');

const tmpDir = path.join(rootDir, '_tmp', 'extractor');
const outDir = path.join(rootDir, '_tmp', 'raw_sprites');
fs.mkdirSync(tmpDir, { recursive: true });
fs.mkdirSync(outDir, { recursive: true });

const entryTs = path.join(tmpDir, 'entry.ts');
fs.writeFileSync(
  entryTs,
  `
export { PixelArtGenerator } from ${JSON.stringify(path.join(phaserRoot, 'src', 'assets', 'PixelArtGenerator.ts'))};
export { registerPixelFont } from ${JSON.stringify(path.join(phaserRoot, 'src', 'assets', 'PixelFont.ts'))};
`,
  'utf8'
);

const bundle = await rolldown({
  input: entryTs,
  external: ['phaser'],
  // The Phaser sources read build flags from import.meta.env, which does not exist in this bundle
  transform: { define: {
    'import.meta.env.VITE_KAIOS': '"false"',
    'import.meta.env.VITE_MOBILE': '"false"',
    'import.meta.env.VITE_ANDROID_TV': '"false"',
    'import.meta.env.VITE_DESKTOP': '"false"',
  } },
});
await bundle.write({
  file: path.join(tmpDir, 'bundle.js'),
  format: 'cjs',
});
await bundle.close();

// Create mock 'phaser' module for CommonJS require in Electron renderer
fs.mkdirSync(path.join(tmpDir, 'node_modules', 'phaser'), { recursive: true });
fs.writeFileSync(
  path.join(tmpDir, 'node_modules', 'phaser', 'index.js'),
  `
module.exports = {
  Textures: { FilterMode: { NEAREST: 0, LINEAR: 1 } },
  GameObjects: {
    RetroFont: {
      Parse: function(_scene, cfg) { return cfg; }
    }
  }
};
`,
  'utf8'
);

const splashWebpPath = path.join(phaserRoot, 'src', 'assets', 'splash-tv.webp').replace(/\\/g, '/');

const htmlContent = `<!DOCTYPE html>
<html><head><meta charset="utf-8"></head><body>
<script>
const fs = require('fs');
const path = require('path');
const outDir = ${JSON.stringify(outDir)};

const textures = new Map();
const mockScene = {
  textures: {
    exists(key) { return textures.has(key); },
    remove(key) { textures.delete(key); },
    createCanvas(key, w, h) {
      const canvas = document.createElement('canvas');
      canvas.width = w;
      canvas.height = h;
      const frames = [];
      const tex = {
        canvas,
        w,
        h,
        frames,
        setFilter() {},
        getSourceImage() { return canvas; },
        refresh() {},
        add(name, _sourceIdx, x, y, fw, fh) {
          frames.push({ name: String(name), x, y, w: fw, h: fh });
        }
      };
      textures.set(key, tex);
      return tex;
    }
  },
  cache: {
    bitmapFont: {
      add() {}
    }
  }
};

function drawMiniGlyph(ctx, ch, ox, oy, color) {
  const G = {
    A: ['.#.','#.#','###','#.#','#.#'],
    B: ['##.','#.#','##.','#.#','##.'],
    C: ['.##','#..','#..','#..','.##'],
    D: ['##.','#.#','#.#','#.#','##.'],
    E: ['###','#..','##.','#..','###'],
    G: ['.##','#..','#.#','#.#','.##'],
    L: ['#..','#..','#..','#..','###'],
    N: ['#.#','###','###','#.#','#.#'],
    P: ['##.','#.#','##.','#..','#..'],
    R: ['##.','#.#','##.','#.#','#.#'],
    S: ['.##','#..','.#.','..#','##.'],
    T: ['###','.#.','.#.','.#.','.#.'],
    U: ['#.#','#.#','#.#','#.#','###'],
    X: ['#.#','#.#','.#.','#.#','#.#'],
    Y: ['#.#','#.#','.#.','.#.','.#.'],
    Z: ['###','..#','.#.','#..','###'],
    '1': ['.#.','##.','.#.','.#.','###'],
    '2': ['##.','..#','.#.','#..','###'],
    '+': ['...','.#.','###','.#.','...'],
    '-': ['...','...','###','...','...'],
  };
  const g = G[ch];
  if (!g) return;
  ctx.fillStyle = color;
  for (let y = 0; y < 5; y++) {
    for (let x = 0; x < 3; x++) {
      if (g[y][x] === '#') ctx.fillRect(ox + x, oy + y, 1, 1);
    }
  }
}

function makeWiiIcons() {
  const makeCircle = (key, label, bg, border, fg = '#100d24', sz = 11) => {
    const tex = mockScene.textures.createCanvas(key, sz, sz);
    const ctx = tex.canvas.getContext('2d');
    ctx.fillStyle = '#100d24';
    ctx.fillRect(2, 0, sz - 4, sz);
    ctx.fillRect(0, 2, sz, sz - 4);
    ctx.fillRect(1, 1, sz - 2, sz - 2);
    ctx.fillStyle = border;
    ctx.fillRect(2, 1, sz - 4, sz - 2);
    ctx.fillRect(1, 2, sz - 2, sz - 4);
    ctx.fillStyle = bg;
    ctx.fillRect(2, 2, sz - 4, sz - 4);
    const ox = Math.floor((sz - label.length * 4 + 1) / 2);
    const oy = Math.floor((sz - 5) / 2);
    for (let i = 0; i < label.length; i++) drawMiniGlyph(ctx, label[i], ox + i * 4, oy, fg);
  };
  const makePill = (key, label, bg, fg, w = 15, h = 11) => {
    const tex = mockScene.textures.createCanvas(key, w, h);
    const ctx = tex.canvas.getContext('2d');
    ctx.fillStyle = '#100d24';
    ctx.fillRect(1, 0, w - 2, h);
    ctx.fillRect(0, 1, w, h - 2);
    ctx.fillStyle = '#6c5bb3';
    ctx.fillRect(1, 1, w - 2, h - 2);
    ctx.fillStyle = bg;
    ctx.fillRect(2, 2, w - 4, h - 4);
    const ox = Math.floor((w - label.length * 4 + 1) / 2);
    const oy = Math.floor((h - 5) / 2);
    for (let i = 0; i < label.length; i++) drawMiniGlyph(ctx, label[i], ox + i * 4, oy, fg);
  };
  const makeStick = (key, label, ringCol) => {
    const tex = mockScene.textures.createCanvas(key, 12, 12);
    const ctx = tex.canvas.getContext('2d');
    ctx.fillStyle = '#100d24';
    ctx.fillRect(2, 0, 8, 12);
    ctx.fillRect(0, 2, 12, 8);
    ctx.fillRect(1, 1, 10, 10);
    ctx.fillStyle = ringCol;
    ctx.fillRect(2, 1, 8, 10);
    ctx.fillRect(1, 2, 10, 8);
    ctx.fillStyle = '#261f47';
    ctx.fillRect(2, 2, 8, 8);
    drawMiniGlyph(ctx, label, 5, 4, '#ffffff');
  };

  // Wiimote + Nunchuk icons
  makeCircle('wii_a', 'A', '#e0f2fe', '#6ef3ff', '#100d24', 11);
  makePill('wii_b', 'B', '#334155', '#ffffff', 11, 11);
  makePill('wii_z', 'Z', '#2e2459', '#ffe066', 13, 11);
  makeCircle('wii_c', 'C', '#261f47', '#f49ac1', '#f49ac1', 11);
  makeCircle('wii_1', '1', '#1b1736', '#b8a1ff', '#ffffff', 11);
  makeCircle('wii_2', '2', '#1b1736', '#b8a1ff', '#ffffff', 11);
  makeCircle('wii_plus', '+', '#1b1736', '#66ffd9', '#66ffd9', 11);
  makeCircle('wii_minus', '-', '#1b1736', '#66ffd9', '#66ffd9', 11);
  makeStick('wii_nun_stick', 'N', '#ffe066');

  // Classic Controller icons
  makeCircle('cc_a', 'A', '#ff5d8f', '#fda4af', '#100d24', 11);
  makeCircle('cc_b', 'B', '#4ade80', '#86efac', '#100d24', 11);
  makeCircle('cc_x', 'X', '#ffe066', '#fef08a', '#100d24', 11);
  makeCircle('cc_y', 'Y', '#6ef3ff', '#bae6fd', '#100d24', 11);
  makePill('cc_l', 'L', '#261f47', '#b8a1ff', 13, 11);
  makePill('cc_r', 'R', '#261f47', '#b8a1ff', 13, 11);
  makePill('cc_zl', 'ZL', '#2e2459', '#66ffd9', 15, 11);
  makePill('cc_zr', 'ZR', '#2e2459', '#ffe066', 15, 11);
  makeCircle('cc_plus', '+', '#1b1736', '#f49ac1', '#f49ac1', 11);
  makeCircle('cc_minus', '-', '#1b1736', '#9d8ce0', '#9d8ce0', 11);

  // GameCube Controller icons
  makeCircle('gc_a', 'A', '#4ade80', '#86efac', '#100d24', 11);
  makeCircle('gc_b', 'B', '#ff5d8f', '#fda4af', '#100d24', 11);
  makePill('gc_x', 'X', '#94a3b8', '#100d24', 11, 11);
  makePill('gc_y', 'Y', '#94a3b8', '#100d24', 11, 11);
  makePill('gc_z', 'Z', '#6366f1', '#ffffff', 13, 11);
  makePill('gc_l', 'L', '#261f47', '#b8a1ff', 13, 11);
  makePill('gc_r', 'R', '#261f47', '#b8a1ff', 13, 11);
  makeCircle('gc_start', 'S', '#1b1736', '#f49ac1', '#ffffff', 11);
  makeStick('gc_cs', 'C', '#ffe066');

  // Wii IR pointer hand/star cursor (14x14)
  {
    const tex = mockScene.textures.createCanvas('wii_pointer', 14, 14);
    const ctx = tex.canvas.getContext('2d');
    const rows = [
      '.oo...........',
      '.oWo..........',
      '.oWWo.........',
      '.oWWWo........',
      '.oWWWWo.......',
      '.oWWWWWo......',
      '.oWWWWWWo.....',
      '.oWWWWWWWo....',
      '.oWWWWoooo....',
      '.oWWoWo.......',
      '.oWo.oWo......',
      '.oo..oWWo.....',
      '......oo......',
      '..............',
    ];
    for (let y = 0; y < 14; y++) {
      for (let x = 0; x < 14; x++) {
        const c = rows[y][x];
        if (c === 'o') { ctx.fillStyle = '#100d24'; ctx.fillRect(x, y, 1, 1); }
        else if (c === 'W') { ctx.fillStyle = '#6ef3ff'; ctx.fillRect(x, y, 1, 1); }
      }
    }
    // Inner highlight
    ctx.fillStyle = '#ffffff';
    ctx.fillRect(2, 2, 1, 5);
    ctx.fillRect(3, 4, 2, 3);
  }
}

async function run() {
  const { PixelArtGenerator, registerPixelFont } = require('./bundle.js');

  const gen = new PixelArtGenerator(mockScene);
  gen.generateAll();
  registerPixelFont(mockScene);
  makeWiiIcons();

  // Also load splash-tv.webp into a 480x270 canvas
  await new Promise((resolve, reject) => {
    const img = new Image();
    img.onload = () => {
      const tex = mockScene.textures.createCanvas('menu_splash', 480, 270);
      const ctx = tex.canvas.getContext('2d');
      ctx.drawImage(img, 0, 0, 480, 270);
      resolve();
    };
    img.onerror = reject;
    img.src = 'file:///${splashWebpPath}';
  });

  const manifest = [];
  for (const [key, tex] of textures.entries()) {
    const dataUrl = tex.canvas.toDataURL('image/png');
    const b64 = dataUrl.replace(/^data:image\\/png;base64,/, '');
    fs.writeFileSync(path.join(outDir, key + '.png'), Buffer.from(b64, 'base64'));
    manifest.push({
      key,
      w: tex.w,
      h: tex.h,
      frames: tex.frames,
    });
  }
  fs.writeFileSync(path.join(outDir, 'manifest.json'), JSON.stringify(manifest, null, 2));
  const { ipcRenderer } = require('electron');
  ipcRenderer.send('done', manifest.length);
}

run().catch((err) => {
  const { ipcRenderer } = require('electron');
  ipcRenderer.send('fail', String(err && err.stack || err));
});
</script>
</body></html>`;

fs.writeFileSync(path.join(tmpDir, 'index.html'), htmlContent, 'utf8');

const mainJs = `
const { app, BrowserWindow, ipcMain } = require('electron');
const path = require('path');

app.disableHardwareAcceleration();
app.whenReady().then(() => {
  const win = new BrowserWindow({
    show: false,
    webPreferences: {
      nodeIntegration: true,
      contextIsolation: false,
    },
  });
  ipcMain.once('done', (_ev, count) => {
    console.log('Extracted', count, 'textures');
    app.exit(0);
  });
  ipcMain.once('fail', (_ev, msg) => {
    console.error('Extraction failed:', msg);
    app.exit(1);
  });
  win.loadFile(path.join(__dirname, 'index.html'));
});
`;

fs.writeFileSync(path.join(tmpDir, 'main.js'), mainJs, 'utf8');

execFileSync(electronExe, [path.join(tmpDir, 'main.js')], { stdio: 'inherit' });
