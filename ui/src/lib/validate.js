// Live check. Runs on every edit, in the browser, against the effect schemas
// and the board's key labels, so errors show while typing. The daemon runs the
// real loader over the result again before anything is written to disk.

const HEX = /^#[0-9a-fA-F]{6}$/;
// A colour may also be a wallpaper colour such as @accent.
const COLOR = /^(#[0-9a-fA-F]{6}|@[A-Za-z0-9_]+)$/;
export const NAME_RE = /^[A-Za-z0-9_-]+$/;

export function validateLayer(layer, effect, ctx, path) {
  const out = [];
  if (!effect) {
    out.push({ path: `${path}.type`, message: `Unknown effect "${layer.type}".` });
    return out;
  }
  const byKey = Object.fromEntries(effect.params.map((p) => [p.key, p]));
  for (const [key, value] of Object.entries(layer.params || {})) {
    if (key === 'theme') {
      // "Match wallpaper": true / false / "primary" / "tertiary".
      if (![true, false, 'primary', 'tertiary', 'true', 'false'].includes(value)) {
        out.push({ path: `${path}.params.theme`, message: 'theme must be on, off, "primary" or "tertiary".' });
      }
      continue;
    }
    const p = byKey[key];
    const at = `${path}.params.${key}`;
    if (!p) {
      out.push({ path: at, message: `"${key}" is not a setting of ${effect.name}; it will be ignored.`, level: 'warn' });
      continue;
    }
    out.push(...validateValue(p, value, ctx, at));
  }
  for (const z of layer.zones || []) {
    if (!ctx.zones[z]) out.push({ path: `${path}.zones`, message: `Zone "${z}" does not exist.` });
  }
  for (const k of layer.keys || []) {
    if (!ctx.labels.has(k)) out.push({ path: `${path}.keys`, message: `"${k}" is not a key on this board.` });
  }
  const op = layer.opacity ?? 1;
  if (!(op >= 0 && op <= 1)) out.push({ path: `${path}.opacity`, message: 'Opacity must be between 0 and 1.' });
  return out;
}

export function validateValue(p, value, ctx, at) {
  const out = [];
  const range = (n) => {
    if (p.min !== undefined && n < p.min) out.push({ path: at, message: `${n} is below the minimum ${p.min}.` });
    if (p.max !== undefined && n > p.max) out.push({ path: at, message: `${n} is above the maximum ${p.max}.` });
  };
  switch (p.type) {
    case 'float': {
      const n = Number(value);
      if (value === '' || Number.isNaN(n)) out.push({ path: at, message: `"${value}" is not a number.` });
      else range(n);
      break;
    }
    case 'int': {
      const n = Number(value);
      if (!Number.isInteger(n)) out.push({ path: at, message: `"${value}" is not a whole number.` });
      else range(n);
      break;
    }
    case 'bool':
      if (typeof value !== 'boolean') out.push({ path: at, message: 'Must be true or false.' });
      break;
    case 'color':
      if (!COLOR.test(String(value))) out.push({ path: at, message: `"${value}" is not a colour like #FF8800 or @accent.` });
      break;
    case 'colors': {
      const list = Array.isArray(value) ? value : String(value).split(',');
      if (!list.length) out.push({ path: at, message: 'Needs at least one colour.' });
      list.forEach((v, idx) => {
        if (!COLOR.test(String(v).trim())) out.push({ path: at, message: `Colour ${idx + 1} ("${v}") is not like #FF8800 or @accent.` });
      });
      break;
    }
    case 'enum': {
      const opts = (p.options || []).map((o) => (typeof o === 'string' ? o : o.value));
      if (opts.length && !opts.includes(value) && !p.open) out.push({ path: at, message: `"${value}" is not one of ${opts.join(', ')}.` });
      // An open colour choice also takes #RRGGBB (reactive_color).
      if (p.open && p.key.includes('color') && !opts.includes(value) && !HEX.test(String(value))) {
        out.push({ path: at, message: `"${value}" is not ${opts.join(', ')} or a colour like #FF8800.` });
      }
      break;
    }
    case 'keys': {
      const list = Array.isArray(value) ? value : String(value).split(',').map((s) => s.trim()).filter(Boolean);
      for (const k of list) if (!ctx.labels.has(k)) out.push({ path: at, message: `"${k}" is not a key on this board.` });
      break;
    }
    default:
      break;
  }
  return out;
}

export function validateConfig(draft, effectsById, labels, settingsSchema = []) {
  const ctx = { zones: draft.zones, labels };
  const errors = [];
  for (const [name, prof] of Object.entries(draft.profiles)) {
    if (!NAME_RE.test(name)) errors.push({ path: `profiles.${name}`, message: 'Profile names may only use letters, digits, _ and -.' });
    prof.layers.forEach((layer, i) => {
      errors.push(...validateLayer(layer, effectsById[layer.type], ctx, `profiles.${name}.layers.${i}`));
    });
    if (!prof.layers.length) errors.push({ path: `profiles.${name}`, message: 'This profile has no layers, so the keyboard would go dark.', level: 'warn' });
  }
  for (const [zone, keys] of Object.entries(draft.zones)) {
    if (!NAME_RE.test(zone)) errors.push({ path: `zones.${zone}`, message: 'Zone names may only use letters, digits, _ and -.' });
    // The loader skips unknown labels, and zones are often shared with other
    // boards, so this is a note rather than an error.
    const missing = keys.filter((k) => !labels.has(k));
    if (missing.length) errors.push({ path: `zones.${zone}`, level: 'warn', message: `${missing.join(', ')} ${missing.length > 1 ? 'are' : 'is'} not on this board and will be skipped.` });
  }
  for (const [cls, m] of Object.entries(draft.mappings)) {
    if (m.profile && !draft.profiles[m.profile]) errors.push({ path: `mappings.${cls}`, message: `Profile "${m.profile}" does not exist.` });
    if (m.shortcut && !draft.shortcuts[m.shortcut]) errors.push({ path: `mappings.${cls}`, message: `Shortcut set "${m.shortcut}" does not exist.` });
  }
  draft.title_rules.forEach((r, i) => {
    if (!r.contains) errors.push({ path: `title_rules.${i}.contains`, message: 'A rule needs some title text to match.' });
    if (!r.profile && !r.shortcut) errors.push({ path: `title_rules.${i}.profile`, message: 'A rule needs a profile or a shortcut set.' });
    if (r.profile && !draft.profiles[r.profile]) errors.push({ path: `title_rules.${i}.profile`, message: `Profile "${r.profile}" does not exist.` });
  });
  // Daemon-wide settings, from the schema the daemon sends.
  for (const p of settingsSchema) {
    const v = draft[p.section]?.[p.key];
    if (v === undefined) continue;
    const at = `${p.section}.${p.key}`;
    if (p.type === 'balance') {
      if (!Array.isArray(v) || v.length !== 3 || v.some((x) => typeof x !== 'number' || x < 0 || x > 1)) {
        errors.push({ path: at, message: 'Must be three numbers, red, green and blue, each from 0 to 1.' });
      }
    } else if (p.type === 'enum' && p.open) {
      if (!p.options.includes(v) && !HEX.test(String(v))) errors.push({ path: at, message: `Must be one of ${p.options.join(', ')} or a colour like #202020.` });
    } else if (p.type === 'string') {
      if (typeof v !== 'string') errors.push({ path: at, message: 'Must be text.' });
    } else {
      errors.push(...validateValue(p, v, ctx, at));
    }
  }
  if (draft.default_profile && !draft.profiles[draft.default_profile]) {
    errors.push({ path: 'default_profile', message: `Default profile "${draft.default_profile}" does not exist.` });
  }
  for (const [set, sc] of Object.entries(draft.shortcuts)) {
    for (const [mods, keys] of Object.entries(sc.combos || {})) {
      for (const k of keys) if (!labels.has(k)) errors.push({ path: `shortcuts.${set}.${mods}`, message: `"${k}" is not a key on this board.`, level: 'warn' });
    }
  }
  return errors;
}

// A problem already on disk loads today, so it should not block saving; only
// what the user changed is held to the rules. Mirrors the daemon's check.
export function downgradeExisting(errors, draft, saved) {
  if (!saved) return errors;
  const at = (root, path) => path.split('.').reduce((v, k) => (v == null ? undefined : v[k]), root);
  const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
  return errors.map((e) => {
    if (e.level === 'warn') return e;
    const now = at(draft, e.path);
    if (now !== undefined && same(now, at(saved, e.path))) {
      return { ...e, level: 'warn', message: `${e.message} It is already in your config and loads, so it does not block saving.` };
    }
    return e;
  });
}

export const errorsAt = (errors, prefix) => errors.filter((e) => e.path === prefix || e.path.startsWith(prefix + '.'));
