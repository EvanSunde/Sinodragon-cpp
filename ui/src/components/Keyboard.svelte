<script>
  // The on-screen board. Glows like the real one: each key carries its colour
  // as a lit cap plus a bloom, and a blurred canvas underneath gives the desk
  // spill. In select mode keys are toggle buttons you can click or drag across.
  import { onMount } from 'svelte';
  import { app } from '../lib/state.svelte.js';

  let {
    colors = [],
    owner = null,
    layers = null,
    mode = 'view', // view | select
    selected = null, // Set of labels
    overlay = null, // { label: '#rrggbb' } tint shown over the colours
    onpaint = null, // (label, on) => void
    compact = false,
    glow = true,
    brightness = 100,
    label = 'Keyboard preview',
  } = $props();

  let canvas = $state();
  let wrap = $state();
  let hover = $state(null);
  let tip = $state({ x: 0, y: 0 });
  let painting = false;
  let paintOn = true;

  const geo = $derived(app.geo);
  const scale = $derived(Math.max(0.15, brightness / 100));
  const rgb = (c) => (c ? `rgb(${Math.round(c[0] * scale)},${Math.round(c[1] * scale)},${Math.round(c[2] * scale)})` : 'rgb(0,0,0)');
  const lum = (c) => (c ? (0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]) * scale : 0);

  $effect(() => {
    if (!glow || !canvas) return;
    const ctx = canvas.getContext('2d');
    const w = (canvas.width = geo.cols * 4);
    const h = (canvas.height = geo.rows * 4);
    ctx.clearRect(0, 0, w, h);
    for (const k of geo.keys) {
      ctx.fillStyle = rgb(colors[k.index]);
      ctx.fillRect(k.x * 4, k.y * 4, k.w * 4, 4);
    }
  });

  function down(e, k) {
    if (mode !== 'select' || !onpaint) return;
    e.preventDefault();
    painting = true;
    paintOn = !selected?.has(k.label);
    onpaint(k.label, paintOn);
  }
  function enter(e, k) {
    hover = k;
    const r = wrap.getBoundingClientRect();
    const kr = e.currentTarget.getBoundingClientRect();
    tip = { x: kr.left - r.left + kr.width / 2, y: kr.top - r.top };
    if (painting && onpaint && (selected?.has(k.label) ?? false) !== paintOn) onpaint(k.label, paintOn);
  }
  function keydown(e, k) {
    if (mode === 'select' && onpaint && (e.key === ' ' || e.key === 'Enter')) {
      e.preventDefault();
      onpaint(k.label, !selected?.has(k.label));
    }
  }
  onMount(() => {
    const up = () => (painting = false);
    window.addEventListener('pointerup', up);
    return () => window.removeEventListener('pointerup', up);
  });

  const ownerName = (k) => {
    if (!owner || !layers) return null;
    const li = owner[k.index];
    if (li == null || li < 0) return 'No layer (dark)';
    const l = layers[li];
    return l ? `Layer ${li + 1}: ${app.effects.find((e) => e.id === l.type)?.name ?? l.type}` : null;
  };
</script>

<div class="board-wrap" class:compact bind:this={wrap} style="--cols:{geo.cols};--rows:{geo.rows}">
  {#if glow}<canvas class="underglow" bind:this={canvas} aria-hidden="true"></canvas>{/if}
  <div class="chassis" role={mode === 'select' ? 'group' : 'img'} aria-label={label}>
    <div class="plate" onpointerleave={() => (hover = null)}>
      {#each geo.keys as k (k.index)}
        {@const c = colors[k.index]}
        {@const sel = selected?.has(k.label)}
        {@const ov = overlay?.[k.label]}
        <!-- svelte-ignore a11y_no_noninteractive_tabindex -->
        <div
          class="key"
          class:sel
          class:selectable={mode === 'select'}
          class:dark={lum(c) < 70}
          style="left:calc({k.x} / var(--cols) * 100%);top:calc({k.y} / var(--rows) * 100%);width:calc({k.w} / var(--cols) * 100%);--c:{rgb(c)};{ov ? `--ov:${ov}` : ''}"
          role={mode === 'select' ? 'button' : undefined}
          tabindex={mode === 'select' ? 0 : undefined}
          aria-pressed={mode === 'select' ? !!sel : undefined}
          aria-label={mode === 'select' ? `${k.label}${sel ? ', selected' : ''}` : undefined}
          onpointerdown={(e) => down(e, k)}
          onpointerenter={(e) => enter(e, k)}
          onfocus={(e) => enter(e, k)}
          onkeydown={(e) => keydown(e, k)}
        >
          <div class="cap" class:hasov={!!ov}>
            {#if !compact}<span class="legend">{k.pretty}</span>{/if}
          </div>
        </div>
      {/each}
    </div>
  </div>
  {#if hover && !compact}
    <div class="tip" style="left:{tip.x}px;top:{tip.y}px" role="tooltip">
      <div class="tip-title"><span class="sw" style="background:{rgb(colors[hover.index])}"></span><b>{hover.label}</b>
        <span class="mono faint">#{hover.index}</span></div>
      {#if hover.keycode}<div class="mono faint">{hover.keycode}</div>{/if}
      {#if ownerName(hover)}<div class="muted">{ownerName(hover)}</div>{/if}
      {#if colors[hover.index]}<div class="mono faint">rgb({colors[hover.index].map((v) => Math.round(v)).join(', ')})</div>{/if}
    </div>
  {/if}
</div>

<style>
  .board-wrap { position: relative; width: 100%; user-select: none; -webkit-user-select: none; }
  .underglow {
    position: absolute; inset: 8% 4% -6% 4%; width: 92%; height: 98%;
    filter: blur(38px) saturate(1.6); opacity: .55; pointer-events: none; image-rendering: auto;
  }
  :global([data-theme='light']) .underglow { opacity: .35; }
  .chassis {
    position: relative; padding: 1.6%; border-radius: 18px;
    background: linear-gradient(180deg, #1b1e26, var(--chassis) 60%);
    box-shadow: 0 30px 60px -20px rgba(0,0,0,.7), inset 0 1px 0 rgba(255,255,255,.06), 0 0 0 1px rgba(0,0,0,.6);
  }
  .compact .chassis { padding: 3%; border-radius: 10px; box-shadow: inset 0 1px 0 rgba(255,255,255,.05); }
  .plate { position: relative; width: 100%; aspect-ratio: calc(var(--cols) * 1) / calc(var(--rows) * 1.0); }
  .key { position: absolute; height: calc(100% / var(--rows)); padding: 0.35%; padding: max(2px, 0.28vw); }
  .compact .key { padding: 1.5px; }
  .cap {
    width: 100%; height: 100%; border-radius: 7px; position: relative; overflow: hidden;
    background:
      radial-gradient(120% 90% at 50% 15%, color-mix(in srgb, var(--c) 92%, white 8%), color-mix(in srgb, var(--c) 70%, black 30%) 85%);
    box-shadow:
      0 0 14px -2px color-mix(in srgb, var(--c) 75%, transparent),
      inset 0 -3px 0 rgba(0,0,0,.35), inset 0 1px 0 rgba(255,255,255,.18);
    transition: box-shadow .25s;
  }
  .compact .cap { border-radius: 2.5px; box-shadow: 0 0 5px -1px color-mix(in srgb, var(--c) 70%, transparent); }
  .key.dark .cap {
    background: linear-gradient(180deg, color-mix(in srgb, var(--c) 55%, var(--keycap)), color-mix(in srgb, var(--c) 35%, var(--keycap-edge)));
    box-shadow: inset 0 -3px 0 rgba(0,0,0,.45), inset 0 1px 0 rgba(255,255,255,.07), 0 0 10px -4px var(--c);
  }
  .cap.hasov::after {
    content: ''; position: absolute; inset: 0; border-radius: inherit;
    background: repeating-linear-gradient(135deg, color-mix(in srgb, var(--ov) 75%, transparent) 0 5px, color-mix(in srgb, var(--ov) 40%, transparent) 5px 10px);
    box-shadow: inset 0 0 0 2px var(--ov);
  }
  .legend {
    position: absolute; left: 12%; top: 10%; font-size: clamp(8px, 0.82vw, 12px); font-weight: 600;
    color: rgba(255,255,255,.88); text-shadow: 0 1px 2px rgba(0,0,0,.6); white-space: nowrap; letter-spacing: .01em;
    pointer-events: none;
  }
  .key:not(.dark) .legend { color: rgba(10,10,14,.78); text-shadow: 0 1px 0 rgba(255,255,255,.25); }
  .selectable { cursor: pointer; }
  .selectable:hover .cap { outline: 2px solid rgba(255,255,255,.55); outline-offset: -2px; }
  .key.sel .cap { outline: 2.5px solid #fff; outline-offset: -2.5px; }
  .key.sel .cap::before {
    content: '✓'; position: absolute; right: 8%; bottom: 4%; font-size: 11px; font-weight: 800; color: #fff;
    text-shadow: 0 0 3px #000;
  }
  .tip {
    position: absolute; transform: translate(-50%, calc(-100% - 8px)); z-index: 20; pointer-events: none;
    background: var(--panel); border: 1px solid var(--line-2); border-radius: 10px; padding: 8px 10px;
    box-shadow: var(--shadow); font-size: 12.5px; min-width: 150px; white-space: nowrap;
  }
  .tip-title { display: flex; align-items: center; gap: 6px; margin-bottom: 2px; }
  .sw { width: 12px; height: 12px; border-radius: 3px; border: 1px solid var(--line-2); }
</style>
