// Browser-side approximations of the daemon's effects. Used by the mockup and
// as a fallback when the daemon cannot render a preview; the real frames come
// from the daemon over /api/frames.

export function hexToRgb(hex) {
  const m = /^#?([0-9a-f]{6})$/i.exec(String(hex || '').trim());
  if (!m) return [0, 0, 0];
  const n = parseInt(m[1], 16);
  return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
}
export function rgbToHex([r, g, b]) {
  return '#' + [r, g, b].map((v) => Math.max(0, Math.min(255, Math.round(v))).toString(16).padStart(2, '0')).join('');
}
const lerp = (a, b, t) => a + (b - a) * t;
const mix = (a, b, t) => [lerp(a[0], b[0], t), lerp(a[1], b[1], t), lerp(a[2], b[2], t)];
const clamp01 = (v) => Math.max(0, Math.min(1, v));
function hsv(h, s, v) {
  h = ((h % 1) + 1) % 1;
  const i = Math.floor(h * 6), f = h * 6 - i;
  const p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
  const [r, g, b] = [[v, t, p], [q, v, p], [p, v, t], [p, q, v], [t, p, v], [v, p, q]][i % 6];
  return [r * 255, g * 255, b * 255];
}
function gradient(stops, t) {
  if (!stops.length) return [0, 0, 0];
  if (stops.length === 1) return stops[0];
  t = clamp01(t) * (stops.length - 1);
  const i = Math.min(stops.length - 2, Math.floor(t));
  return mix(stops[i], stops[i + 1], t - i);
}
const palette = (v, fallback) => {
  const list = Array.isArray(v) ? v : String(v ?? '').split(',').map((s) => s.trim()).filter(Boolean);
  return (list.length ? list : fallback).map(hexToRgb);
};
const num = (v, d) => (v === undefined || v === '' || isNaN(+v) ? d : +v);

// Deterministic per-key hash.
function hash(i, s = 0) {
  let x = Math.sin(i * 127.1 + s * 311.7) * 43758.5453;
  return x - Math.floor(x);
}
function noise2(x, y) {
  const xi = Math.floor(x), yi = Math.floor(y), xf = x - xi, yf = y - yi;
  const h = (a, b) => hash(a * 57 + b * 131);
  const u = xf * xf * (3 - 2 * xf), v = yf * yf * (3 - 2 * yf);
  return lerp(lerp(h(xi, yi), h(xi + 1, yi), u), lerp(h(xi, yi + 1), h(xi + 1, yi + 1), u), v);
}
function fbm(x, y, oct = 3, pers = 0.5, lac = 2) {
  let a = 1, f = 1, s = 0, n = 0;
  for (let o = 0; o < Math.max(1, oct); o++) { s += a * noise2(x * f, y * f); n += a; a *= pers; f *= lac; }
  return s / n;
}

// Fake keypresses so reactive effects have something to react to.
function fakePresses(t, n = 3) {
  const out = [];
  for (let k = 0; k < n; k++) {
    const period = 1.7 + k * 0.6;
    const age = (t + k * 0.9) % period;
    const seed = Math.floor((t + k * 0.9) / period) + k * 17;
    out.push({ x: hash(seed, 1), y: hash(seed, 2), age });
  }
  return out;
}

const EFFECTS = {
  static_color: (p) => { const c = hexToRgb(p.color ?? '#ffffff'); return () => c; },
  rainbow_wave: (p, t) => {
    const sp = num(p.speed, 0.5), sc = num(p.scale, 0.12) * 8;
    const tint = p.tint ? hexToRgb(p.tint) : null, tm = num(p.tint_mix, 0);
    return (k) => { const c = hsv(k.cx * sc - t * sp * 0.5, 1, 1); return tint ? mix(c, tint, tm) : c; };
  },
  star_matrix: (p, t) => {
    const bg = hexToRgb(p.background ?? '#000000'), st = hexToRgb(p.star ?? '#ffffff');
    const d = num(p.density, 0.2), sp = num(p.speed, 0.5) * 2;
    return (k) => {
      const ph = t * sp + hash(k.index, 3) * 10, cyc = Math.floor(ph), f = ph - cyc;
      const on = hash(k.index, cyc) < d;
      return on ? mix(bg, st, Math.sin(f * Math.PI)) : bg;
    };
  },
  liquid_plasma: (p, t) => {
    const cols = palette(p.colors, ['#000000', '#330000', '#ff4500']);
    const sp = num(p.speed, 0.3), sc = num(p.scale, 1.5), wc = num(p.wave_complexity, 3);
    const presses = p.reactive || p.reactive_ripple || p.reactive_splash ? fakePresses(t) : [];
    return (k) => {
      const x = k.cx * 3 * sc, y = k.cy * 1.2 * sc, tt = t * sp;
      let v = 0;
      for (let i = 1; i <= wc; i++) v += Math.sin(x * i * 0.7 + tt * (1 + i * 0.3) + Math.sin(y * i + tt));
      v = 0.5 + 0.5 * Math.sin(v * 0.9 + y + tt);
      for (const pr of presses) {
        const dd = Math.hypot((k.cx - pr.x) * 2.6, k.cy - pr.y);
        v += 0.6 * Math.exp(-Math.pow((dd - pr.age * 0.8) * 6, 2)) * Math.exp(-pr.age);
      }
      return gradient(cols, v);
    };
  },
  smoke: (p, t) => {
    const lo = hexToRgb(p.color_low ?? '#050505'), hi = hexToRgb(p.color_high ?? '#304040');
    const sp = num(p.speed, 0.3), sc = num(p.scale, 2), dx = num(p.drift_x, 0.1), dy = num(p.drift_y, -0.3);
    const ct = num(p.contrast, 1.2), oct = num(p.octaves, 3), pe = num(p.persistence, 0.5) || 0.5, la = num(p.lacunarity, 2) || 2;
    return (k) => {
      const n = fbm(k.cx * 4 * sc + t * sp * dx * 4 + 10, k.cy * 1.5 * sc + t * sp * dy * 4, oct, pe, la);
      return mix(lo, hi, clamp01((n - 0.5) * ct * 2 + 0.5));
    };
  },
  doom_fire: (p, t) => {
    const sp = num(p.speed, 1);
    const fire = [[0, 0, 0], [90, 10, 0], [220, 60, 0], [255, 160, 20], [255, 240, 160]].map((c) => c);
    return (k) => {
      const h = clamp01((k.cy * 1.1) - 0.15 + (fbm(k.cx * 9, k.cy * 3 - t * sp * 2.2, 2) - 0.5) * 0.9);
      return gradient(fire, h * h * 1.1);
    };
  },
  reactive_ripple: (p, t) => {
    const base = hexToRgb(p.base_color ?? '#000010'), col = hexToRgb(p.color ?? '#00aaff');
    const ws = num(p.wave_speed, 2), dt = num(p.decay_time, 1.5), th = num(p.thickness, 0.2), it = num(p.intensity, 1);
    const pr = fakePresses(t, 2);
    return (k) => {
      let v = 0;
      for (const q of pr) {
        const d = Math.hypot((k.cx - q.x) * 2.6, k.cy - q.y);
        v += Math.exp(-Math.pow((d - q.age * ws * 0.25) / Math.max(0.05, th), 2)) * Math.max(0, 1 - q.age / dt);
      }
      return mix(base, col, clamp01(v * it));
    };
  },
  matrix_rain: (p, t) => {
    const bg = hexToRgb(p.background ?? '#000800'), head = hexToRgb(p.color_head ?? '#ccffcc'), tail = hexToRgb(p.color_tail ?? '#00ff46');
    const sp = num(p.speed, 6), tl = num(p.tail, 3), den = num(p.density, 0.6);
    const right = (p.direction ?? 'down') !== 'down';
    return (k, g) => {
      const lane = right ? k.row : Math.floor(k.cx * g.cols);
      const pos = right ? k.cx * g.cols : k.row;
      const len = right ? g.cols : g.rows;
      if (hash(lane, 9) > den) return bg;
      const head_p = ((t * sp * (0.6 + hash(lane, 4) * 0.8)) + hash(lane, 5) * 20) % (len + tl + 2);
      const d = head_p - pos;
      if (d < 0 || d > tl) return bg;
      if (d < 1) return head;
      return mix(tail, bg, d / tl);
    };
  },
  reaction_diffusion: (p, t) => {
    const a = hexToRgb(p.color_a ?? '#000000'), b = hexToRgb(p.color_b ?? '#c06118'), sp = num(p.speed, 0.3);
    return (k) => {
      const n = fbm(k.cx * 7 + Math.sin(t * sp * 0.4), k.cy * 3 + t * sp * 0.15, 3);
      return mix(a, b, clamp01(Math.sin(n * 18) * 0.5 + 0.5) ** 2);
    };
  },
  space_colonization: (p, t) => {
    const r = hexToRgb(p.color_root ?? '#ff0000'), tip = hexToRgb(p.color_tip ?? '#ffcc00');
    return (k) => {
      const n = fbm(k.cx * 5, k.cy * 2 + 3, 2);
      const grow = ((t * 0.25) % 1.4) - k.cy * 0.6 - Math.abs(k.cx - 0.5) * 0.4;
      const on = n > 0.48 && n < 0.62 && grow > 0;
      return on ? mix(r, tip, clamp01(1 - k.cy)) : [0, 0, 0];
    };
  },
  typing_heatmap: (p, t) => {
    const pal = palette(p.palette, ['#000020', '#0050ff', '#00e0ff', '#ffe000', '#ffffff']);
    return (k) => {
      const common = 'ETAOINSHRDLU Space'.includes(k.label) ? 0.7 : 0.15;
      return gradient(pal, clamp01(common * (0.7 + 0.3 * Math.sin(t + k.index)) * hash(k.index, 7) * 1.6));
    };
  },
  system_meter: (p, t) => {
    const lo = hexToRgb(p.color_low ?? '#00ff40'), mid = hexToRgb(p.color_mid ?? '#ffd000'), hi = hexToRgb(p.color_high ?? '#ff2020');
    const empty = hexToRgb(p.color_empty ?? '#000000');
    const bar = Array.isArray(p.bar_keys) ? p.bar_keys : [];
    const val = 0.45 + 0.25 * Math.sin(t * 0.7 + (p.metric === 'memory' ? 2 : 0));
    return (k) => {
      const i = bar.indexOf(k.label);
      const f = i >= 0 ? (i + 0.5) / bar.length : k.cx;
      if (bar.length && i < 0) return empty;
      return f <= val ? gradient([lo, mid, hi], f) : empty;
    };
  },
  status_light: (p, t) => {
    const keys = Array.isArray(p.keys) ? p.keys : null;
    const c = hexToRgb(p.color_busy ?? '#ffaa00');
    return (k) => (keys && !keys.includes(k.label) ? [0, 0, 0] : mix([0, 0, 0], c, 0.5 + 0.5 * Math.sin(t * 3)));
  },
  pomodoro: (p, t) => {
    const bar = Array.isArray(p.bar_keys) ? p.bar_keys : [];
    const work = hexToRgb(p.color_work ?? '#ff3020'), spent = hexToRgb(p.color_spent ?? '#100000');
    const left = 1 - ((t / 40) % 1);
    return (k) => {
      const i = bar.indexOf(k.label);
      if (bar.length && i < 0) return [0, 0, 0];
      const f = i >= 0 ? (i + 0.5) / bar.length : k.cx;
      return f <= left ? work : spent;
    };
  },
  lightning: (p, t) => {
    const bg = hexToRgb(p.background ?? '#000000'), core = hexToRgb(p.color_core ?? '#e0f0ff'), glow = hexToRgb(p.color_glow ?? '#4060ff');
    const cyc = Math.floor(t / 1.3), age = t % 1.3;
    return (k) => {
      const ox = hash(cyc, 1), path = 0.5 + (fbm(k.cx * 12 + cyc, 3) - 0.5) * 1.2;
      const d = Math.abs(k.cy - path) + Math.abs(k.cx - ox) * 0.3;
      const f = Math.max(0, 1 - age / 0.6);
      return d < 0.12 ? mix(bg, core, f) : d < 0.3 ? mix(bg, glow, f * 0.5) : bg;
    };
  },
  fireworks: (p, t) => {
    const pal = palette(p.palette, ['#ff3060', '#ffd040', '#40ff90', '#40a0ff', '#ff60ff']);
    const bg = hexToRgb(p.background ?? '#000000');
    const pr = fakePresses(t, 3);
    return (k) => {
      let out = bg;
      pr.forEach((q, i) => {
        const d = Math.hypot((k.cx - q.x) * 2.6, k.cy - q.y * 0.6);
        const ring = Math.exp(-Math.pow((d - q.age * 0.5) * 7, 2)) * Math.max(0, 1 - q.age / 1.6);
        out = mix(out, pal[(i + Math.floor(t / 2)) % pal.length], clamp01(ring));
      });
      return out;
    };
  },
  key_map: (p) => () => hexToRgb(p.default ?? p.color ?? '#202020'),
  chroma: (p, t) => (k) => hsv(k.cx * 0.6 + t * 0.05, 0.8, 0.9),
};

// Games: a recognisable still-ish pattern so the gallery shows something.
const GAME = (hue) => (p, t) => (k, g) => {
  const blink = hash(Math.floor(t * 4), k.index) > 0.93;
  const edge = k.row === g.rows - 1 || k.row === 0;
  return blink ? hsv(hue, 0.7, 1) : edge ? hsv(hue, 0.6, 0.25) : [4, 4, 8];
};
for (const [id, hue] of Object.entries({ snake: 0.33, tetris: 0.75, pong: 0.55, life: 0.4, connect4: 0.0, breakout: 0.1, flappy: 0.15, simon: 0.85, reaction: 0.05 })) {
  EFFECTS[id] = GAME(hue);
}

function blend(below, above, mode, opacity) {
  let c;
  switch (mode) {
    case 'add': c = [Math.min(255, below[0] + above[0]), Math.min(255, below[1] + above[1]), Math.min(255, below[2] + above[2])]; break;
    case 'multiply': c = [below[0] * above[0] / 255, below[1] * above[1] / 255, below[2] * above[2] / 255]; break;
    case 'screen': c = [255 - (255 - below[0]) * (255 - above[0]) / 255, 255 - (255 - below[1]) * (255 - above[1]) / 255, 255 - (255 - below[2]) * (255 - above[2]) / 255]; break;
    default: c = above;
  }
  return opacity >= 1 ? c : mix(below, c, opacity);
}

// Which keys a layer covers: all of them, or its zones plus keys.
export function layerMask(layer, geo, zones) {
  const z = layer.zones || [], ks = layer.keys || [];
  if (!z.length && !ks.length) return null;
  const set = new Set(ks);
  for (const name of z) for (const l of zones[name] || []) set.add(l);
  return set;
}

// Renders a profile's layers. Returns { colors: [[r,g,b]...] indexed by packet
// index, owner: layer index that last painted each key }.
export function renderLayers(layers, geo, zones, t, { solo = null } = {}) {
  const n = geo.keys.reduce((m, k) => Math.max(m, k.index + 1), 0);
  const colors = new Array(n).fill(null).map(() => [0, 0, 0]);
  const owner = new Array(n).fill(-1);
  layers.forEach((layer, li) => {
    if (layer.enabled === false) return;
    if (solo !== null && solo !== li) return;
    const make = EFFECTS[layer.type];
    if (!make) return;
    const fn = make(layer.params || {}, t);
    const mask = layerMask(layer, geo, zones);
    const op = layer.opacity ?? 1, mode = layer.blend ?? 'normal';
    for (const k of geo.keys) {
      if (mask && !mask.has(k.label)) continue;
      const c = fn(k, geo);
      colors[k.index] = blend(colors[k.index], c, mode, op);
      owner[k.index] = li;
    }
  });
  return { colors, owner };
}
