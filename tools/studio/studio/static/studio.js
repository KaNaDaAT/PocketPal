'use strict';

/* Pal Studio editor. The server (ui.py) reads and writes pack folders, this page edits pack.json
 * in memory until Save. */

const SCREEN = 466;
const HOME_FEET_Y = SCREEN / 2 + 110;
const DEFAULT_FPS = 12;
const RECENT_KEY = 'palstudio.recent';
const RECENT_MAX = 6;
const DEFAULT_REACTIONS = {tap: 'poked', double_tap: 'happy', stroke: 'petted', shake: 'dizzy', loud_sound: 'startled'};
const INPUT_LABELS = {
  tap: 'Tap on the pet', double_tap: 'Double tap on the pet', stroke: 'Stroke the pet',
  swipe_up: 'Swipe up', swipe_down: 'Swipe down', swipe_left: 'Swipe left', swipe_right: 'Swipe right',
  button_hold: 'Hold BOOT', shake: 'Shake the board', loud_sound: 'Loud sound',
};

const S = {
  config: null,
  pack: null,
  meta: null,
  dirty: false,
  sel: null,
  frames: [],
  frame: 0,
  elapsed: 0,
  playing: false,
  lastTick: 0,
  sceneTime: 0,
  version: Date.now(),
  sceneImages: {},
  boxes: {},
  bg: null,
};

const $ = (sel, root = document) => root.querySelector(sel);
const $$ = (sel, root = document) => [...root.querySelectorAll(sel)];

function el(tag, attrs = {}, ...children) {
  const node = document.createElement(tag);
  for (const [key, value] of Object.entries(attrs)) {
    if (value === undefined || value === null || value === false) continue;
    if (key === 'class') node.className = value;
    else if (key === 'text') node.textContent = value;
    else if (key.startsWith('on')) node.addEventListener(key.slice(2), value);
    else if (key === 'value' || key === 'checked') node[key] = value;
    else node.setAttribute(key, value === true ? '' : value);
  }
  for (const child of children.flat(Infinity)) {
    if (child !== null && child !== undefined && child !== false) node.append(child);
  }
  return node;
}

/** replaceChildren that skips empty entries, like el() does. */
function fill(node, ...children) {
  node.replaceChildren(...children.flat(Infinity).filter((c) => c !== null && c !== undefined && c !== false));
}

/* Server calls */

async function call(method, path, body, form) {
  const options = {method};
  if (form) options.body = body;
  else if (body !== undefined) {
    options.headers = {'Content-Type': 'application/json'};
    options.body = JSON.stringify(body);
  }
  const response = await fetch(path, options);
  const data = await response.json().catch(() => ({}));
  if (!response.ok) throw new Error(data.error || `${response.status} ${response.statusText}`);
  return data;
}
const post = (path, body) => call('POST', path, body);
const get = (path) => call('GET', path);

async function busy(text, work) {
  $('#busy-text').textContent = text;
  $('#busy').hidden = false;
  try {
    return await work();
  } finally {
    $('#busy').hidden = true;
  }
}

/* Output */

function log(text, level = '') {
  const line = el('div', {class: 'line'},
    el('span', {class: 'time', text: new Date().toTimeString().slice(0, 8)}),
    el('span', {class: level, text}));
  $('#log').append(line);
  line.scrollIntoView({block: 'end'});
}

function logError(error) {
  for (const line of String(error.message || error).split('\n')) log(line, 'bad');
}

function reportProblems(scan) {
  const badge = $('#problem-count');
  const problems = scan.problems.length;
  const warnings = scan.warnings.length;
  badge.textContent = problems ? `${problems} problem${problems > 1 ? 's' : ''}`
    : warnings ? `${warnings} warning${warnings > 1 ? 's' : ''}` : 'valid';
  badge.className = 'badge ' + (problems ? 'bad' : warnings ? 'warn' : 'ok');
  scan.problems.forEach((p) => log(p, 'bad'));
  scan.warnings.forEach((w) => log(`warning: ${w}`, 'warn'));
}

const kb = (bytes) => `${(bytes / 1024).toFixed(1)} KB`;
const mb = (bytes) => `${(bytes / 1048576).toFixed(2)} MB`;

function logReport(verb, report) {
  log(`${verb} ${report.pack_id}: ${mb(report.ram_bytes)} in RAM, ${mb(report.stored_bytes)} stored, in ${report.out_dir}`, 'ok');
  const table = el('table', {},
    el('tr', {}, ['name', 'frames', 'size', 'groups', 'RAM', 'stored'].map((h) => el('th', {text: h}))),
    report.anims.map((a) => el('tr', {},
      el('td', {text: a.name}), el('td', {text: a.frames}), el('td', {text: `${a.size[0]}x${a.size[1]}`}),
      el('td', {text: a.groups.join(', ') || '-'}), el('td', {text: kb(a.ram_bytes)}),
      el('td', {text: kb(a.stored_bytes) + (a.compressed ? ' lz4' : '')}))));
  $('#log').append(table);
  report.warnings.forEach((w) => log(`warning: ${w}`, 'warn'));
  table.scrollIntoView({block: 'end'});
}

/* Pack state */

const isScene = () => S.pack?.type === 'scene';
const assets = () => (isScene() ? S.pack.images : S.pack?.animations) || [];
const assetByName = (name) => assets().find((a) => a.name === name);
const soundByName = (name) => (S.pack?.sounds || []).find((s) => s.name === name);
const soundUrl = (name) => `/api/sound?path=${encodeURIComponent(S.pack.path)}&name=${encodeURIComponent(name)}&v=${S.version}`;
const soundTriggers = (name) => Object.entries(S.meta?.sounds || {}).filter(([, file]) => file === name).map(([t]) => t);
const animNames = () => (S.pack?.animations || []).filter((a) => a.frames).map((a) => a.name);
const frameUrl = (path, name, i) =>
  `/api/frame?path=${encodeURIComponent(path)}&name=${encodeURIComponent(name)}&i=${i}&v=${S.version}`;

function remember(path, name) {
  let recent = [];
  try { recent = JSON.parse(localStorage.getItem(RECENT_KEY)) || []; } catch { /* storage off */ }
  recent = [{path, name}, ...recent.filter((r) => r.path !== path)].slice(0, RECENT_MAX);
  try { localStorage.setItem(RECENT_KEY, JSON.stringify(recent)); } catch { /* storage off */ }
}

function recentPacks() {
  try { return JSON.parse(localStorage.getItem(RECENT_KEY)) || []; } catch { return []; }
}

function setPack(scan, keepSelection) {
  S.pack = scan;
  S.meta = scan.meta ? structuredClone(scan.meta) : null;
  S.dirty = false;
  S.version = Date.now();
  S.boxes = {};
  S.sceneImages = {};
  reportProblems(scan);
  const keep = keepSelection && S.sel && (S.sel.kind === 'sound' ? !!soundByName(S.sel.name)
    : S.sel.kind !== 'anim' && S.sel.kind !== 'image' || assetByName(S.sel.name)
    || (S.sel.kind === 'anim' && slotNames().includes(S.sel.name)));
  renderAll();
  select(keep ? S.sel : defaultSelection());
  if (!S.meta) {
    showTab('json');
    log('pack.json cannot be read. Fix it in the pack.json tab and press Apply.', 'bad');
  }
}

function defaultSelection() {
  if (isScene()) return {kind: 'scene'};
  if (assetByName('idle')?.frames) return {kind: 'anim', name: 'idle'};
  const first = S.pack.animations.find((a) => a.frames);
  return first ? {kind: 'anim', name: first.name} : {kind: 'pack'};
}

async function openPack(path, keepSelection = false) {
  try {
    const scan = await post('/api/open', {path});
    setPack(scan, keepSelection);
    remember(scan.path, scan.meta?.name || scan.id);
    log(`Opened ${scan.path}`);
  } catch (e) {
    logError(e);
  }
}

function changed({inspector = false, assets = false} = {}) {
  S.dirty = true;
  S.boxes = {};
  renderTitle();
  renderPackInfo();
  renderJson();
  if (assets) renderAssets();
  if (inspector) renderInspector();
  draw();
}

async function save() {
  if (!S.pack || !S.meta) return false;
  try {
    setPack(await post('/api/save', {path: S.pack.path, meta: S.meta}), true);
    log('Saved pack.json', 'ok');
    return true;
  } catch (e) {
    logError(e);
    return false;
  }
}

async function saveIfDirty() {
  return !S.dirty || save();
}

async function confirmDiscard() {
  if (!S.dirty) return true;
  const choice = await dialog({
    title: 'Unsaved changes',
    body: [el('p', {text: 'pack.json has changes that are not saved yet.'})],
    actions: [{label: 'Cancel', value: null}, {label: 'Discard', value: 'discard', danger: true},
      {label: 'Save', value: 'save', primary: true}],
  });
  if (choice === 'save') return save();
  return choice === 'discard';
}

/* Meta editing helpers. Empty values remove the key, so pack.json keeps only what differs from the defaults. */

function setKey(obj, key, value) {
  if (value === undefined || value === '' || (Array.isArray(value) && !value.length)) delete obj[key];
  else obj[key] = value;
}

function animEntry(name) {
  S.meta.animations ??= {};
  S.meta.animations[name] ??= {};
  return S.meta.animations[name];
}

function pruneAnim(name) {
  const all = S.meta.animations;
  if (!all) return;
  if (all[name] && !Object.keys(all[name]).length) delete all[name];
  if (!Object.keys(all).length) delete S.meta.animations;
}

function editAnim(name, key, value) {
  setKey(animEntry(name), key, value);
  pruneAnim(name);
  changed();
}

const settingsOf = (name) => S.meta?.animations?.[name] || {};
const packScale = () => S.meta?.scale || 1;
const packResize = () => S.meta?.resize || 1;
const isNearest = () => (S.meta?.filter ? S.meta.filter === 'nearest' : packScale() > 1);
const slotNames = () => (S.config ? [...S.config.slots.home, ...S.config.slots.runner] : []);

function fallbackOf(name) {
  const own = settingsOf(name).fallback;
  if (own) return own;
  const builtin = S.config.fallback[name];
  return builtin && assetByName(builtin)?.frames ? builtin : 'idle';
}

function durationsOf(name, count) {
  const s = isScene() ? {} : settingsOf(name);
  if (Array.isArray(s.durations_ms) && s.durations_ms.length === count) return s.durations_ms;
  const fps = s.fps || S.meta?.fps || DEFAULT_FPS;
  return Array(count).fill(1000 / fps);
}

/* Rendering */

function renderAll() {
  renderTitle();
  renderPackInfo();
  renderAssets();
  renderInspector();
  renderJson();
  $('#stage-empty').hidden = !!S.pack;
  $('#night-toggle').hidden = !isScene() && !S.bg;
  $('#scroll-control').hidden = !isScene() && !S.bg;
}

/** Tells the desktop window (desktop.py) about unsaved changes, so closing it can ask first. */
function reportDirty() {
  if (S.reportedDirty === S.dirty) return;
  S.reportedDirty = S.dirty;
  window.pywebview?.api?.set_dirty(S.dirty);
}

function renderTitle() {
  const name = S.meta?.name || S.pack?.id;
  $('#pack-title').textContent = S.pack ? `${name}  (${S.pack.type || 'unknown type'})` : 'No pack open';
  $('#dirty').hidden = !S.dirty;
  reportDirty();
  document.title = S.pack ? `${S.dirty ? '* ' : ''}${name} - Pal Studio` : 'Pal Studio';
  const hasAsset = (S.sel?.kind === 'anim' || S.sel?.kind === 'image') && !!assetByName(S.sel.name);
  for (const b of $$('[data-needs]')) {
    b.disabled = b.dataset.needs === 'asset' ? !hasAsset : !S.pack;
  }
  $('#save-button').disabled = !S.dirty || !S.meta;
  $('#menu-new-asset').firstChild.textContent = isScene() ? 'New image...' : 'New animation...';
}

function renderPackInfo() {
  const box = $('#pack-info');
  box.replaceChildren();
  if (!S.pack) {
    box.append(el('div', {class: 'muted', text: 'No pack open'}));
    return;
  }
  const m = S.meta || {};
  const rows = isScene()
    ? [['Type', 'scene'], ['Use', (m.use || ['home', 'runner']).join(', ')], ['Scale', packScale()],
      ['Layers', (m.layers || []).length], ['Images', S.pack.images.length]]
    : [['Type', 'character'], ['Scale', `${packScale()}${isNearest() ? ', pixel art' : ''}`],
      ['FPS', m.fps || DEFAULT_FPS], ['Animations', S.pack.animations.filter((a) => a.frames).length],
      ['Author', m.author || '-']];
  box.append(
    el('div', {class: 'name', text: m.name || S.pack.id, title: 'Pack settings', onclick: () => select({kind: 'pack'})}),
    el('dl', {}, rows.map(([k, v]) => [el('dt', {text: k}), el('dd', {text: v})])),
    el('div', {class: 'path', text: S.pack.path}));
}

function assetRow(asset, sel, sub) {
  const active = S.sel && S.sel.kind === sel.kind && S.sel.name === sel.name;
  const thumb = asset?.frames
    ? el('img', {class: 'thumb', loading: 'lazy', src: frameUrl(S.pack.path, asset.name, 0), alt: ''})
    : el('div', {class: 'thumb'});
  return el('div', {class: `asset${active ? ' active' : ''}${asset?.frames ? '' : ' missing'}`, onclick: () => select(sel)},
    thumb,
    el('div', {class: 'label'}, sel.name || 'Composed scene', el('span', {class: 'sub', text: sub})),
    el('span', {class: 'count', text: asset?.frames ? asset.frames : ''}));
}

function renderAssets() {
  const list = $('#asset-list');
  list.replaceChildren();
  if (!S.pack) return;
  const filter = $('#asset-filter').value.trim().toLowerCase();
  const shown = (name) => !filter || name.includes(filter);
  const group = (title) => list.append(el('div', {class: 'group', text: title}));
  if (isScene()) {
    $('#assets-title').textContent = 'Scene';
    list.append(assetRow(null, {kind: 'scene'}, `${(S.meta?.layers || []).length} layers`));
    group('Images');
    for (const img of S.pack.images.filter((i) => shown(i.name))) {
      list.append(assetRow(img, {kind: 'image', name: img.name}, `${img.size?.join('x') || ''}${img.frames > 1 ? `, ${img.frames} frames` : ''}`));
    }
    renderSoundRows(list, shown, group);
    return;
  }
  $('#assets-title').textContent = 'Animations';
  const used = new Set();
  for (const [title, names] of [['Home', S.config.slots.home], ['Runner', S.config.slots.runner]]) {
    group(title);
    for (const name of names) {
      used.add(name);
      if (!shown(name)) continue;
      const a = assetByName(name);
      const sub = a?.frames ? describeAnim(name, a) : `missing, plays ${fallbackOf(name)}`;
      list.append(assetRow(a, {kind: 'anim', name}, sub));
    }
  }
  const helpers = S.pack.animations.filter((a) => !used.has(a.name) && shown(a.name));
  if (helpers.length) group('Helpers');
  for (const a of helpers) list.append(assetRow(a, {kind: 'anim', name: a.name}, a.frames ? describeAnim(a.name, a) : 'no frames'));
  renderSoundRows(list, shown, group);
}

function renderSoundRows(list, shown, group) {
  group('Sounds');
  const sounds = (S.pack.sounds || []).filter((s) => shown(s.name));
  if (!sounds.length) list.append(el('div', {class: 'group', text: 'none yet, Pack, Add sound'}));
  for (const s of sounds) {
    const triggers = soundTriggers(s.name);
    const active = S.sel?.kind === 'sound' && S.sel.name === s.name;
    list.append(el('div', {class: `asset${active ? ' active' : ''}`, onclick: () => select({kind: 'sound', name: s.name})},
      el('div', {class: 'thumb sound-thumb', text: 'snd'}),
      el('div', {class: 'label'}, s.name, el('span', {class: 'sub', text: `${s.seconds ?? '?'} s, ${triggers.length ? `plays on ${triggers.join(', ')}` : 'not used'}`})),
      el('span', {class: 'count', text: ''})));
  }
}

function describeAnim(name, a) {
  const s = settingsOf(name);
  const timing = s.durations_ms ? 'timed' : `${s.fps || S.meta?.fps || DEFAULT_FPS} fps`;
  return [`${a.size?.join('x')}`, timing, s.loop ? 'loop' : null, s.next ? `then ${s.next}` : null].filter(Boolean).join(', ');
}

function renderJson() {
  const text = $('#json-text');
  if (document.activeElement === text) return;
  text.value = S.meta ? JSON.stringify(S.meta, null, 2) : S.pack?.text || '';
  $('#json-error').textContent = '';
}

/* Selection and preview */

async function select(sel) {
  S.sel = sel;
  S.frame = 0;
  S.elapsed = 0;
  S.frames = [];
  renderAssets();
  renderInspector();
  renderTitle();
  draw();
  const target = sel.kind === 'pack' ? (isScene() ? null : defaultSelection()) : sel;
  if (sel.kind === 'scene' || (sel.kind === 'pack' && isScene())) {
    await loadSceneImages(S.pack, S.meta, S.sceneImages);
  } else if (target && target.kind !== 'pack') {
    const asset = assetByName(target.name);
    if (asset?.frames) {
      const frames = await Promise.all([...Array(asset.frames).keys()].map((i) => loadImage(frameUrl(S.pack.path, asset.name, i))));
      if (S.sel !== sel) return;
      S.frames = frames;
      S.previewName = asset.name;
    }
  }
  if (S.sel !== sel) return;
  renderFilmstrip();
  updateTransport();
  draw();
}

function loadImage(url) {
  return new Promise((resolve) => {
    const img = new Image();
    img.onload = () => resolve(img);
    img.onerror = () => resolve(null);
    img.src = url;
  });
}

/** Loads every image a scene's layers and night swaps use into `cache`. */
async function loadSceneImages(scan, meta, cache) {
  if (!scan || !meta) return;
  const names = new Set();
  for (const layer of meta.layers || []) {
    names.add(layer.image);
    if (meta.night?.[layer.image]) names.add(meta.night[layer.image]);
  }
  await Promise.all([...names].map(async (name) => {
    const img = scan.images.find((i) => i.name === name);
    if (!img || cache[name]) return;
    cache[name] = await Promise.all([...Array(img.frames).keys()].map((i) => loadImage(frameUrl(scan.path, name, i))));
  }));
}

function renderFilmstrip() {
  const strip = $('#filmstrip');
  strip.replaceChildren();
  S.frames.forEach((img, i) => strip.append(el('div', {
    class: `cell${i === S.frame ? ' active' : ''}`,
    onclick: () => { S.frame = i; S.elapsed = 0; S.playing = false; updateTransport(); draw(); },
  }, el('img', {src: img?.src || '', alt: ''}), el('span', {text: i + 1}))));
  if (!S.frames.length && S.pack) {
    strip.append(el('div', {class: 'muted', text: S.sel?.kind === 'scene' ? 'Press Play to run drift, animated layers and the runner scroll.' : 'No frames to show.'}));
  }
}

function updateTransport() {
  $('#play').textContent = S.playing ? 'Pause' : 'Play';
  const label = $('#frame-label');
  if (S.frames.length) {
    const d = durationsOf(S.previewName, S.frames.length)[S.frame];
    label.textContent = `frame ${S.frame + 1} of ${S.frames.length}, ${Math.round(d)} ms`;
  } else {
    label.textContent = '';
  }
  $$('#filmstrip .cell').forEach((c, i) => c.classList.toggle('active', i === S.frame));
}

function step(delta) {
  if (!S.frames.length) return;
  S.playing = false;
  S.frame = (S.frame + delta + S.frames.length) % S.frames.length;
  S.elapsed = 0;
  updateTransport();
  draw();
  $('#filmstrip .cell.active')?.scrollIntoView({block: 'nearest', inline: 'nearest'});
}

function togglePlay() {
  if (!S.pack) return;
  if (!S.playing && S.frames.length && S.frame === S.frames.length - 1 && !$('#repeat').checked) S.frame = 0;
  S.playing = !S.playing;
  updateTransport();
}

function tick(time) {
  requestAnimationFrame(tick);
  const dt = S.lastTick ? Math.min(100, time - S.lastTick) : 0;
  S.lastTick = time;
  if (!S.playing) return;
  const speed = Number($('#speed').value);
  S.sceneTime += dt * speed;
  if (S.frames.length) {
    const durations = durationsOf(S.previewName, S.frames.length);
    S.elapsed += dt * speed;
    let moved = false;
    while (S.elapsed >= durations[S.frame]) {
      S.elapsed -= durations[S.frame];
      if (S.frame + 1 < S.frames.length) {
        S.frame++;
      } else if ($('#repeat').checked) {
        S.frame = 0;
      } else {
        S.playing = false;
        break;
      }
      moved = true;
    }
    if (moved || !S.playing) updateTransport();
  }
  draw();
}

/* Drawing on the 466x466 screen */

function anchorOf(name, size) {
  return settingsOf(name).anchor || S.meta?.anchor || [Math.floor(size[0] / 2), size[1]];
}

/** The hitbox in source pixels: set in pack.json, or the opaque area of the first frame. */
function hitboxOf(name, img) {
  const own = settingsOf(name).hitbox || S.meta?.hitbox;
  if (own) return own;
  if (S.boxes[name]) return S.boxes[name];
  const c = document.createElement('canvas');
  c.width = img.width;
  c.height = img.height;
  const ctx = c.getContext('2d', {willReadFrequently: true});
  ctx.drawImage(img, 0, 0);
  const data = ctx.getImageData(0, 0, c.width, c.height).data;
  let x0 = c.width, y0 = c.height, x1 = -1, y1 = -1;
  for (let y = 0; y < c.height; y++) {
    for (let x = 0; x < c.width; x++) {
      if (data[(y * c.width + x) * 4 + 3]) {
        x0 = Math.min(x0, x); x1 = Math.max(x1, x); y0 = Math.min(y0, y); y1 = Math.max(y1, y);
      }
    }
  }
  S.boxes[name] = x1 < 0 ? [0, 0, c.width, c.height] : [x0, y0, x1 - x0 + 1, y1 - y0 + 1];
  return S.boxes[name];
}

function sceneGround(meta) {
  return meta?.ground_y !== undefined ? meta.ground_y * (meta.resize || 1) * (meta.scale || 1) : HOME_FEET_Y;
}

/** Draws a scene's layers the way the device places them, with drift over `time` and runner `scroll`. */
function drawScene(ctx, meta, images, time, scroll, night) {
  const k = (meta.scale || 1) * (meta.resize || 1);
  const smooth = meta.filter ? meta.filter !== 'nearest' : (meta.scale || 1) === 1;
  ctx.imageSmoothingEnabled = smooth;
  for (const layer of meta.layers || []) {
    const name = (night && meta.night?.[layer.image]) || layer.image;
    const frames = images[name];
    if (!frames?.length) continue;
    const fps = layer.fps || meta.fps || DEFAULT_FPS;
    let index = Math.floor(time / (1000 / fps));
    index = layer.loop === false ? Math.min(index, frames.length - 1) : index % frames.length;
    const img = frames[index];
    if (!img) continue;
    const w = img.width * k, h = img.height * k;
    const y = (layer.y || 0) * k;
    const offset = (layer.drift || 0) * k * time / 1000 + scroll * (layer.scroll || 0);
    if (layer.repeat) {
      let x = -(offset % w);
      if (x > 0) x -= w;
      for (; x < SCREEN; x += w) ctx.drawImage(img, x, y, w, h);
    } else {
      const x0 = (SCREEN - w) / 2;
      const period = SCREEN + w;
      const x = offset ? ((((x0 + w - offset) % period) + period) % period) - w : x0;
      ctx.drawImage(img, x, y, w, h);
    }
  }
}

function drawChecker(ctx) {
  for (let y = 0; y < SCREEN; y += 16) {
    for (let x = 0; x < SCREEN; x += 16) {
      ctx.fillStyle = ((x + y) / 16) % 2 ? '#2b2f38' : '#22262e';
      ctx.fillRect(x, y, 16, 16);
    }
  }
}

function draw() {
  const canvas = $('#screen');
  const ctx = canvas.getContext('2d');
  const mask = $('#view-mask').checked;
  canvas.classList.toggle('square', !mask);
  ctx.save();
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, SCREEN, SCREEN);
  const bg = $('#view-bg').value;
  const scroll = Number($('#view-scroll').value);
  const night = $('#view-night').checked;
  if (bg === 'checker') drawChecker(ctx);
  if (S.pack && S.meta) {
    const kind = S.sel?.kind;
    if (kind === 'scene' || (kind === 'pack' && isScene())) {
      drawScene(ctx, S.meta, S.sceneImages, S.sceneTime, scroll, night);
      if ($('#view-anchor').checked && S.meta.ground_y !== undefined) drawGround(ctx, sceneGround(S.meta));
    } else if (kind === 'image') {
      drawImage(ctx);
    } else {
      if (bg === 'scene' && S.bg) drawScene(ctx, S.bg.meta, S.bg.images, S.sceneTime, scroll, night);
      drawCharacter(ctx);
    }
  }
  if (mask) {
    ctx.fillStyle = '#000';
    ctx.beginPath();
    ctx.rect(0, 0, SCREEN, SCREEN);
    ctx.arc(SCREEN / 2, SCREEN / 2, SCREEN / 2, 0, Math.PI * 2, true);
    ctx.fill('evenodd');
  }
  ctx.restore();
}

function drawGround(ctx, y) {
  ctx.strokeStyle = 'rgba(127, 209, 174, 0.6)';
  ctx.setLineDash([6, 6]);
  ctx.beginPath();
  ctx.moveTo(0, y + 0.5);
  ctx.lineTo(SCREEN, y + 0.5);
  ctx.stroke();
  ctx.setLineDash([]);
}

function drawImage(ctx) {
  const img = S.frames[S.frame];
  if (!img) return;
  const k = packScale() * packResize();
  ctx.imageSmoothingEnabled = !isNearest();
  ctx.drawImage(img, (SCREEN - img.width * k) / 2, (SCREEN - img.height * k) / 2, img.width * k, img.height * k);
}

function drawCharacter(ctx) {
  const img = S.frames[S.frame];
  const asset = assetByName(S.previewName);
  if (!img || !asset) return;
  const k = packScale() * packResize();
  const feet = S.bg && $('#view-bg').value === 'scene' ? sceneGround(S.bg.meta) : HOME_FEET_Y;
  const [ax, ay] = anchorOf(asset.name, asset.size);
  const x = SCREEN / 2 - ax * k;
  const y = feet - ay * k;
  const flip = S.meta.faces === 'left';
  ctx.imageSmoothingEnabled = !isNearest();
  ctx.drawImage(img, Math.round(x), Math.round(y), img.width * k, img.height * k);
  if ($('#view-hitbox').checked) {
    const [hx, hy, hw, hh] = hitboxOf(asset.name, S.frames[0]);
    ctx.strokeStyle = '#f2c14e';
    ctx.lineWidth = 1;
    ctx.strokeRect(Math.round(x + hx * k) + 0.5, Math.round(y + hy * k) + 0.5, hw * k - 1, hh * k - 1);
  }
  if ($('#view-anchor').checked) {
    drawGround(ctx, feet);
    ctx.strokeStyle = '#ff6b8b';
    ctx.beginPath();
    ctx.moveTo(SCREEN / 2 - 8, feet + 0.5);
    ctx.lineTo(SCREEN / 2 + 8, feet + 0.5);
    ctx.moveTo(SCREEN / 2 + 0.5, feet - 8);
    ctx.lineTo(SCREEN / 2 + 0.5, feet + 8);
    ctx.stroke();
  }
  if (flip) {
    ctx.fillStyle = '#8d95a8';
    ctx.font = '12px Segoe UI, sans-serif';
    ctx.fillText('frames look left', 12, SCREEN - 12);
  }
}

function fitScreen() {
  const canvas = $('#screen');
  const stage = $('#stage');
  const zoom = $('#view-zoom').value;
  const size = zoom === 'fit' ? Math.max(120, Math.min(stage.clientWidth, stage.clientHeight) - 24) : SCREEN * Number(zoom);
  canvas.style.width = canvas.style.height = `${size}px`;
  canvas.classList.toggle('pixel', isNearest() && size > SCREEN);
}

/* Inspector */

function section(title, ...children) {
  return el('div', {class: 'section'}, el('h3', {text: title}), children);
}

function field(label, ...inputs) {
  return el('label', {class: 'field'}, el('span', {text: label}), inputs.length > 1 ? el('div', {class: 'inputs'}, inputs) : inputs[0]);
}

function textInput(value, onChange, placeholder) {
  return el('input', {type: 'text', value: value ?? '', placeholder, onchange: (e) => onChange(e.target.value.trim())});
}

function numberInput(value, onChange, {placeholder, min, max, step = 'any'} = {}) {
  return el('input', {
    type: 'number', value: value ?? '', placeholder, min, max, step,
    onchange: (e) => onChange(e.target.value === '' ? undefined : Number(e.target.value)),
  });
}

function selectInput(value, options, onChange) {
  const select = el('select', {onchange: (e) => onChange(e.target.value)},
    options.map(([v, label]) => el('option', {value: v, text: label ?? v})));
  select.value = value ?? options[0][0];
  return select;
}

function checkInput(checked, onChange) {
  return el('input', {type: 'checkbox', checked: !!checked, onchange: (e) => onChange(e.target.checked)});
}

/** n number inputs that commit together: all filled sets the list, all empty removes it. */
function tupleInput(values, n, placeholders, onChange) {
  const inputs = [...Array(n).keys()].map((i) => el('input', {
    type: 'number', value: values?.[i] ?? '', placeholder: placeholders[i], step: 1,
    onchange: () => {
      const raw = inputs.map((x) => x.value);
      if (raw.every((v) => v === '')) onChange(undefined);
      else if (raw.every((v) => v !== '')) onChange(raw.map(Number));
    },
  }));
  return inputs;
}

const animOptions = (none = 'none') => [['', none], ...animNames().map((n) => [n, n])];

function renderInspector() {
  const box = $('#inspector');
  box.replaceChildren();
  if (!S.pack) {
    box.append(el('div', {class: 'empty-note', text: 'Open a pack to edit it.'}));
    return;
  }
  if (!S.meta) {
    box.append(el('div', {class: 'empty-note', text: 'pack.json has an error. Fix it in the pack.json tab.'}));
    return;
  }
  const kind = S.sel?.kind;
  if (kind === 'sound') box.append(...soundInspector(S.sel.name));
  else if (kind === 'anim') box.append(...animInspector(S.sel.name));
  else if (kind === 'image') box.append(...imageInspector(S.sel.name));
  else if (isScene()) box.append(...sceneInspector());
  else box.append(...characterInspector());
}

function generalFields(scene) {
  const m = S.meta;
  const set = (key, refresh) => (v) => { setKey(m, key, v); changed({inspector: refresh, assets: refresh}); };
  return section('General',
    field('Name', textInput(m.name, set('name'))),
    field('Id', textInput(m.id, set('id'), S.pack.path.split(/[\\/]/).pop())),
    field('Author', textInput(m.author, set('author'))),
    field('FPS', numberInput(m.fps, set('fps', true), {placeholder: DEFAULT_FPS, min: 1, max: 60})),
    field('Scale', numberInput(m.scale, set('scale'), {placeholder: 1, min: 1, max: 8, step: 1})),
    field('Filter', selectInput(m.filter || '', [['', 'by scale'], ['nearest', 'nearest (pixel art)'], ['linear', 'linear (smooth)']], set('filter'))),
    field('Resize', numberInput(m.resize, set('resize'), {placeholder: 1, min: 0.05, max: 4})),
    scene ? null : field('Load', selectInput(m.load || '', [['', 'auto'], ['all', 'all'], ['on_demand', 'on demand']], set('load'))),
    scene ? null : field('Faces', selectInput(m.faces || '', [['', 'right'], ['left', 'left']], set('faces'))));
}

function characterInspector() {
  const m = S.meta;
  const states = ['any', ...new Set([...slotNames(), ...animNames()])];
  const reactions = section('Reactions',
    el('p', {class: 'hint', text: 'What the pet plays for each input. Default keeps the built-in reaction.'}),
    S.config.inputs.map((input) => {
      const current = m.reactions && input in m.reactions ? (m.reactions[input] === null ? '__off' : m.reactions[input]) : '';
      const def = DEFAULT_REACTIONS[input] || 'nothing';
      return field(INPUT_LABELS[input] || input, selectInput(current, [['', `default (${def})`], ['__off', 'off'], ...states.filter((s) => s !== 'any').map((s) => [s, s])], (v) => {
        m.reactions ??= {};
        if (v === '') delete m.reactions[input];
        else m.reactions[input] = v === '__off' ? null : v;
        if (!Object.keys(m.reactions).length) delete m.reactions;
        changed();
      }));
    }));
  const transitions = m.transitions || [];
  const transitionTable = section('Transitions',
    el('p', {class: 'hint', text: 'Plays "via" between two states. "any" matches every state.'}),
    el('div', {class: 'table'},
      transitions.length ? el('div', {class: 'tr th'}, el('span', {text: 'from'}), el('span', {text: 'to'}), el('span', {text: 'via'}), el('span', {class: 'fixed', text: '     '})) : null,
      transitions.map((t, i) => el('div', {class: 'tr'},
        selectInput(t.from, states.map((s) => [s, s]), (v) => { t.from = v; changed(); }),
        selectInput(t.to, states.map((s) => [s, s]), (v) => { t.to = v; changed(); }),
        selectInput(t.via, animNames().map((n) => [n, n]), (v) => { t.via = v; changed(); }),
        el('button', {class: 'icon fixed', title: 'Remove', text: 'x', onclick: () => { transitions.splice(i, 1); setKey(m, 'transitions', transitions); changed({inspector: true}); }})))),
    el('div', {class: 'row'}, el('button', {
      text: 'Add transition', disabled: !animNames().length,
      onclick: () => { m.transitions = [...transitions, {from: 'any', to: 'any', via: animNames()[0]}]; changed({inspector: true}); },
    })));
  return [generalFields(false),
    section('Feet and hitbox',
      el('p', {class: 'hint', text: 'In source frame pixels. Animations can override both.'}),
      field('Anchor', ...tupleInput(m.anchor, 2, ['x: center', 'y: bottom'], (v) => { setKey(m, 'anchor', v); changed(); })),
      field('Hitbox', ...tupleInput(m.hitbox, 4, ['x', 'y', 'w', 'h'], (v) => { setKey(m, 'hitbox', v); changed(); }))),
    reactions, transitionTable];
}

function animInspector(name) {
  const asset = assetByName(name);
  const s = settingsOf(name);
  const isSlot = slotNames().includes(name);
  const head = section(name,
    asset?.frames
      ? el('p', {class: 'hint', text: `${asset.frames} frames, ${asset.size.join('x')} px, ${asset.size[0] * packScale() * packResize()} px wide on screen.${isSlot ? '' : ' Helper animation.'}`})
      : el('p', {class: 'hint', text: `No frames yet${isSlot ? `, so the pet plays ${fallbackOf(name)} instead` : ''}.`}),
    el('div', {class: 'row'},
      asset?.frames
        ? [el('button', {text: 'Replace frames...', onclick: () => framesDialog('replace')}),
          el('button', {text: 'Add frames...', onclick: () => framesDialog('append')}),
          el('button', {text: 'Folder', title: 'Show in Explorer', onclick: () => reveal(name)})]
        : el('button', {class: 'primary', text: 'Add frames...', onclick: () => newAssetDialog(name)})));
  const timed = Array.isArray(s.durations_ms);
  const count = asset?.frames || 0;
  const timing = section('Playback',
    field('Timing', selectInput(timed ? 'durations' : 'fps', [['fps', 'frames per second'], ['durations', 'duration per frame']], (v) => {
      editAnim(name, 'durations_ms', v === 'durations' ? durationsOf(name, count).map(Math.round) : undefined);
      renderInspector();
    })),
    timed
      ? field('Durations', textInput(s.durations_ms.join(', '), (v) => {
        const list = v.split(/[\s,]+/).filter(Boolean).map(Number);
        if (list.some((n) => !(n >= 10 && n <= 60000))) return log('durations are 10 to 60000 ms each', 'bad');
        if (count && list.length !== count) log(`${name}: ${list.length} durations for ${count} frames`, 'warn');
        editAnim(name, 'durations_ms', list);
      }, 'ms per frame, comma separated'))
      : field('FPS', numberInput(s.fps, (v) => editAnim(name, 'fps', v), {placeholder: `${S.meta.fps || DEFAULT_FPS} (pack)`, min: 1, max: 60})),
    field('Loop', checkInput(s.loop, (v) => { editAnim(name, 'loop', v || undefined); renderInspector(); renderAssets(); })),
    field('Interruptible', checkInput(s.interruptible !== false, (v) => editAnim(name, 'interruptible', v ? undefined : false))),
    s.loop ? null : field('Next', selectInput(s.next || '', animOptions('nothing (pet logic decides)'), (v) => { editAnim(name, 'next', v || undefined); renderAssets(); })),
    field('Fallback', selectInput(s.fallback || '', animOptions(isSlot ? `built in (${S.config.fallback[name] || 'idle'})` : 'none'), (v) => editAnim(name, 'fallback', v || undefined))),
    field('Sound', selectInput(S.meta.sounds?.[name] || '', [['', 'none'], ...(S.pack.sounds || []).map((x) => [x.name, x.name])], (v) => {
      S.meta.sounds ??= {};
      setKey(S.meta.sounds, name, v || undefined);
      if (!Object.keys(S.meta.sounds).length) delete S.meta.sounds;
      changed({assets: true});
    })));
  const home = !S.config.slots.runner.includes(name);
  return [head, home ? triggerSection(name) : null, timing, s.loop ? randomSection(name, s) : null, eventSection(name, s, count),
    section('Feet and hitbox',
      el('p', {class: 'hint', text: 'Empty uses the pack values.'}),
      field('Anchor', ...tupleInput(s.anchor, 2, ['pack', 'pack'], (v) => editAnim(name, 'anchor', v))),
      field('Hitbox', ...tupleInput(s.hitbox, 4, ['x', 'y', 'w', 'h'], (v) => editAnim(name, 'hitbox', v))))];
}

/** Which inputs play this animation. Writes the pack's reactions, so each input plays one animation. */
function triggerSection(name) {
  const m = S.meta;
  const playing = (input) => (m.reactions && input in m.reactions ? m.reactions[input] : DEFAULT_REACTIONS[input] ?? null);
  return section('Plays on',
    el('p', {class: 'hint', text: 'Inputs that play this animation. Ticking one moves it here from the animation it played before.'}),
    S.config.inputs.map((input) => {
      const current = playing(input);
      const label = current && current !== name ? `${INPUT_LABELS[input] || input}  (now ${current})` : INPUT_LABELS[input] || input;
      return el('label', {class: 'field check-field'}, checkInput(current === name, (on) => {
        m.reactions ??= {};
        if (on) m.reactions[input] = name;
        else m.reactions[input] = null;
        if (m.reactions[input] === (DEFAULT_REACTIONS[input] ?? null)) delete m.reactions[input];
        if (!Object.keys(m.reactions).length) delete m.reactions;
        changed({inspector: true});
      }), el('span', {text: label}));
    }));
}

/** A sound: listen to it, and tick the triggers that play it. */
function soundInspector(name) {
  const sound = soundByName(name);
  const m = S.meta;
  const events = new Set(Object.values(m.animations || {}).flatMap((a) => Object.values(a.events || {})));
  const groups = [
    ['Game and music', S.config.sound_triggers],
    ['Animations, when they start', [...new Set([...slotNames(), ...animNames()])].filter((n) => !isScene())],
    ['Events', [...events]],
  ];
  const tick = (trigger) => {
    const current = m.sounds?.[trigger];
    const label = current && current !== name ? `${trigger}  (now ${current})` : trigger;
    return el('label', {class: 'field check-field'}, checkInput(current === name, (on) => {
      m.sounds ??= {};
      setKey(m.sounds, trigger, on ? name : undefined);
      if (!Object.keys(m.sounds).length) delete m.sounds;
      changed({inspector: true, assets: true});
    }), el('span', {text: label}));
  };
  return [
    section(name,
      el('p', {class: 'hint', text: `${sound?.seconds ?? '?'} s. The board plays it as 16-bit mono at 16 kHz, Build converts it.`}),
      el('audio', {controls: true, src: soundUrl(name), style: 'width: 100%'}),
      el('div', {class: 'row'},
        el('button', {text: 'Replace...', onclick: () => soundDialog(name)}),
        el('button', {class: 'danger', text: 'Move to trash', onclick: () => removeSound(name)}))),
    section('Plays on',
      el('p', {class: 'hint', text: 'Triggers that start with music loop. music plays at home while the pet is awake, music_game in the games.'}),
      groups.filter(([, list]) => list.length).map(([title, list]) => [el('div', {class: 'group', text: title}), list.map(tick)])),
  ];
}

async function soundDialog(prefill) {
  if (!S.pack) return;
  const name = el('input', {type: 'text', value: typeof prefill === 'string' ? prefill : '', placeholder: 'jump'});
  const file = el('input', {type: 'file', accept: '.wav,audio/wav'});
  await dialog({
    title: typeof prefill === 'string' ? `Replace ${prefill}` : 'Add sound',
    body: [
      el('p', {text: 'A WAV file. Any rate, mono or stereo, Build converts it for the board. Then pick what plays it under Plays on.'}),
      field('Name', name),
      field('File', file),
    ],
    actions: [{label: 'Cancel', value: null}, {label: 'Add', primary: true, run: async () => {
      if (!file.files.length) { log('Pick a WAV file', 'bad'); return false; }
      const form = new FormData();
      form.append('path', S.pack.path);
      form.append('name', name.value.trim());
      form.append('file', file.files[0], file.files[0].name);
      try {
        const meta = S.meta;
        const dirty = S.dirty;
        setPack(await call('POST', '/api/sounds', form, true), true);
        if (dirty) { S.meta = meta; changed({inspector: true}); }
        await select({kind: 'sound', name: name.value.trim()});
        log(`Sound ${name.value.trim()} stored`, 'ok');
        return true;
      } catch (e) {
        logError(e);
        return false;
      }
    }}],
  });
}

async function removeSound(name) {
  const ok = await dialog({
    title: `Move ${name} to trash`,
    body: [el('p', {text: `sounds/${name}.wav moves to the .trash folder inside the pack. Triggers that play it stay until you untick them.`})],
    actions: [{label: 'Cancel', value: false}, {label: 'Move to trash', danger: true, value: true}],
  });
  if (!ok) return;
  try {
    setPack(await post('/api/remove', {path: S.pack.path, name, kind: 'sound'}), false);
  } catch (e) {
    logError(e);
  }
}

function randomSection(name, s) {
  const random = s.random;
  const update = () => { editAnim(name, 'random', random && Object.keys(random.pick).length ? random : undefined); };
  if (!random) {
    return section('Random picks',
      el('p', {class: 'hint', text: 'Plays another animation now and then, then comes back. Idle uses it for blinking.'}),
      el('button', {text: 'Add random picks', disabled: animNames().length < 2, onclick: () => {
        const other = animNames().find((n) => n !== name);
        editAnim(name, 'random', {every_s: [3, 7], pick: {[other]: 1}});
        renderInspector();
      }}));
  }
  return section('Random picks',
    field('Every', ...tupleInput(random.every_s, 2, ['min s', 'max s'], (v) => { if (v) { random.every_s = v; update(); } })),
    el('div', {class: 'table'},
      el('div', {class: 'tr th'}, el('span', {text: 'animation'}), el('span', {text: 'weight'}), el('span', {class: 'fixed', text: '     '})),
      Object.entries(random.pick).map(([pick, weight]) => el('div', {class: 'tr'},
        selectInput(pick, animNames().map((n) => [n, n]), (v) => {
          const entries = Object.entries(random.pick).map(([k, w]) => (k === pick ? [v, w] : [k, w]));
          random.pick = Object.fromEntries(entries);
          update();
          renderInspector();
        }),
        numberInput(weight, (v) => { random.pick[pick] = Math.max(1, Math.round(v || 1)); update(); }, {min: 1, max: 1000, step: 1}),
        el('button', {class: 'icon fixed', text: 'x', title: 'Remove', onclick: () => {
          delete random.pick[pick];
          if (!Object.keys(random.pick).length) editAnim(name, 'random', undefined);
          else update();
          renderInspector();
        }})))),
    el('div', {class: 'row'}, el('button', {text: 'Add pick', onclick: () => {
      const free = animNames().find((n) => n !== name && !(n in random.pick));
      if (free) { random.pick[free] = 1; update(); renderInspector(); }
    }})));
}

function eventSection(name, s, count) {
  const events = Object.entries(s.events || {});
  const write = (list) => editAnim(name, 'events', list.length ? Object.fromEntries(list) : undefined);
  return section('Events',
    el('p', {class: 'hint', text: 'Names a frame, for example step for footstep sounds later.'}),
    el('div', {class: 'table'},
      events.map(([frame, event], i) => el('div', {class: 'tr'},
        numberInput(Number(frame), (v) => { events[i][0] = String(Math.max(1, Math.round(v || 1))); write(events); }, {min: 1, max: count || 9999, step: 1}),
        textInput(event, (v) => { events[i][1] = v; write(events); }, 'event name'),
        el('button', {class: 'icon fixed', text: 'x', title: 'Remove', onclick: () => { events.splice(i, 1); write(events); renderInspector(); }})))),
    el('div', {class: 'row'}, el('button', {text: 'Add event', onclick: () => {
      write([...events, [String(Math.min(count || 1, events.length + 1)), 'step']]);
      renderInspector();
    }})));
}

function sceneInspector() {
  const m = S.meta;
  const images = S.pack.images.map((i) => i.name);
  const use = m.use || ['home', 'runner'];
  const setUse = (where, on) => {
    const next = ['home', 'runner'].filter((w) => (w === where ? on : use.includes(w)));
    setKey(m, 'use', next.length === 2 ? undefined : next);
    changed();
  };
  const layers = m.layers || [];
  const move = (i, d) => { const [l] = layers.splice(i, 1); layers.splice(i + d, 0, l); changed({inspector: true}); };
  const layerRows = layers.map((layer, i) => el('div', {class: 'section'},
    el('div', {class: 'row'},
      el('strong', {text: `${i + 1}. ${layer.image}`}), el('span', {class: 'spacer'}),
      el('button', {class: 'icon', text: 'up', disabled: i === 0, onclick: () => move(i, -1)}),
      el('button', {class: 'icon', text: 'down', disabled: i === layers.length - 1, onclick: () => move(i, 1)}),
      el('button', {class: 'icon', text: 'x', title: 'Remove layer', onclick: () => { layers.splice(i, 1); changed({inspector: true}); }})),
    field('Image', selectInput(layer.image, images.map((n) => [n, n]), (v) => { layer.image = v; loadSceneImages(S.pack, m, S.sceneImages).then(draw); changed(); })),
    field('Scroll', numberInput(layer.scroll, (v) => { setKey(layer, 'scroll', v); changed(); }, {placeholder: '0 still, 1 ground', min: 0, max: 4})),
    field('Drift', numberInput(layer.drift, (v) => { setKey(layer, 'drift', v); changed(); }, {placeholder: 'px per second', min: -1000, max: 1000})),
    field('Y', numberInput(layer.y, (v) => { setKey(layer, 'y', v); changed(); }, {placeholder: 0, step: 1})),
    field('Repeat', checkInput(layer.repeat, (v) => { setKey(layer, 'repeat', v || undefined); changed(); }))));
  return [generalFields(true),
    section('Where',
      field('Home', checkInput(use.includes('home'), (v) => setUse('home', v))),
      field('Runner', checkInput(use.includes('runner'), (v) => setUse('runner', v))),
      field('Ground y', numberInput(m.ground_y, (v) => { setKey(m, 'ground_y', v); changed(); }, {placeholder: 'below the middle', min: 0, step: 1}))),
    el('div', {class: 'section'}, el('h3', {text: 'Layers, back to front'}),
      el('div', {class: 'row'}, el('button', {text: 'Add layer', disabled: !images.length, onclick: () => {
        m.layers = [...layers, {image: images[0], scroll: 0}];
        loadSceneImages(S.pack, m, S.sceneImages).then(draw);
        changed({inspector: true});
      }}))),
    ...layerRows,
    nightSection(images)];
}

function nightSection(images) {
  const m = S.meta;
  const night = Object.entries(m.night || {});
  const write = (list) => { setKey(m, 'night', list.length ? Object.fromEntries(list) : undefined); loadSceneImages(S.pack, m, S.sceneImages).then(draw); changed(); };
  return section('Night images',
    el('p', {class: 'hint', text: 'Swapped in from 22:00 to 07:00. Same size and frame count.'}),
    el('div', {class: 'table'}, night.map(([day, swap], i) => el('div', {class: 'tr'},
      selectInput(day, images.map((n) => [n, n]), (v) => { night[i][0] = v; write(night); }),
      selectInput(swap, images.map((n) => [n, n]), (v) => { night[i][1] = v; write(night); }),
      el('button', {class: 'icon fixed', text: 'x', onclick: () => { night.splice(i, 1); write(night); renderInspector(); }})))),
    el('div', {class: 'row'}, el('button', {text: 'Add night image', disabled: images.length < 2, onclick: () => {
      write([...night, [images[0], images[1]]]);
      renderInspector();
    }})));
}

function imageInspector(name) {
  const img = assetByName(name);
  const layers = (S.meta.layers || []).map((l, i) => (l.image === name ? i + 1 : null)).filter(Boolean);
  return [section(name,
    el('p', {class: 'hint', text: `${img.frames > 1 ? `${img.frames} frames, ` : ''}${img.size.join('x')} px, ${img.size[0] * packScale() * packResize()} px wide on screen.`}),
    el('p', {class: 'hint', text: layers.length ? `Used by layer ${layers.join(', ')}.` : 'Not used by any layer yet.'}),
    el('div', {class: 'row'},
      el('button', {text: 'Replace...', onclick: () => framesDialog('replace')}),
      el('button', {text: 'Add frames...', onclick: () => framesDialog('append')}),
      el('button', {text: 'Folder', onclick: () => reveal(name)}),
      el('button', {class: 'primary', text: 'Add as layer', onclick: () => {
        S.meta.layers = [...(S.meta.layers || []), {image: name, scroll: 0}];
        changed();
        select({kind: 'scene'});
      }})))];
}

/* Dialogs */

function dialog({title, body, actions}) {
  const modal = $('#modal');
  return new Promise((resolve) => {
    const close = (value) => {
      modal.hidden = true;
      modal.replaceChildren();
      document.removeEventListener('keydown', onKey, true);
      resolve(value);
    };
    const onKey = (e) => {
      if (e.key === 'Escape') { e.stopPropagation(); close(null); }
    };
    const buttons = actions.map((a) => el('button', {
      class: a.primary ? 'primary' : a.danger ? 'danger' : '',
      text: a.label,
      disabled: a.disabled,
      onclick: async () => {
        if (a.run) {
          const result = await a.run();
          if (result === false) return;
          close(result === undefined ? a.value : result);
        } else {
          close(a.value);
        }
      },
    }));
    const box = el('div', {class: 'dialog', role: 'dialog'}, el('header', {text: title}), el('div', {class: 'body'}, body), el('footer', {}, buttons));
    modal.replaceChildren(box);
    modal.hidden = false;
    modal.onclick = (e) => { if (e.target === modal) close(null); };
    document.addEventListener('keydown', onKey, true);
    box.querySelector('input:not([type=file]), select')?.focus();
    box.buttons = buttons;
    dialog.current = box;
  });
}

/** A folder browser. `mode` is 'pack' (pick a pack), 'scene' (a scene pack) or 'folder'. */
async function browseDialog(title, mode, start) {
  const state = {path: start || S.pack?.path?.replace(/[\\/][^\\/]+$/, '') || '', picked: null, data: null};
  const list = el('div', {class: 'entries'});
  const pathInput = el('input', {type: 'text', onkeydown: (e) => { if (e.key === 'Enter') go(pathInput.value); }});
  const places = el('div', {class: 'places'},
    S.config.places.map((p) => el('button', {text: p.label, onclick: () => go(p.path)})),
    recentPacks().map((r) => el('button', {text: r.name, title: r.path, onclick: () => go(r.path.replace(/[\\/][^\\/]+$/, ''), r.path)})));
  const acceptable = (entry) => mode === 'folder' || (entry?.pack && (mode !== 'scene' || entry.pack === 'scene'));
  const render = () => {
    pathInput.value = state.data.path;
    fill(list,
      state.data.parent ? el('div', {class: 'entry', ondblclick: () => go(state.data.parent), onclick: () => go(state.data.parent)}, '..') : null,
      state.data.entries.map((entry) => el('div', {
        class: `entry${state.picked === entry.path ? ' active' : ''}`,
        onclick: () => { state.picked = entry.path; render(); },
        ondblclick: () => (acceptable(entry) && entry.pack ? done(entry.path) : go(entry.path)),
      }, entry.name, entry.pack ? el('span', {class: `kind badge ${entry.pack === 'scene' ? 'warn' : 'ok'}`, text: entry.pack}) : null)));
    const picked = state.data.entries.find((e) => e.path === state.picked);
    pick.disabled = mode === 'folder' ? false : !acceptable(picked);
  };
  const go = async (path, preselect) => {
    try {
      state.data = await get(`/api/browse?path=${encodeURIComponent(path)}`);
      state.picked = preselect || null;
      render();
    } catch (e) {
      logError(e);
    }
  };
  let done = () => {};
  const pick = el('button', {class: 'primary', text: mode === 'folder' ? 'Use this folder' : 'Open'});
  const result = new Promise((resolve) => {
    done = (path) => { resolve(path); $('#modal').hidden = true; $('#modal').replaceChildren(); };
    pick.onclick = () => done(mode === 'folder' ? state.picked || state.data.path : state.picked);
    dialog({
      title,
      body: [places, el('div', {class: 'browser'}, el('div', {class: 'crumbs'}, el('button', {class: 'icon', text: 'up', onclick: () => state.data.parent && go(state.data.parent)}), pathInput), list)],
      actions: [{label: 'Cancel', value: null}],
    }).then((v) => resolve(v));
    dialog.current.querySelector('footer').append(pick);
  });
  await go(state.path);
  return result;
}

async function openDialog() {
  if (!(await confirmDiscard())) return;
  const path = await browseDialog('Open pack', 'pack');
  if (path) await openPack(path);
}

async function newPackDialog() {
  if (!(await confirmDiscard())) return;
  const parent = el('input', {type: 'text', value: S.pack ? S.pack.path.replace(/[\\/][^\\/]+$/, '') : S.config.new_packs});
  const id = el('input', {type: 'text', placeholder: 'my_cat'});
  const name = el('input', {type: 'text', placeholder: 'My cat'});
  const type = selectInput('character', [['character', 'character (a pet)'], ['scene', 'scene (a background)']], () => {});
  await dialog({
    title: 'New pack',
    body: [
      el('p', {text: 'Creates a folder with a pack.json. Add animations or images to it afterwards.'}),
      field('Type', type),
      field('Folder name', id),
      field('Display name', name),
      field('In folder', parent, el('button', {text: 'Browse...', onclick: async () => {
        const chosen = await browseDialog('Where to create the pack', 'folder', parent.value);
        if (chosen) parent.value = chosen;
        newPackDialog.reopen?.();
      }})),
    ],
    actions: [{label: 'Cancel', value: null}, {label: 'Create', primary: true, run: async () => {
      try {
        const scan = await post('/api/new-pack', {parent: parent.value, id: id.value, name: name.value, type: type.value});
        setPack(scan, false);
        remember(scan.path, scan.meta?.name || scan.id);
        log(`Created ${scan.path}`, 'ok');
        return true;
      } catch (e) {
        logError(e);
        return false;
      }
    }}],
  });
}

function pngPicker() {
  return el('input', {type: 'file', accept: 'image/png', multiple: true});
}

async function uploadFrames(name, files, mode) {
  const form = new FormData();
  form.append('path', S.pack.path);
  form.append('name', name);
  form.append('mode', mode);
  for (const f of files) form.append('files', f, f.name);
  const scan = await call('POST', '/api/frames', form, true);
  const meta = S.meta;
  const dirty = S.dirty;
  setPack(scan, true);
  if (dirty) {
    S.meta = meta;
    changed({inspector: true});
  }
  log(`${name}: ${files.length} PNG${files.length > 1 ? 's' : ''} ${mode === 'append' ? 'added' : 'stored'}`, 'ok');
}

async function newAssetDialog(prefill) {
  if (!S.pack) return;
  const scene = isScene();
  const missing = scene ? [] : slotNames().filter((n) => !assetByName(n)?.frames);
  const name = el('input', {type: 'text', value: typeof prefill === 'string' ? prefill : '', placeholder: scene ? 'clouds' : missing[0] || 'wave', list: 'slot-names'});
  const files = pngPicker();
  await dialog({
    title: scene ? 'New image' : 'New animation',
    body: [
      el('p', {text: scene
        ? 'One PNG makes a still image, several make an animated layer.'
        : 'Pick the frames as PNG files. They play in name order (2 before 10) and are copied into the pack as 0001.png, 0002.png and so on.'}),
      field('Name', name),
      missing.length ? el('datalist', {id: 'slot-names'}, missing.map((n) => el('option', {value: n}))) : null,
      missing.length ? el('p', {text: `Slots without frames: ${missing.join(', ')}`}) : null,
      field('Frames', files),
    ],
    actions: [{label: 'Cancel', value: null}, {label: 'Create', primary: true, run: async () => {
      if (!files.files.length) { log('Pick at least one PNG', 'bad'); return false; }
      try {
        await uploadFrames(name.value.trim(), files.files, 'replace');
        await select({kind: scene ? 'image' : 'anim', name: name.value.trim()});
        return true;
      } catch (e) {
        logError(e);
        return false;
      }
    }}],
  });
}

async function framesDialog(mode) {
  const name = S.sel?.name;
  if (!name || !assetByName(name)) return;
  const files = pngPicker();
  await dialog({
    title: `${mode === 'append' ? 'Add frames to' : 'Replace frames of'} ${name}`,
    body: [
      el('p', {text: mode === 'append'
        ? 'The new PNGs go after the existing frames, in name order.'
        : 'The current frames move to the .trash folder inside the pack, so nothing is lost.'}),
      field('Frames', files),
    ],
    actions: [{label: 'Cancel', value: null}, {label: mode === 'append' ? 'Add' : 'Replace', primary: true, run: async () => {
      if (!files.files.length) { log('Pick at least one PNG', 'bad'); return false; }
      try {
        await uploadFrames(name, files.files, mode);
        await select(S.sel);
        return true;
      } catch (e) {
        logError(e);
        return false;
      }
    }}],
  });
}

async function removeAsset() {
  const name = S.sel?.name;
  if (!name || !assetByName(name)) return;
  const ok = await dialog({
    title: `Move ${name} to trash`,
    body: [el('p', {text: `The frames of ${name} move to the .trash folder inside the pack. Its settings in pack.json stay until you remove them.`})],
    actions: [{label: 'Cancel', value: false}, {label: 'Move to trash', danger: true, value: true}],
  });
  if (!ok) return;
  try {
    setPack(await post('/api/remove', {path: S.pack.path, name}), false);
    log(`${name} moved to .trash`, 'ok');
  } catch (e) {
    logError(e);
  }
}

async function flashDialog() {
  if (!(await saveIfDirty())) return;
  let ports = [];
  try { ports = await get('/api/ports'); } catch (e) { logError(e); }
  const port = selectInput(ports[0]?.device || '', ports.length
    ? ports.map((p) => [p.device, `${p.device}  ${p.board ? '(board)' : p.description}`])
    : [['', 'no serial port found']], () => {});
  const card = el('input', {type: 'text', placeholder: 'E:\\', value: (() => { try { return localStorage.getItem('palstudio.card') || ''; } catch { return ''; } })()});
  const cardField = field('Card drive', card);
  const portField = field('Port', port);
  const target = selectInput('sd', [['sd', 'SD card in the board, over USB'], ['flash', 'internal flash, over USB'],
    ['card', 'SD card in this PC (card reader)']], (v) => {
    cardField.hidden = v !== 'card';
    portField.hidden = v === 'card';
  });
  cardField.hidden = true;
  const go = await dialog({
    title: 'Put packs on the board over USB',
    body: [
      el('p', {text: `Deploys ${S.pack.id} to the simulator, then puts every pack in the simulator on the board.`}),
      el('p', {text: 'SD card in the board: adds or updates them and keeps other packs on the card, the board reloads by itself. Internal flash: replaces every pack in the flash, and the board restarts. SD card in this PC: copies them into its packs folder, then put the card back in the board. Packs on the card win over the same pack in the flash.'}),
      field('Install to', target),
      cardField,
      portField,
    ],
    actions: [{label: 'Cancel', value: false}, {label: 'Install', primary: true, value: true}],
  });
  if (!go) return;
  try {
    try { localStorage.setItem('palstudio.card', card.value.trim()); } catch { /* storage off */ }
    log(`Installing ${S.pack.id} and the simulator's packs. Over USB this takes about 10 s per pack.`);
    const result = await busy('Putting packs on the board...', () => post('/api/flash', {path: S.pack.path, port: port.value, to: target.value, card: card.value}));
    for (const line of result.log.split('\n').filter((l) => l.trim() && !/^Writing at|^\s*$/.test(l))) log(line);
    log({sd: 'Packs are on the SD card, the board reloaded them.', card: 'Packs are on the card. Put it back in the board and restart it.',
      flash: 'Board flashed. It restarts with the new packs.'}[target.value], 'ok');
  } catch (e) {
    logError(e);
  }
}

async function exportPack() {
  if (!(await saveIfDirty())) return;
  try {
    const result = await busy('Exporting...', () => post('/api/export', {path: S.pack.path}));
    logReport('Exported', result);
    log(`Wrote ${result.file}. Copy it into packs/ on the SD card, or upload it on the board page.`, 'ok');
    post('/api/reveal-file', {file: result.file}).catch(() => {});
  } catch (e) {
    logError(e);
  }
}

const deviceUrl = () => { try { return localStorage.getItem('palstudio.device') || S.config.device_url; } catch { return S.config.device_url; } };

async function uploadDialog() {
  if (!(await saveIfDirty())) return;
  const address = el('input', {type: 'text', value: deviceUrl()});
  const go = await dialog({
    title: 'Upload over Wi-Fi',
    body: [
      el('p', {text: 'On the board, open Menu, Sync. Join the Wi-Fi it shows with this PC, then upload. The board installs the pack and reloads.'}),
      field('Board address', address),
    ],
    actions: [{label: 'Cancel', value: false}, {label: 'Upload', primary: true, value: true}],
  });
  if (!go) return;
  try { localStorage.setItem('palstudio.device', address.value.trim()); } catch { /* storage off */ }
  try {
    const result = await busy(`Uploading ${S.pack.id}...`, () => post('/api/upload', {path: S.pack.path, device: address.value}));
    for (const line of result.log.split('\n').filter((l) => l.trim())) log(line, /^deployed/.test(line) ? 'ok' : '');
  } catch (e) {
    logError(e);
  }
}

/* Commands */

async function reveal(name) {
  try { await post('/api/reveal', {path: S.pack.path, name: name || ''}); } catch (e) { logError(e); }
}

const COMMANDS = {
  'new-pack': newPackDialog,
  'open-pack': openDialog,
  save,
  reload: async () => { if (S.pack && (await confirmDiscard())) { S.dirty = false; openPack(S.pack.path, true); } },
  reveal: () => reveal(S.sel?.name),
  'new-asset': () => newAssetDialog(),
  'import-frames': () => framesDialog('replace'),
  'append-frames': () => framesDialog('append'),
  'remove-asset': removeAsset,
  'add-sound': () => soundDialog(),
  'select-pack': () => select({kind: 'pack'}),
  validate: async () => {
    if (!(await saveIfDirty())) return;
    try {
      const scan = await post('/api/validate', {path: S.pack.path});
      reportProblems(scan);
      log(scan.problems.length ? 'Validation found problems' : 'Pack is valid', scan.problems.length ? 'bad' : 'ok');
    } catch (e) { logError(e); }
  },
  build: async () => {
    if (!(await saveIfDirty())) return;
    try { logReport('Built', await busy('Building...', () => post('/api/build', {path: S.pack.path}))); } catch (e) { logError(e); }
  },
  deploy: async () => {
    if (!(await saveIfDirty())) return;
    try { logReport('Deployed', await busy('Deploying to the simulator...', () => post('/api/deploy', {path: S.pack.path}))); } catch (e) { logError(e); }
  },
  'start-sim': async () => {
    try { log(`Simulator started (pid ${(await post('/api/start-sim', {})).pid})`, 'ok'); } catch (e) { logError(e); }
  },
  flash: flashDialog,
  export: exportPack,
  upload: uploadDialog,
  'device-page': () => post('/api/open-url', {url: deviceUrl()}).catch(logError),
};

function run(command) {
  closeMenus();
  const button = $(`[data-cmd="${command}"]`);
  if (button?.disabled) return;
  COMMANDS[command]?.();
}

function closeMenus() {
  $$('.menu.open').forEach((m) => m.classList.remove('open'));
}

function showTab(tab) {
  $$('.tab').forEach((t) => t.classList.toggle('active', t.dataset.tab === tab));
  $('#inspector').hidden = tab !== 'props';
  $('#json-pane').hidden = tab !== 'json';
  if (tab === 'json') renderJson();
}

async function pickBackgroundScene() {
  const path = await browseDialog('Show the pet in a scene', 'scene');
  if (!path) {
    $('#view-bg').value = S.bg ? 'scene' : 'device';
    return;
  }
  try {
    const scan = await post('/api/open', {path});
    const images = {};
    await loadSceneImages(scan, scan.meta, images);
    S.bg = {meta: scan.meta, images};
    renderAll();
    draw();
  } catch (e) {
    logError(e);
  }
}

function wire() {
  $$('[data-cmd]').forEach((b) => b.addEventListener('click', () => run(b.dataset.cmd)));
  for (const menu of $$('.menu')) {
    const button = $('.menu-button', menu);
    button.addEventListener('click', (e) => {
      e.stopPropagation();
      const open = menu.classList.contains('open');
      closeMenus();
      if (!open) menu.classList.add('open');
    });
    button.addEventListener('mouseenter', () => {
      if ($('.menu.open') && !menu.classList.contains('open')) { closeMenus(); menu.classList.add('open'); }
    });
  }
  document.addEventListener('click', closeMenus);
  $$('.tab').forEach((t) => t.addEventListener('click', () => showTab(t.dataset.tab)));
  $('#json-apply').addEventListener('click', () => {
    try {
      const meta = JSON.parse($('#json-text').value);
      if (typeof meta !== 'object' || Array.isArray(meta) || !meta) throw new Error('pack.json must hold an object');
      S.meta = meta;
      $('#json-text').blur();
      changed({inspector: true, assets: true});
      log('Applied pack.json edits. Save to write them.', 'ok');
    } catch (e) {
      $('#json-error').textContent = e.message;
    }
  });
  $('#asset-filter').addEventListener('input', renderAssets);
  $('#play').addEventListener('click', togglePlay);
  $('#prev-frame').addEventListener('click', () => step(-1));
  $('#next-frame').addEventListener('click', () => step(1));
  for (const id of ['#view-mask', '#view-anchor', '#view-hitbox', '#view-night', '#view-scroll']) $(id).addEventListener('input', draw);
  $('#view-zoom').addEventListener('change', fitScreen);
  $('#view-bg').addEventListener('change', () => ($('#view-bg').value === 'scene' ? pickBackgroundScene() : draw()));
  $('#output-clear').addEventListener('click', () => $('#log').replaceChildren());
  $('#output-toggle').addEventListener('click', () => {
    const collapsed = $('#output').classList.toggle('collapsed');
    $('#output-toggle').textContent = collapsed ? 'Show' : 'Hide';
    fitScreen();
  });
  new ResizeObserver(fitScreen).observe($('#stage'));
  document.addEventListener('keydown', (e) => {
    const ctrlR = (e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'r';
    if (ctrlR || (e.key === 'F5' && !$('#modal').hidden)) { e.preventDefault(); return; } /* never reload the editor */
    if (!$('#modal').hidden) return;
    const typing = e.target.matches('input, textarea, select');
    const key = e.key.toLowerCase();
    if (e.ctrlKey && key === 's') { e.preventDefault(); run('save'); }
    else if (e.ctrlKey && key === 'o') { e.preventDefault(); run('open-pack'); }
    else if (e.ctrlKey && key === 'b') { e.preventDefault(); run('build'); }
    else if (e.key === 'F5') { e.preventDefault(); run('deploy'); }
    else if (e.key === 'Escape') closeMenus();
    else if (!typing && e.key === ' ') { e.preventDefault(); togglePlay(); }
    else if (!typing && e.key === 'ArrowLeft') step(-1);
    else if (!typing && e.key === 'ArrowRight') step(1);
  });
  window.addEventListener('beforeunload', (e) => { if (S.dirty) e.preventDefault(); });
}

function renderRecent() {
  const box = $('#recent');
  const recent = recentPacks();
  fill(box, recent.length ? el('div', {class: 'muted', text: 'Recent'}) : null,
    recent.map((r) => el('div', {}, el('button', {text: r.name, onclick: () => openPack(r.path)}), el('div', {class: 'path', text: r.path}))));
}

async function start() {
  wire();
  try {
    S.config = await get('/api/state');
  } catch (e) {
    logError(e);
    return;
  }
  for (const b of $$('[data-cmd="start-sim"]')) b.hidden = !S.config.has_sim;
  renderAll();
  renderRecent();
  fitScreen();
  draw();
  requestAnimationFrame(tick);
  log('Pal Studio ready. File, Open pack to start.');
}

start();
