// Mock backend for the clickable mockup: fake data, no daemon.
import data from './mock-config.json';
import { EFFECTS } from './mock-effects.js';

const wait = (ms) => new Promise((r) => setTimeout(r, ms));

function toDraft(d) {
  const shortcuts = {};
  for (const [name, sc] of Object.entries(d.shortcuts)) {
    const { color, ...combos } = sc;
    shortcuts[name] = { color: color || '', combos };
  }
  const profiles = {};
  for (const [name, p] of Object.entries(d.profiles)) {
    profiles[name] = { layers: p.layers.map((l) => ({ ...l, enabled: true })), source: name.endsWith('_game') ? 'config' : 'config' };
  }
  return {
    profiles,
    zones: d.zones,
    mappings: d.mappings,
    title_rules: [
      { contains: 'YouTube', class: 'zen', profile: 'liquid_d', shortcut: '' },
      { contains: 'Pull Request', class: '', profile: 'coding', shortcut: 'zen' },
    ],
    shortcuts,
    default_profile: d.default_profile,
    default_shortcut: 'default',
  };
}

const now = () => Date.now() / 1000;
const recent = [
  { class: 'zen', title: 'Sinodragon configurator — Zen Browser', last: now() - 2, count: 412 },
  { class: 'kitty', title: 'nvim src/runtime.cpp', last: now() - 40, count: 388 },
  { class: 'Code', title: 'runtime.cpp — keyboard_configurator', last: now() - 300, count: 120 },
  { class: 'org.kde.dolphin', title: 'Downloads — Dolphin', last: now() - 900, count: 64 },
  { class: 'steam', title: 'Steam', last: now() - 3600, count: 12 },
  { class: 'org.kde.okular', title: 'datasheet.pdf — Okular', last: now() - 7200, count: 30 },
  { class: 'discord', title: '#general — Discord', last: now() - 9000, count: 55 },
  { class: 'org.kde.kate', title: 'config.toml — Kate', last: now() - 20000, count: 9 },
];

let statusCb = () => {};
let recentCb = () => {};
let focusI = 0;
setInterval(() => {
  focusI = (focusI + 1) % 4;
  const w = recent[focusI];
  w.last = now();
  recentCb([...recent].sort((a, b) => b.last - a.last).map((r) => ({ ...r })));
  statusCb({ window: { class: w.class, title: w.title } });
}, 9000);

export const backend = {
  mock: true,
  async load() {
    await wait(250);
    if (location.hash.includes('offline')) throw new Error('connect ECONNREFUSED 127.0.0.1');
    return {
      effects: EFFECTS,
      layout: data.layout,
      keycodes: data.keycodes,
      transpose: null,
      config: toDraft(data),
      status: {
        version: '0.9.0',
        device: { name: 'Redragon', connected: true, vid: '0x258a', pid: '0x0049', transport: 'hidapi' },
        compositor: { name: 'niri', connected: true, socket: '$XDG_RUNTIME_DIR/niri.wayland-1.sock' },
        input: { devices: ['Redragon Keyboard', 'Redragon Keyboard Consumer Control'], watching: true },
        profile: 'liquid_n',
        window: { class: 'zen', title: 'Sinodragon configurator — Zen Browser' },
        brightness: 80,
        fps: 10,
        config_path: '~/.config/sinodragon/config.toml',
        profiles_dir: '~/.config/sinodragon/profiles.d',
        watching_config: true,
      },
      recent: recent.map((r) => ({ ...r })),
      games: ['snake', 'tetris', 'pong', 'life', 'connect4', 'breakout', 'flappy', 'simon', 'reaction'],
      chroma: { listening: true, port: 54235, mode: 'auto', apps: [{ title: 'Cyberpunk 2077', last_frame: now() - 3 }] },
      ui: { favorites: ['liquid_n', 'deepfocus', 'storm', 'smoke_cyber'], tags: {} },
    };
  },
  async apply() { await wait(30); },
  async save() { await wait(400); return { message: 'Saved 2 profiles to profiles.d' }; },
  async brightness() {},
  async saveUi() {},
  async command(cmd) { await wait(80); return `ok: ${cmd}`; },
  async exportProfile(name, prof) {
    const lines = [];
    for (const l of prof.layers) {
      lines.push(`[[profiles.${name}.layers]]`, `  type = "${l.type}"`);
      if (l.zones?.length) lines.push(`  zones = [${l.zones.map((z) => `"${z}"`).join(', ')}]`);
      if (l.keys?.length) lines.push(`  keys = [${l.keys.map((z) => `"${z}"`).join(', ')}]`);
      if (l.blend && l.blend !== 'normal') lines.push(`  blend = "${l.blend}"`);
      if ((l.opacity ?? 1) !== 1) lines.push(`  opacity = ${l.opacity}`);
      for (const [k, v] of Object.entries(l.params)) {
        lines.push(`  ${k} = ${Array.isArray(v) ? `[${v.map((x) => JSON.stringify(x)).join(', ')}]` : JSON.stringify(v)}`);
      }
      lines.push('');
    }
    return lines.join('\n');
  },
  async importToml(text) {
    await wait(120);
    const m = /\[\[profiles\.([A-Za-z0-9_-]+)\.layers\]\]/.exec(text);
    if (!m) throw new Error('line 1: expected a [[profiles.<name>.layers]] table');
    return { name: m[1], profile: { layers: [{ type: 'static_color', params: { color: '#ff00ff' }, zones: [], keys: [], blend: 'normal', opacity: 1, enabled: true }] } };
  },
  onStatus(cb) { statusCb = cb; },
  onRecent(cb) { recentCb = cb; },
};
