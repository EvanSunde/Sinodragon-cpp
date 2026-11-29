// node --test ui/tests   (also run by ctest when Node is installed)
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { toBalance, fromBalance } from '../src/lib/whitebalance.js';

const close = (a, b, eps, msg) => assert.ok(Math.abs(a - b) <= eps, `${msg}: ${a} vs ${b}`);

test('neutral sliders give no correction', () => {
  assert.deepEqual(toBalance(0, 0), [1, 1, 1]);
  assert.deepEqual(fromBalance([1, 1, 1]), { w: 0, t: 0 });
});

test('the strongest channel is always 1 and none goes above it', () => {
  for (let w = -1; w <= 1; w += 0.25) {
    for (let t = -1; t <= 1; t += 0.25) {
      const b = toBalance(w, t);
      close(Math.max(...b), 1, 1e-9, `max channel at w=${w} t=${t}`);
      for (const c of b) assert.ok(c >= 0 && c <= 1, `channel in 0..1 at w=${w} t=${t}`);
    }
  }
});

test('warmer lowers blue, cooler lowers red, magenta lowers green', () => {
  const warm = toBalance(1, 0);
  assert.ok(warm[2] < warm[0] && warm[0] === 1, 'warm: blue below red, red at 1');
  const cool = toBalance(-1, 0);
  assert.ok(cool[0] < cool[2] && cool[2] === 1, 'cool: red below blue');
  const magenta = toBalance(0, 1);
  assert.ok(magenta[1] < magenta[0], 'magenta: green below red');
  const green = toBalance(0, -1);
  assert.ok(green[1] === 1 && green[0] < 1, 'green tint: green stays full');
});

test('the inverse finds the sliders again within 0.02', () => {
  for (let w = -1; w <= 1; w += 0.2) {
    for (let t = -1; t <= 1; t += 0.2) {
      const b = toBalance(w, t);
      const back = toBalance(...Object.values(fromBalance(b)));
      for (let i = 0; i < 3; i++) close(back[i], b[i], 0.02, `round trip at w=${w.toFixed(1)} t=${t.toFixed(1)}`);
    }
  }
});

test('saved presets map to sliders that reproduce them', () => {
  for (const saved of [[1, 0.9, 0.7], [1, 0.9, 0.72]]) {
    const { w, t } = fromBalance(saved);
    const b = toBalance(w, t);
    for (let i = 0; i < 3; i++) close(b[i], saved[i], 0.02, `preset ${saved}`);
    assert.ok(w > 0, 'a blue-tamed preset reads as warm');
  }
});
