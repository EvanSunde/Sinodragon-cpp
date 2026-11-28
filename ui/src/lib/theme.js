// Wallpaper colours (the daemon's [theme]): `@accent` and friends can stand in
// for any colour, and resolve to whatever the current wallpaper gives.
import { app } from './state.svelte.js';

export const isToken = (v) => typeof v === 'string' && /^@[A-Za-z0-9_]+$/.test(v.trim());

export function themeColors() {
  return app.status?.theme?.colors ?? [];
}

// A CSS colour for a setting's value: hex as is, a token as the colour it
// stands for (grey when the theme has no such name, as the loader falls back).
export function cssColor(v, fallback = '#000000') {
  if (typeof v !== 'string') return fallback;
  const t = v.trim();
  if (/^#[0-9a-f]{6}$/i.test(t)) return t;
  if (isToken(t)) {
    const name = t.slice(1);
    return themeColors().find((c) => c.name === name)?.hex ?? themeColors().find((c) => c.name === 'accent')?.hex ?? '#888888';
  }
  return fallback;
}

// The colour-valued entries of a palette response, flattened for a swatch strip.
export function paletteSwatches(values) {
  const out = [];
  for (const v of Object.values(values || {})) {
    if (Array.isArray(v)) out.push(...v.filter((x) => typeof x === 'string'));
    else if (typeof v === 'string' && /^#|^@/.test(v)) out.push(v);
  }
  return out;
}
