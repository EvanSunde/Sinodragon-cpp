// Profile and layer operations shared by the gallery, editor, effect library
// and command palette.
import { app, edit, toast, editProfile, backend, canon } from './state.svelte.js';

export const REACTION_GROUP = 'Reacting to typing';
const REACTION_GROUPS = new Set([REACTION_GROUP, 'Own reaction', 'Reactive']);

export function defaultsFor(effectId) {
  const eff = app.effects.find((e) => e.id === effectId);
  const params = {};
  for (const p of eff?.params || []) {
    // Reaction settings stay unset: the effect's own default applies, and
    // writing any reactive_* key would switch reactions on for effects (like
    // a static colour) that are calm by default.
    if (p.optional || p.key.startsWith('reactive') || REACTION_GROUPS.has(p.group)) continue;
    params[p.key] = Array.isArray(p.default) ? [...p.default] : p.default;
  }
  return params;
}

export function addLayer(profile, effectId) {
  edit((d) => {
    d.profiles[profile].layers.push({ type: effectId, params: defaultsFor(effectId), zones: [], keys: [], blend: 'normal', opacity: 1, enabled: true });
  });
  app.selectedLayer = app.draft.profiles[profile].layers.length - 1;
  const eff = app.effects.find((e) => e.id === effectId);
  toast(`Added ${eff?.name ?? effectId} to ${profile}`, { kind: 'ok' });
}

export function uniqueName(base) {
  let name = base.replace(/[^A-Za-z0-9_-]/g, '_') || 'profile';
  if (!app.draft.profiles[name]) return name;
  let i = 2;
  while (app.draft.profiles[`${name}_${i}`]) i++;
  return `${name}_${i}`;
}

export function newProfile(effectId = 'liquid_plasma') {
  const name = uniqueName('new_profile');
  edit((d) => {
    d.profiles[name] = { source: 'ui', layers: [{ type: effectId, params: defaultsFor(effectId), zones: [], keys: [], blend: 'normal', opacity: 1, enabled: true }] };
  });
  editProfile(name);
  toast(`Created ${name}`, { kind: 'ok' });
  return name;
}

export function duplicateProfile(name) {
  const copy = uniqueName(`${name}_copy`);
  edit((d) => { d.profiles[copy] = { ...JSON.parse(JSON.stringify(d.profiles[name])), source: 'ui' }; });
  toast(`Duplicated as ${copy}`, { kind: 'ok' });
  return copy;
}

export function renameProfile(oldName, newName) {
  if (!newName || newName === oldName) return false;
  if (!/^[A-Za-z0-9_-]+$/.test(newName)) { toast('Use letters, digits, _ and - only', { kind: 'err' }); return false; }
  if (app.draft.profiles[newName]) { toast(`${newName} already exists`, { kind: 'err' }); return false; }
  edit((d) => {
    const entries = Object.entries(d.profiles).map(([k, v]) => [k === oldName ? newName : k, v]);
    d.profiles = Object.fromEntries(entries);
    for (const m of Object.values(d.mappings)) if (m.profile === oldName) m.profile = newName;
    for (const r of d.title_rules) if (r.profile === oldName) r.profile = newName;
    if (d.default_profile === oldName) d.default_profile = newName;
  });
  if (app.editing === oldName) app.editing = newName;
  if (app.favorites.includes(oldName)) app.favorites = app.favorites.map((f) => (f === oldName ? newName : f));
  toast(`Renamed to ${newName} (app mappings updated)`, { kind: 'ok' });
  return true;
}

export function deleteProfile(name) {
  const removed = JSON.parse(JSON.stringify(app.draft.profiles[name]));
  const users = Object.entries(app.draft.mappings).filter(([, m]) => m.profile === name).map(([c]) => c);
  edit((d) => { delete d.profiles[name]; });
  if (app.editing === name) app.editing = Object.keys(app.draft.profiles)[0];
  toast(`Deleted ${name}${users.length ? ` (still mapped from ${users.join(', ')})` : ''}`, {
    kind: 'info', timeout: 7000,
    action: { label: 'Undo', run: () => edit((d) => { d.profiles[name] = removed; }) },
  });
}

export function setDefault(name) {
  edit((d) => { d.default_profile = name; });
  toast(`${name} is now the default profile`, { kind: 'ok' });
}

// Show a profile on the keyboard now. A saved profile is switched to like
// `sinoctl profile`; one with unsaved changes (or never saved) is shown as a
// live edit, since the daemon does not have it yet.
export async function activate(name) {
  const draft = app.draft.profiles[name];
  const saved = JSON.parse(app.savedSnap).profiles?.[name];
  try {
    if (!saved || canon(saved) !== canon(draft)) {
      await backend.live(name, JSON.parse(JSON.stringify(draft.layers)), JSON.parse(JSON.stringify(app.draft.zones)));
      toast(`Showing your unsaved ${name} on the keyboard`, { kind: 'ok', short: true });
      return;
    }
    if (app.status.live_profile) await backend.liveClear();
    const reply = await backend.command(`profile ${name}`);
    toast(reply.startsWith('Activated') ? `Showing ${name} on the keyboard until the next window switch` : reply, { kind: 'ok' });
  } catch (err) {
    toast(err.message, { kind: 'err' });
  }
}

// Vary the selected layer within sensible ranges. Colours come from a fresh
// palette generated from the wallpaper (any harmony), so a roll always suits
// the desktop; numbers stay in the middle of their ranges.
export async function randomize(profile, index) {
  const layer = app.draft.profiles[profile]?.layers[index];
  const eff = app.effects.find((e) => e.id === layer?.type);
  if (!eff) return;
  let palette = {};
  let seed = null;
  try {
    const res = await backend.palettes(eff.id, { harmony: 'random' });
    palette = res.palettes?.[0]?.values ?? {};
    seed = res.seed;
  } catch {
    // No palette (daemon too old or busy): numbers only.
  }
  const rnd = (a, b) => a + Math.random() * (b - a);
  edit((d) => {
    const L = d.profiles[profile].layers[index];
    for (const p of eff.params) {
      if (p.group === 'Advanced' || REACTION_GROUPS.has(p.group) || p.key in palette) continue;
      if (p.type === 'float' || p.type === 'int') {
        // Stay in the middle of the range: the extremes are rarely pretty.
        const span = p.max - p.min;
        let v = rnd(p.min + span * 0.15, p.min + span * 0.7);
        v = p.type === 'int' ? Math.round(v) : Math.round(v / (p.step || 0.01)) * (p.step || 0.01);
        L.params[p.key] = +v.toFixed(4);
      }
      // Colours not in the palette carry meaning (a meter's red, a status
      // light's green), so they are left alone.
    }
    Object.assign(L.params, JSON.parse(JSON.stringify(palette)));
    // The rolled colours are the layer's own now, not "follow the wallpaper".
    if (Object.keys(palette).length) delete L.params.theme;
  }, { label: 'Randomize' });
  toast(Object.keys(palette).length
    ? `Randomized with wallpaper colours (seed ${seed}). Ctrl+Z to go back.`
    : 'Randomized. Ctrl+Z to go back.', { kind: 'info', short: true });
}
