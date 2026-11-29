// Global app state. One draft of the config is edited everywhere; `saved` is
// what is on disk and `applied` what the keyboard is showing. Every edit goes
// through edit(), which records undo history, re-runs the live check and, in
// live mode, pushes the edited profile to the keyboard.

import { buildGeometry } from './layout.js';
import { validateConfig, downgradeExisting } from './validate.js';
import { backend } from './backend.js';

// Snapshots compare with sorted keys, so the order fields were added in
// never makes an unchanged config look edited.
export function canon(v) {
  if (Array.isArray(v)) return '[' + v.map(canon).join(',') + ']';
  if (v && typeof v === 'object') {
    // A profile's `source` (config or ui) is bookkeeping, not content.
    return '{' + Object.keys(v).filter((k) => v[k] !== undefined && !(k === 'source' && 'layers' in v)).sort()
      .map((k) => JSON.stringify(k) + ':' + canon(v[k])).join(',') + '}';
  }
  return JSON.stringify(v ?? null);
}
const clone = (v) => JSON.parse(JSON.stringify(v));

export const app = $state({
  ready: false,
  offline: false,
  offlineReason: '',
  connection: 'ok', // ok | lost | restarting
  view: 'home',
  theme: 'dark',
  liveMode: true,
  brightness: 100,
  status: {},
  effects: [],
  geo: { keys: [], cols: 0, rows: 0 },
  draft: null,
  errors: [],
  serverIssues: [],
  serverChecking: false,
  editing: null,
  selectedLayer: 0,
  solo: null,
  showTargets: false,
  recent: [],
  favorites: [],
  tags: {},
  toasts: [],
  palette: false,
  tour: false,
  savedSnap: '',
  appliedSnap: '',
  historyIndex: 0,
  historyLength: 0,
  saving: false,
  warnings: [],
  settingsSchema: [],
});

// Live keyboard frame, replaced wholesale ~30 times a second, so it is raw
// (not deeply proxied) state.
class LiveFrame {
  colors = $state.raw([]);
}
export const live = new LiveFrame();

let history = [];
let savedConfig = null; // parsed copy of what is on disk
let coalesceKey = null;
let coalesceTimer = 0;

export const effectsById = () => Object.fromEntries(app.effects.map((e) => [e.id, e]));
export const labelSet = () => new Set(app.geo.keys.map((k) => k.label));
export const dirty = () => app.draft && canon(app.draft) !== app.savedSnap;
export const unapplied = () => app.draft && app.editing && canon(app.draft.profiles[app.editing]) !== app.appliedSnap;
export const allIssues = () => [...app.errors, ...app.serverIssues];
export const hasErrors = () => allIssues().some((e) => e.level !== 'warn');

function adopt(config) {
  app.draft = config;
  app.savedSnap = canon(config);
  savedConfig = JSON.parse(JSON.stringify(config));
  history = [app.savedSnap];
  app.historyIndex = 0;
  app.historyLength = 1;
  coalesceKey = null;
  revalidate();
}

export async function boot() {
  try {
    const init = await backend.load();
    app.effects = init.effects;
    app.geo = buildGeometry(init.layout, { keycodes: init.keycodes || [] });
    app.status = init.status;
    app.recent = init.recent;
    app.brightness = init.status.brightness ?? 100;
    app.favorites = init.ui?.favorites ?? [];
    app.tags = init.ui?.tags ?? {};
    app.warnings = init.warnings ?? [];
    app.settingsSchema = init.settings ?? [];
    adopt(init.config);
    app.editing = init.status.profile && init.config.profiles[init.status.profile]
      ? init.status.profile : Object.keys(init.config.profiles)[0];
    app.appliedSnap = canon(app.draft.profiles[app.editing]);
    app.ready = true;
    app.offline = false;
    backend.onLive((colors) => { live.colors = colors; });
    backend.on({
      status: (s) => {
        app.status = s;
        app.connection = 'ok';
        if (typeof s.brightness === 'number' && !brightnessPending) app.brightness = s.brightness;
      },
      recent: (r) => { app.recent = r; },
      open: () => { app.connection = 'ok'; },
      error: () => { app.connection = 'lost'; },
      restarting: () => { app.connection = 'restarting'; },
      reset: () => { app.connection = 'ok'; },
    });
  } catch (err) {
    app.offline = true;
    app.offlineReason = String(err?.message || err);
  }
}

export function revalidate() {
  app.errors = downgradeExisting(validateConfig(app.draft, effectsById(), labelSet(), app.settingsSchema), app.draft, savedConfig);
  scheduleServerCheck();
}

// The daemon runs its real loader over the draft a moment after typing stops.
let serverTimer = 0;
let serverToken = 0;
function scheduleServerCheck() {
  clearTimeout(serverTimer);
  if (!dirty()) { app.serverIssues = []; return; }
  serverTimer = setTimeout(async () => {
    if (app.errors.some((e) => e.level !== 'warn')) return; // client check already says no
    const mine = ++serverToken;
    app.serverChecking = true;
    try {
      const res = await backend.validate(clone(app.draft));
      if (mine !== serverToken) return;
      // Only what the browser cannot know: loader errors and warnings.
      app.serverIssues = (res.issues || []).filter((i) => !i.path).map((i) => ({ ...i, path: 'config' }));
    } catch {
      // A failed check is not a config error; the save will check again.
    } finally {
      if (mine === serverToken) app.serverChecking = false;
    }
  }, 700);
}

// Mutate the draft. `key` coalesces a run of edits (a slider drag) into one
// undo step.
export function edit(fn, { key = null } = {}) {
  const now = performance.now();
  const sameRun = key && key === coalesceKey && now - coalesceTimer < 800;
  fn(app.draft);
  coalesceKey = key;
  coalesceTimer = now;
  const s = canon(app.draft);
  if (sameRun && app.historyIndex > 0) {
    history[app.historyIndex] = s;
  } else {
    history = history.slice(0, app.historyIndex + 1);
    history.push(s);
    if (history.length > 300) history.shift();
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

// --- The keyboard ----------------------------------------------------------
//
// While you edit a profile with live update on, the keyboard shows your draft
// of it (a "live edit"), whatever window is focused. It stays until you save,
// discard, or press "Resume automatic switching".

let liveTimer = 0;
let liveInFlight = false;
let livePending = false;
function profileErrors(name) {
  return app.errors.some((e) => e.level !== 'warn' && (e.path === `profiles.${name}` || e.path.startsWith(`profiles.${name}.`)));
}
export function pushLive() {
  const name = app.editing;
  if (!name || !app.draft.profiles[name] || app.view !== 'editor') return;
  if (profileErrors(name)) return; // never send something the loader would reject
  clearTimeout(liveTimer);
  liveTimer = setTimeout(sendLive, 16);
}
async function sendLive() {
  // One request at a time; a burst of slider events collapses into the last.
  if (liveInFlight) { livePending = true; return; }
  const name = app.editing;
  const prof = app.draft.profiles[name];
  if (!prof) return;
  liveInFlight = true;
  try {
    await backend.live(name, clone(prof.layers), clone(app.draft.zones));
    app.appliedSnap = canon(prof);
  } catch (err) {
    toast(`The keyboard rejected that: ${err.message}`, { kind: 'err' });
  } finally {
    liveInFlight = false;
    if (livePending) { livePending = false; sendLive(); }
  }
}

export async function applyNow() {
  if (profileErrors(app.editing)) { toast('Fix the highlighted problems first', { kind: 'err' }); return; }
  await sendLive();
  toast(`Showing your edit of ${app.editing} on the keyboard`, { kind: 'ok' });
}
export function revert() {
  if (!app.appliedSnap) return;
  edit((d) => { d.profiles[app.editing] = JSON.parse(app.appliedSnap); });
  toast('Reverted to what the keyboard shows', { kind: 'info' });
}
export async function resumeAuto() {
  await backend.liveClear().catch(() => {});
  toast('The keyboard follows the focused window again', { kind: 'info', short: true });
}

export async function save() {
  if (hasErrors()) { toast('Nothing was saved: fix the highlighted problems first', { kind: 'err' }); return; }
  app.saving = true;
  try {
    const res = await backend.save(clone(app.draft));
    const editing = app.editing;
    adopt(res.config);
    if (!app.draft.profiles[editing]) app.editing = Object.keys(app.draft.profiles)[0];
    const files = (res.files || []).length;
    toast(files ? `Saved: ${res.changes?.join(', ') || `${files} file(s)`}` : 'Saved (nothing needed to change on disk)', { kind: 'ok', timeout: 5000 });
    // The edit is on disk now, so the live override can give way to it.
    if (app.status.live_profile) {
      await backend.liveClear().catch(() => {});
      if (app.draft.profiles[editing] && app.view === 'editor') await backend.command(`profile ${editing}`).catch(() => {});
    }
    app.appliedSnap = canon(app.draft.profiles[app.editing]);
  } catch (err) {
    const first = err.body?.issues?.find((i) => i.level !== 'warn');
    if (err.body?.issues) app.serverIssues = err.body.issues.filter((i) => !i.path).map((i) => ({ ...i, path: 'config' }));
    toast(`Not saved: ${first?.message || err.message}`, { kind: 'err', timeout: 9000 });
  } finally {
    app.saving = false;
  }
}

export function discard() {
  adopt(JSON.parse(app.savedSnap));
  // Sliders that act live (LED correction) go back to what is saved too.
  if (app.draft.device?.color_balance) backend.led(app.draft.device.color_balance, app.draft.device.gamma ?? 1).catch(() => {});
  app.serverIssues = [];
  if (app.status.live_profile) backend.liveClear().catch(() => {});
  app.appliedSnap = app.editing ? canon(app.draft.profiles[app.editing]) : '';
  toast('Discarded unsaved changes', { kind: 'info' });
}

export function setLiveMode(on) {
  app.liveMode = on;
  try { localStorage.setItem('sino.live', on ? '1' : '0'); } catch {}
  if (on) pushLive();
  toast(on ? 'Live update on: edits reach the keyboard instantly' : 'Live update off: edits show on screen until you Apply', { kind: 'info' });
}

let brightnessTimer = 0;
let brightnessPending = false;
export function setBrightness(v) {
  app.brightness = v;
  brightnessPending = true;
  clearTimeout(brightnessTimer);
  brightnessTimer = setTimeout(async () => {
    await backend.brightness(v).catch(() => {});
    brightnessPending = false;
  }, 60);
}

let toastId = 0;
export function toast(message, { kind = 'info', timeout = 3200, action = null, short = false } = {}) {
  const id = ++toastId;
  app.toasts = [...app.toasts.slice(-3), { id, message, kind, action }];
  setTimeout(() => dismissToast(id), short ? 1500 : timeout);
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
  app.appliedSnap = app.draft.profiles[name] ? canon(app.draft.profiles[name]) : '';
  go('editor');
}

export function setTheme(t) {
  app.theme = t;
  document.documentElement.dataset.theme = t;
  try { localStorage.setItem('sino.theme', t); } catch {}
}

export function toggleFavorite(name) {
  app.favorites = app.favorites.includes(name) ? app.favorites.filter((n) => n !== name) : [...app.favorites, name];
  backend.saveUi({ favorites: app.favorites, tags: app.tags }).catch(() => {});
}

export { backend };
