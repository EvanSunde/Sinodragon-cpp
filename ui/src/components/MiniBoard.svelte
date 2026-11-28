<script>
  // A small animated board for gallery cards and effect tiles. Draws to a
  // canvas and only animates while on screen.
  import { onMount } from 'svelte';
  import { app } from '../lib/state.svelte.js';
  import { clock } from '../lib/clock.svelte.js';
  import { renderLayers } from '../lib/sim.js';

  let { layers = [], zones = null, still = false, fps = 15 } = $props();
  let canvas = $state();
  let visible = $state(false);
  let lastDraw = -1;

  onMount(() => {
    const io = new IntersectionObserver(([e]) => (visible = e.isIntersecting), { rootMargin: '100px' });
    io.observe(canvas);
    return () => io.disconnect();
  });

  $effect(() => {
    const t = clock.t;
    if (!canvas || !visible) return;
    if (lastDraw >= 0 && (still || t - lastDraw < 1 / fps)) return;
    lastDraw = t;
    draw(t);
  });

  function draw(t) {
    const geo = app.geo;
    const { colors } = renderLayers(layers, geo, zones ?? app.draft?.zones ?? {}, t);
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    const W = canvas.clientWidth * dpr, H = canvas.clientHeight * dpr;
    if (canvas.width !== W) canvas.width = W;
    if (canvas.height !== H) canvas.height = H;
    const ctx = canvas.getContext('2d');
    ctx.clearRect(0, 0, W, H);
    const pad = 0.04 * W;
    const cw = (W - pad * 2) / geo.cols, ch = (H - pad * 2) / geo.rows;
    const g = Math.max(1, cw * 0.1);
    for (const k of geo.keys) {
      const c = colors[k.index];
      ctx.fillStyle = `rgb(${c[0] | 0},${c[1] | 0},${c[2] | 0})`;
      const x = pad + k.x * cw + g / 2, y = pad + k.y * ch + g / 2;
      const w = k.w * cw - g, h = ch - g;
      ctx.beginPath();
      ctx.roundRect ? ctx.roundRect(x, y, w, h, Math.min(3 * dpr, w / 4)) : ctx.rect(x, y, w, h);
      ctx.fill();
    }
  }
</script>

<canvas bind:this={canvas} class="mini" aria-hidden="true"></canvas>

<style>
  .mini { width: 100%; aspect-ratio: 16 / 6.6; display: block; border-radius: 8px; background: #07080b; }
</style>
