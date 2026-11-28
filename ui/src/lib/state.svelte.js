// Global app state. One draft of the config is edited everywhere; `saved` is
// what is on disk and `applied` what the keyboard is showing. Every edit goes
// through edit(), which records undo history, re-runs the live check and, in
// live mode, pushes the change to the keyboard.

import { buildGeometry } from './layout.js';
import { validateConfig } from './validate.js';
import { backend } from './backend.js';

const clone = (v) => JSON.parse(JSON.stringify(v));
const snap = (v) => JSON.stringify(v);

export const app = $state({
  ready: false,
  offline: false,
  offlineReason: '',
  view: 'home',
  theme: 'dark',
  liveMode: true,
  brightness: 100,
  status: {},
  effects: [],
  geo: { keys: [], cols: 0, rows: 0 },
  draft: null,
  errors: [],
  editing: null, // profile being edited
  selectedLayer: 0,
  solo: null,
  showTargets: false,
  hoverKey: null,
  recent: [],
  favorites: [],
  tags: {},
  toasts: [],
  palette: false,
  tour: false,
  info: null,
  savedSnap: '',
  appliedSnap: '',
  historyIndex: 0,
  historyLength: 0,
  saving: false,
  pomodoro: { phase: 'work', running: false, remaining: 1500, round: 1 },
  games: [],
  activeGame: null,
  chroma: {},
});

let history = [];
let coalesceKey = null;
let coalesceTimer = 0;

export const effectsById = () => Object.fromEntries(app.effects.map((e) => [e.id, e]));
export const labelSet = () => new Set(app.geo.keys.map((k) => k.label));
export const dirty = () => app.draft && snap(app.draft) !== app.savedSnap;
export const unapplied = () => app.draft && snap(app.draft) !== app.appliedSnap;
export const hasErrors = () => app.errors.some((e) => e.level !== 'warn');

export async function boot() {
  try {
    const init = await backend.load();
    app.effects = init.effects;
    app.geo = buildGeometry(init.layout, { transpose: init.transpose, keycodes: init.keycodes });
    app.draft = init.config;
    app.savedSnap = snap(init.config);
    app.appliedSnap = app.savedSnap;
    app.status = init.status;
    app.recent = init.recent;
    app.brightness = init.status.brightness ?? 100;
    app.favorites = init.ui?.favorites ?? [];
    app.tags = init.ui?.tags ?? {};
    app.games = init.games ?? [];
    app.chroma = init.chroma ?? {};
    app.editing = init.status.profile ?? Object.keys(init.config.profiles)[0];
    history = [snap(app.draft)];
    app.historyIndex = 0;
    app.historyLength = 1;
    revalidate();
    app.ready = true;
    app.offline = false;
    backend.onStatus((s) => { app.status = { ...app.status, ...s }; });
    backend.onRecent((r) => { app.recent = r; });
  } catch (err) {
    app.offline = true;
    app.offlineReason = String(err?.message || err);
  }
}

export function revalidate() {
  app.errors = validateConfig(app.draft, effectsById(), labelSet());
}

// Mutate the draft. `key` coalesces a run of edits (a slider drag) into one
// undo step.
export function edit(fn, { key = null, label = '' } = {}) {
  const now = performance.now();
  const sameRun = key && key === coalesceKey && now - coalesceTimer < 800;
  fn(app.draft);
  coalesceKey = key;
  coalesceTimer = now;
  const s = snap(app.draft);
  if (sameRun && app.historyIndex > 0) {
    history[app.historyIndex] = s;
  } else {
    history = history.slice(0, app.historyIndex + 1);
    history.push(s);
    if (history.length > 200) history.shift();
    app.historyIndex = history.length - 1;
  }
  app.historyLength = history.length;
  revalidate();
  if (app.liveMode) pushLive();
}

function restore(i) {
  app.historyIndex = i;
  app.draft = JSON.parse(history[i]);
  coalesceKey = null;
  revalidate();
  if (app.liveMode) pushLive();
}
export const canUndo = () => app.historyIndex > 0;
export const canRedo = () => app.historyIndex < app.historyLength - 1;
export function undo() { if (canUndo()) { restore(app.historyIndex - 1); toast('Undone', { kind: 'info', short: true }); } }
export function redo() { if (canRedo()) { restore(app.historyIndex + 1); toast('Redone', { kind: 'info', short: true }); } }

let liveTimer = 0;
function pushLive() {
  if (hasErrors()) return; // never send something the loader would reject
  clearTimeout(liveTimer);
  liveTimer = setTimeout(() => {
    backend.apply(clone(app.draft), app.editing).then(() => { app.appliedSnap = snap(app.draft); });
  }, 40);
}

export async function applyNow() {
  if (hasErrors()) { toast('Fix the highlighted problems first', { kind: 'err' }); return; }
  await backend.apply(clone(app.draft), app.editing);
  app.appliedSnap = snap(app.draft);
  toast('Applied to keyboard', { kind: 'ok' });
}
export async function revert() {
  app.draft = JSON.parse(app.appliedSnap);
  revalidate();
  history.push(snap(app.draft));
  app.historyIndex = history.length - 1;
  app.historyLength = history.length;
  toast('Reverted to what the keyboard shows', { kind: 'info' });
}
export async function save() {
  if (hasErrors()) { toast('Nothing was saved: fix the highlighted problems first', { kind: 'err' }); return; }
  app.saving = true;
  try {
    const res = await backend.save(clone(app.draft));
    app.savedSnap = snap(app.draft);
    app.appliedSnap = app.savedSnap;
    toast(res?.message || 'Saved', { kind: 'ok' });
  } catch (err) {
    toast(`Save failed: ${err.message || err}`, { kind: 'err', timeout: 8000 });
  } finally {
    app.saving = false;
  }
}
export function discard() {
  app.draft = JSON.parse(app.savedSnap);
  revalidate();
  history = [app.savedSnap];
  app.historyIndex = 0;
  app.historyLength = 1;
  if (app.liveMode) pushLive();
  toast('Discarded unsaved changes', { kind: 'info' });
}

export function setLiveMode(on) {
  app.liveMode = on;
  if (on) pushLive();
  toast(on ? 'Live update on: edits reach the keyboard instantly' : 'Live update off: edits show on screen until you Apply', { kind: 'info' });
}

export function setBrightness(v) {
  app.brightness = v;
  backend.brightness(v);
}

let toastId = 0;
export function toast(message, { kind = 'info', timeout = 3200, action = null, short = false } = {}) {
  const id = ++toastId;
  app.toasts = [...app.toasts.slice(-3), { id, message, kind, action }];
  setTimeout(() => dismissToast(id), short ? 1400 : timeout);
  return id;
}
export function dismissToast(id) { app.toasts = app.toasts.filter((t) => t.id !== id); }

export function go(view, extra = {}) {
  if (app.view !== view) document.getElementById('content')?.scrollTo(0, 0);
  app.view = view;
  Object.assign(app, extra);
}

export function editProfile(name) {
  app.editing = name;
  app.selectedLayer = 0;
  app.solo = null;
  go('editor');
}

export function setTheme(t) {
  app.theme = t;
  document.documentElement.dataset.theme = t;
  try { localStorage.setItem('sino.theme', t); } catch {}
}

export function toggleFavorite(name) {
  app.favorites = app.favorites.includes(name) ? app.favorites.filter((n) => n !== name) : [...app.favorites, name];
  backend.saveUi({ favorites: app.favorites, tags: app.tags });
}

export { backend };
