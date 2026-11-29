// Fake daemon for the mockup and for working on the UI without one:
// `npm run dev -- --mode mock`. Effects are approximated in the browser.
import data from './mock-bootstrap.json';
import { renderLayers } from './sim.js';
import { buildGeometry } from './layout.js';

const wait = (ms) => new Promise((r) => setTimeout(r, ms));

export function mockBackend() {
  let handlers = {};
  let liveCb = null;
  let liveLayers = null;
  const previews = new Map();
  let geo = null;
  let config = JSON.parse(JSON.stringify(data.config));
  let status = JSON.parse(JSON.stringify(data.status));
  const recent = JSON.parse(JSON.stringify(data.recent));
  const t0 = performance.now();

  function tick() {
    const t = (performance.now() - t0) / 1000;
    const layers = liveLayers ?? config.profiles[status.profile]?.layers ?? [];
    liveCb?.(renderLayers(layers, geo, config.zones, t).colors);
    for (const p of previews.values()) {
      if (t - (p.last || 0) < 1 / p.fps) continue;
      p.last = t;
      p.cb(renderLayers(p.layers, geo, p.zones || config.zones, t).colors);
    }
  }

  return {
    mock: true,
    async load() {
      await wait(200);
      if (location.hash.includes('offline')) throw new Error('connect ECONNREFUSED 127.0.0.1');
      geo = buildGeometry(data.layout);
      setInterval(tick, 50);
      let i = 0;
      setInterval(() => {
        i = (i + 1) % Math.max(1, Math.min(4, recent.length));
        const w = recent[i];
        if (!w) return;
        w.last = Date.now() / 1000;
        status = { ...status, window: { class: w.class, title: w.title } };
        handlers.recent?.([...recent].sort((a, b) => b.last - a.last));
        handlers.status?.(status);
      }, 9000);
      return JSON.parse(JSON.stringify({ ...data, config, status }));
    },
    on(h) { handlers = { ...handlers, ...h }; },
    onLive(cb) { liveCb = cb; },
    preview(id, layers, zones, fps, cb) { previews.set(id, { layers, zones, fps, cb }); },
    dropPreview(id) { previews.delete(id); },
    async live(profile, layers) { liveLayers = layers; status = { ...status, live_profile: profile }; handlers.status?.(status); },
    async liveClear() { liveLayers = null; status = { ...status, live_profile: '' }; handlers.status?.(status); },
    async command(cmd) {
      await wait(60);
      const [verb, arg] = cmd.split(' ');
      if (verb === 'profile') { status = { ...status, profile: arg, profile_reason: 'it was chosen by hand' }; handlers.status?.(status); }
      if (verb === 'game') { status = { ...status, game: arg === 'stop' ? '' : arg }; handlers.status?.(status); }
      return `ok: ${cmd}`;
    },
    async brightness(v) { status = { ...status, brightness: v }; },
    async validate() { await wait(80); return { ok: true, issues: [], changes: [] }; },
    async save(next) { await wait(300); config = JSON.parse(JSON.stringify(next)); return { ok: true, config, changes: ['(mockup) nothing written'], reload: 'Mockup: nothing was written.' }; },
    async exportProfile(name, prof) {
      return prof.layers.map((l) => [`[[profiles.${name}.layers]]`, `  type = "${l.type}"`,
        ...Object.entries(l.params).map(([k, v]) => `  ${k} = ${JSON.stringify(v)}`)].join('\n')).join('\n\n') + '\n';
    },
    async importToml(text) {
      await wait(100);
      const m = /\[\[profiles\.([A-Za-z0-9_-]+)\.layers\]\]/.exec(text);
      if (!m) return { ok: false, issues: [{ path: '', line: 1, message: 'Expected [[profiles.<name>.layers]] tables.' }] };
      return { ok: true, issues: [], profiles: { [m[1]]: { layers: [{ type: 'static_color', params: { color: '#ff00ff' }, zones: [], keys: [], blend: 'normal', opacity: 1, enabled: true }] } } };
    },
    async saveUi() {},
    async palettes(effect, { harmony, seed } = {}) {
      const s = seed ?? Math.floor(Math.random() * 99999);
      const hs = harmony ? [harmony] : ['wallpaper', 'analogous', 'complementary', 'split', 'triad', 'mono'];
      const hue = (n) => `hsl(${(s * 37 + n) % 360} 90% 55%)`;
      const hex = (h) => { const c = document.createElement('canvas').getContext('2d'); c.fillStyle = h; return c.fillStyle; };
      return { seed: s, palettes: hs.map((h, i) => ({ harmony: h, values: { colors: ['#050208', hex(hue(i * 40)), hex(hue(i * 40 + 120))] } })) };
    },
    async led() {},
    async testPress() { return { key: 'F' }; },
  };
}
