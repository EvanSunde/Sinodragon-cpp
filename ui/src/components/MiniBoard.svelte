<script>
  // A small animated board for gallery cards, effect tiles and ⓘ examples.
  // The daemon renders it off-screen with the real effects; frames arrive over
  // the event stream and are drawn straight to a canvas. Only boards on screen
  // are rendered.
  import { onMount, untrack } from 'svelte';
  import { app, backend } from '../lib/state.svelte.js';
  import { previewId } from '../lib/frames.js';

  let { layers = [], zones = null, fps = 12 } = $props();
  let canvas = $state();
  let visible = $state(false);
  const id = previewId('mini');
  let latest = null;
  let raf = 0;

  onMount(() => {
    const io = new IntersectionObserver(([e]) => (visible = e.isIntersecting), { rootMargin: '80px' });
    io.observe(canvas);
    return () => { io.disconnect(); backend.dropPreview(id); cancelAnimationFrame(raf); };
  });

  $effect(() => {
    const ls = $state.snapshot(layers);
    const zs = $state.snapshot(zones ?? app.draft?.zones ?? {});
    if (!visible) { backend.dropPreview(id); return; }
    untrack(() => backend.preview(id, ls, zs, fps, (colors) => {
      latest = colors;
      if (!raf) raf = requestAnimationFrame(draw);
    }));
  });

  function draw() {
    raf = 0;
    if (!canvas || !latest) return;
    const geo = app.geo;
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    const W = Math.round(canvas.clientWidth * dpr), H = Math.round(canvas.clientHeight * dpr);
    if (!W || !H) return;
    if (canvas.width !== W) canvas.width = W;
    if (canvas.height !== H) canvas.height = H;
    const ctx = canvas.getContext('2d');
    ctx.clearRect(0, 0, W, H);
    const pad = 0.04 * W;
    const cw = (W - pad * 2) / geo.cols, ch = (H - pad * 2) / geo.rows;
    const g = Math.max(1, cw * 0.1);
    for (const k of geo.keys) {
      const c = latest[k.index] || [0, 0, 0];
      ctx.fillStyle = `rgb(${c[0]},${c[1]},${c[2]})`;
      const x = pad + k.x * cw + g / 2, y = pad + k.y * ch + g / 2;
      const w = k.w * cw - g, h = ch - g;
      ctx.beginPath();
      if (ctx.roundRect) ctx.roundRect(x, y, w, h, Math.min(3 * dpr, w / 4)); else ctx.rect(x, y, w, h);
      ctx.fill();
    }
  }
</script>

<canvas bind:this={canvas} class="mini" aria-hidden="true"></canvas>

<style>
  .mini { width: 100%; aspect-ratio: 16 / 6.6; display: block; border-radius: 8px; background: #07080b; }
</style>
