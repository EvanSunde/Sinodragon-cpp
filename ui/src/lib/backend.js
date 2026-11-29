// The daemon's API. Pages are served by the daemon itself, so requests are
// same-origin and carry the session cookie set when `sinoctl ui` opened us.
// `npm run dev -- --mode mock` (or ?mock in the dev server) uses fake data.
import { mockBackend } from './mock-backend.js';

const CLIENT = Math.random().toString(36).slice(2, 12);

function decode(b64) {
  const bin = atob(b64);
  const out = new Array(bin.length / 3);
  for (let i = 0, k = 0; k < out.length; i += 3, k++) out[k] = [bin.charCodeAt(i), bin.charCodeAt(i + 1), bin.charCodeAt(i + 2)];
  return out;
}

class ApiError extends Error {
  constructor(message, status, body) { super(message); this.status = status; this.body = body; }
}

async function request(path, body) {
  let res;
  try {
    res = await fetch(path, body === undefined ? { credentials: 'same-origin' } : {
      method: 'POST', credentials: 'same-origin',
      headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body),
    });
  } catch (err) {
    throw new ApiError('Cannot reach the daemon. Is it running?', 0, null);
  }
  let data = null;
  try { data = await res.json(); } catch {}
  if (!res.ok) throw new ApiError(data?.error || data?.issues?.[0]?.message || `HTTP ${res.status}`, res.status, data);
  return data;
}

function realBackend() {
  const previews = new Map(); // id -> { layers, zones, fps, cb, sent }
  let live = null; // last live edit, re-sent after a daemon restart
  let handlers = {};
  let liveCb = null;
  let source = null;

  function sendPreview(id) {
    const p = previews.get(id);
    if (!p) return;
    request('/api/preview', { client: CLIENT, id, layers: p.layers, zones: p.zones, fps: p.fps })
      .catch((err) => p.onError?.(err));
  }

  function connect() {
    source?.close();
    source = new EventSource(`/api/events?client=${CLIENT}`);
    source.addEventListener('open', () => {
      handlers.open?.();
      // A fresh stream has no previews on the daemon side yet.
      for (const id of previews.keys()) sendPreview(id);
    });
    source.addEventListener('error', () => handlers.error?.());
    source.addEventListener('frame', (e) => liveCb?.(decode(JSON.parse(e.data).rgb)));
    source.addEventListener('preview', (e) => {
      const { id, rgb } = JSON.parse(e.data);
      previews.get(id)?.cb(decode(rgb));
    });
    source.addEventListener('status', (e) => handlers.status?.(JSON.parse(e.data)));
    source.addEventListener('recent', (e) => handlers.recent?.(JSON.parse(e.data)));
    source.addEventListener('restarting', () => handlers.restarting?.());
    source.addEventListener('reset', () => {
      for (const id of previews.keys()) sendPreview(id);
      if (live) request('/api/live', live).catch(() => {});
      handlers.reset?.();
    });
  }

  return {
    mock: false,
    async load() {
      // Drop the one-time token from the address bar and history.
      if (location.search.includes('token=')) history.replaceState(null, '', location.pathname);
      const data = await request('/api/bootstrap');
      connect();
      return data;
    },
    on(h) { handlers = { ...handlers, ...h }; },
    onLive(cb) { liveCb = cb; },
    preview(id, layers, zones, fps, cb) {
      const prev = previews.get(id);
      const key = JSON.stringify([layers, zones, fps]);
      previews.set(id, { layers, zones, fps, cb, key });
      if (!prev || prev.key !== key) sendPreview(id);
    },
    dropPreview(id) {
      if (!previews.delete(id)) return;
      request('/api/preview', { client: CLIENT, id, remove: true }).catch(() => {});
    },
    async live(profile, layers, zones) {
      live = { client: CLIENT, profile, layers, zones };
      return request('/api/live', live);
    },
    async liveClear() {
      live = null;
      return request('/api/live', { client: CLIENT, clear: true });
    },
    async command(cmd) { return (await request('/api/command', { command: cmd })).reply; },
    async brightness(v) { return request('/api/brightness', { value: v }); },
    async validate(config) { return request('/api/validate', { config }); },
    async save(config) { return request('/api/save', { config }); },
    async exportProfile(name, profile) { return (await request('/api/export', { name, profile })).toml; },
    async importToml(text) {
      try { return await request('/api/import', { toml: text }); } catch (err) { if (err.body?.issues) return err.body; throw err; }
    },
    async saveUi(state) { return request('/api/ui-state', state); },
    async palettes(effect, opts = {}) { return request('/api/palettes', { effect, ...opts }); },
    async led(color_balance, gamma) { return request('/api/led', { color_balance, gamma }); },
    async testPress(key) { return request('/api/test-press', key ? { key } : {}); },
  };
}

const useMock = import.meta.env.MODE === 'mock' || (import.meta.env.DEV && location.search.includes('mock'));
export const backend = useMock ? mockBackend() : realBackend();
