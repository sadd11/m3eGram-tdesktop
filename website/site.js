const pluginsIcon = document.querySelector('#plugins-icon');
const pluginsEgg = document.querySelector('#plugins-egg');
let pluginsClicks = 0;

pluginsIcon.addEventListener('click', () => {
  pluginsClicks += 1;
  if (pluginsClicks === 20) {
    pluginsClicks = 0;
    pluginsEgg.querySelector('img').src = 'https://i.ibb.co/m10J9Dc/image.png';
    pluginsEgg.showModal();
  }
});

const demo = document.querySelector('#demo');
const glassToggle = document.querySelector('#glass-toggle');

glassToggle.addEventListener('click', () => {
  const active = glassToggle.getAttribute('aria-checked') !== 'true';
  glassToggle.setAttribute('aria-checked', String(active));
  demo.dataset.glass = active ? 'on' : 'off';
  requestLensRender();
});

for (const input of demo.querySelectorAll('input[name="palette"]')) {
  input.addEventListener('change', () => {
    if (input.checked) {
      demo.dataset.palette = input.value;
      requestLensRender();
    }
  });
}

const repository = 'wafuv/WafGram';

async function updateBuildLink(link) {
  const workflow = link.dataset.workflow;
  const api = 'https://api.github.com/repos/' + repository;
  try {
    const runs = await fetch(api + '/actions/workflows/' + workflow
      + '/runs?branch=main&status=success&per_page=5');
    if (!runs.ok) {
      return;
    }
    const { workflow_runs: completed } = await runs.json();
    for (const run of completed) {
      const result = await fetch(api + '/actions/runs/' + run.id + '/artifacts');
      if (!result.ok) {
        return;
      }
      const { artifacts } = await result.json();
      if (artifacts.some(artifact => !artifact.expired)) {
        link.href = 'https://github.com/' + repository + '/actions/runs/' + run.id;
        return;
      }
    }
  } catch {
    // Keep the link to the full workflow history when the API is unavailable.
  }
}

async function updateDownloadLinks() {
  const links = [...document.querySelectorAll('[data-release-asset]')];
  try {
    const result = await fetch('https://api.github.com/repos/' + repository + '/releases/latest');
    if (result.ok) {
      const { assets } = await result.json();
      const available = new Set(assets.filter(asset => asset.state === 'uploaded').map(asset => asset.name));
      if (links.every(link => available.has(link.dataset.releaseAsset))) {
        const release = 'https://github.com/' + repository + '/releases/latest';
        for (const link of links) {
          link.href = release + '/download/' + link.dataset.releaseAsset;
          link.querySelector('.platform-action').textContent = 'Download';
        }
        document.querySelector('#download-help').textContent = 'Choose the package for your platform.';
        const history = document.querySelector('#download-history');
        history.href = release;
        history.textContent = 'View release';
        return;
      }
    }
  } catch {
    // Leave the workflow links available if the release lookup fails.
  }

  for (const link of links) {
    updateBuildLink(link);
  }
}

updateDownloadLinks();

const wall = demo.querySelector('.preview-wallpaper');
const wallCanvas = demo.querySelector('.wallpaper-art');
const lenses = [...demo.querySelectorAll('.lens')];
const wallpaperShift = { x: 0, y: 0 };
let wallpaperDrag = null;
let lensFrame = 0;

function sizeCanvas(canvas, width, height) {
  if (canvas.width !== width || canvas.height !== height) {
    canvas.width = width;
    canvas.height = height;
  }
}

let wallpaperPattern;

function buildWallpaperTile(width, height, [shadow, paper, light]) {
  const tile = document.createElement('canvas');
  sizeCanvas(tile, width, height);
  const ctx = tile.getContext('2d');
  const gradient = ctx.createLinearGradient(0, 0, width, 0);
  for (const [position, color] of [[0, shadow], [.25, paper], [.5, light], [.75, paper], [1, shadow]]) {
    gradient.addColorStop(position, color);
  }
  ctx.fillStyle = gradient;
  ctx.fillRect(0, 0, width, height);

  const tint = ctx.createLinearGradient(0, 0, 0, height);
  tint.addColorStop(0, '#243d6400');
  tint.addColorStop(.5, '#243d6438');
  tint.addColorStop(1, '#243d6400');
  ctx.fillStyle = tint;
  ctx.fillRect(0, 0, width, height);

  // Twelve rows preserve both the alternating colors and every third thick stroke.
  const rows = 12;
  const segments = 120;
  for (let row = -3; row <= rows + 3; row++) {
    ctx.beginPath();
    for (let step = -1; step <= segments + 1; step++) {
      const x = step / segments;
      const phase = x * Math.PI * 2;
      const wave = .12 * Math.sin(phase) + .035 * Math.sin(2 * phase);
      const y = (row / rows + wave) * height;
      if (step === -1) {
        ctx.moveTo(x * width, y);
      } else {
        ctx.lineTo(x * width, y);
      }
    }
    ctx.lineWidth = height * (row % 3 === 0 ? .018 : .0045);
    ctx.strokeStyle = row % 2 === 0 ? '#ffffff87' : '#263e6856';
    ctx.stroke();
  }
  return tile;
}

function paintWallpaper(ctx, width, height, palette, density) {
  const colors = ['--paper-shadow', '--paper', '--paper-light']
    .map(name => palette.getPropertyValue(name).trim());
  const tileWidth = width * 2;
  const tileHeight = height * 2;
  const key = [tileWidth, tileHeight, ...colors].join('/');
  if (wallpaperPattern?.key !== key) {
    wallpaperPattern = {
      key,
      fill: ctx.createPattern(buildWallpaperTile(tileWidth, tileHeight, colors), 'repeat'),
    };
  }

  // Wrap the drawing phase while the drag position continues across tile boundaries.
  const x = wallpaperShift.x * density % tileWidth;
  const y = wallpaperShift.y * density % tileHeight;
  ctx.save();
  ctx.translate(x, y);
  ctx.fillStyle = wallpaperPattern.fill;
  ctx.fillRect(-x, -y, width, height);
  ctx.restore();
}

function paintLens(lens, wallpaper, wallWidth, wallHeight, wallRect, density) {
  const rect = lens.getBoundingClientRect();
  const width = Math.max(1, Math.round(rect.width * density));
  const height = Math.max(1, Math.round(rect.height * density));
  sizeCanvas(lens, width, height);
  const ctx = lens.getContext('2d');
  const output = ctx.createImageData(width, height);
  const sourceX = (rect.left - wallRect.left) * density;
  const sourceY = (rect.top - wallRect.top) * density;
  const radius = Math.min(19 * density, width / 2, height / 2);
  const inset = 9 * density;
  const outgoing = lens.parentElement.classList.contains('outgoing');
  const tint = outgoing ? [235, 244, 255] : [12, 24, 50];
  const tintAmount = outgoing ? .5 : .57;

  const sample = (x, y, channel) => {
    const px = Math.min(wallWidth - 1, Math.max(0, Math.round(x)));
    const py = Math.min(wallHeight - 1, Math.max(0, Math.round(y)));
    return wallpaper[(py * wallWidth + px) * 4 + channel];
  };

  for (let y = 0; y < height; y++) {
    for (let x = 0; x < width; x++) {
      // The signed distance to the rounded rim gives an outward surface normal.
      const dx = x - Math.max(radius, Math.min(width - radius, x));
      const dy = y - Math.max(radius, Math.min(height - radius, y));
      const length = Math.hypot(dx, dy);
      const rim = 1 - Math.min(1, Math.max(0, radius - length) / inset);
      const nx = length ? dx / length : 0;
      const ny = length ? dy / length : 0;
      const bend = (1.5 + 13 * rim ** 1.6) * density;
      const sourceU = sourceX + x - nx * bend;
      const sourceV = sourceY + y - ny * bend;
      const lightDirection = -(nx * .55 + ny * .83);
      const sheen = 66 * Math.max(0, lightDirection) * rim ** 3;
      const shade = 30 * Math.max(0, -lightDirection) * rim ** 2;
      const pixel = (y * width + x) * 4;

      for (let channel = 0; channel < 3; channel++) {
        const dispersion = (channel - 1) * rim * density;
        const u = sourceU - nx * dispersion;
        const v = sourceV - ny * dispersion;
        const scene = (sample(u, v, channel) * 2
          + sample(u - density, v, channel)
          + sample(u + density, v, channel)) / 4;
        output.data[pixel + channel] = scene * (1 - tintAmount)
          + tint[channel] * tintAmount + sheen - shade;
      }
      output.data[pixel + 3] = 255;
    }
  }

  ctx.putImageData(output, 0, 0);
}

function requestLensRender() {
  if (lensFrame) {
    return;
  }
  lensFrame = requestAnimationFrame(() => {
    lensFrame = 0;
    const rect = wall.getBoundingClientRect();
    const density = Math.min(window.devicePixelRatio || 1, 2);
    const width = Math.round(rect.width * density);
    const height = Math.round(rect.height * density);
    const ctx = wallCanvas.getContext('2d', { willReadFrequently: true });
    if (!ctx || !width || !height) {
      return;
    }
    sizeCanvas(wallCanvas, width, height);
    paintWallpaper(ctx, width, height, getComputedStyle(demo), density);
    if (demo.dataset.glass === 'on') {
      const pixels = ctx.getImageData(0, 0, width, height).data;
      demo.dataset.rendered = 'true';
      for (const lens of lenses) {
        paintLens(lens, pixels, width, height, rect, density);
      }
    }
  });
}

if ('ResizeObserver' in window) {
  const top = document.querySelector('.top');
  const observer = new ResizeObserver(() => {
    document.documentElement.style.setProperty('--header-height', top.offsetHeight + 'px');
    requestLensRender();
  });
  observer.observe(top);
  observer.observe(wall);
  for (const bubble of wall.querySelectorAll('.bubble')) {
    observer.observe(bubble);
  }
}

function setWallpaperPosition(x, y) {
  if (x !== wallpaperShift.x || y !== wallpaperShift.y) {
    wallpaperShift.x = x;
    wallpaperShift.y = y;
    requestLensRender();
  }
}

wall.addEventListener('pointerdown', event => {
  if (!event.isPrimary || event.button !== 0 || wallpaperDrag) {
    return;
  }
  wall.setPointerCapture(event.pointerId);
  wallpaperDrag = {
    id: event.pointerId,
    anchorX: event.clientX - wallpaperShift.x,
    anchorY: event.clientY - wallpaperShift.y,
  };
  wall.classList.add('is-dragging');
});

wall.addEventListener('pointermove', event => {
  if (wallpaperDrag?.id === event.pointerId) {
    setWallpaperPosition(
      event.clientX - wallpaperDrag.anchorX,
      event.clientY - wallpaperDrag.anchorY);
  }
});

function stopWallpaperDrag(event) {
  if (wallpaperDrag?.id === event.pointerId) {
    wallpaperDrag = null;
    wall.classList.remove('is-dragging');
  }
}

wall.addEventListener('pointerup', stopWallpaperDrag);
wall.addEventListener('pointercancel', stopWallpaperDrag);
wall.addEventListener('lostpointercapture', stopWallpaperDrag);

const arrowOffsets = new Map([
  ['ArrowLeft', [-16, 0]],
  ['ArrowRight', [16, 0]],
  ['ArrowUp', [0, -16]],
  ['ArrowDown', [0, 16]],
]);

wall.addEventListener('keydown', event => {
  if (event.altKey || event.ctrlKey || event.metaKey) {
    return;
  }
  if (event.key === 'Home') {
    setWallpaperPosition(0, 0);
  } else if (arrowOffsets.has(event.key)) {
    const [x, y] = arrowOffsets.get(event.key);
    setWallpaperPosition(wallpaperShift.x + x, wallpaperShift.y + y);
  } else {
    return;
  }
  event.preventDefault();
});

window.addEventListener('resize', requestLensRender);
requestLensRender();
