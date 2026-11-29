// White balance by eye: two sliders a person can judge (warmth and tint)
// instead of three channel gains. The keyboard shows white and you move them
// until it looks white; everything else follows from those gains.
//
//   r = 1 + 0.35 w + 0.20 t
//   g = 1 - 0.35 t
//   b = 1 - 0.35 w + 0.20 t
//
// then all three are divided by the largest, so the strongest channel stays
// at 1: a channel can only be tamed, never pushed past full brightness.

export const WARMTH = 0.35;
export const TINT_RB = 0.2;
export const TINT_G = 0.35;

const round = (v) => Math.round(v * 1000) / 1000;
const clamp01 = (v) => Math.min(1, Math.max(0, v));

/** Warmth w (-1 cool/blue … 1 warm/amber) and tint t (-1 green … 1 magenta) to color_balance. */
export function toBalance(w, t) {
  const r = 1 + WARMTH * w + TINT_RB * t;
  const g = 1 - TINT_G * t;
  const b = 1 - WARMTH * w + TINT_RB * t;
  const m = Math.max(r, g, b);
  return [r, g, b].map((v) => round(clamp01(v / m)));
}

/** The (w, t) whose balance is closest to `balance`, by a grid search over both sliders. */
export function fromBalance(balance) {
  if (!Array.isArray(balance) || balance.length !== 3) return { w: 0, t: 0 };
  const m = Math.max(...balance);
  if (!(m > 0)) return { w: 0, t: 0 };
  const target = balance.map((v) => v / m);
  let best = { w: 0, t: 0, err: Infinity };
  const search = (w0, w1, t0, t1, step) => {
    for (let w = w0; w <= w1 + 1e-9; w += step) {
      for (let t = t0; t <= t1 + 1e-9; t += step) {
        const b = toBalance(w, t);
        const err = (b[0] - target[0]) ** 2 + (b[1] - target[1]) ** 2 + (b[2] - target[2]) ** 2;
        if (err < best.err) best = { w, t, err };
      }
    }
  };
  search(-1, 1, -1, 1, 0.02); // coarse
  search(Math.max(-1, best.w - 0.02), Math.min(1, best.w + 0.02), Math.max(-1, best.t - 0.02), Math.min(1, best.t + 0.02), 0.002);
  return { w: round(best.w), t: round(best.t) };
}

/** What moving each way fixes, in words. */
export function hint(w, t) {
  const out = [];
  if (w > 0.05) out.push('warmer: fixes white that looks too blue');
  else if (w < -0.05) out.push('cooler: fixes white that looks too yellow or orange');
  if (t > 0.05) out.push('more magenta: fixes white that looks too green');
  else if (t < -0.05) out.push('more green: fixes white that looks too pink');
  return out;
}
