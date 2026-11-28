<script>
  // First-run tour: a spotlight walks across the main controls.
  import { onMount } from 'svelte';
  import { app, go } from '../lib/state.svelte.js';

  const steps = [
    { sel: null, title: 'Welcome to Sinodragon', text: 'This is a live control room for your keyboard. Everything you change shows on the on-screen board, and on the real keyboard too while live update is on. Nothing touches your config files until you press Save.' },
    { sel: '[data-tour="home"]', view: 'home', title: 'Watch it live', text: 'The Live page mirrors the keyboard frame by frame. Hover a key to see its name, keycode and which layer is painting it.' },
    { sel: '[data-tour="profiles"]', view: 'profiles', title: 'Profiles', text: 'Each profile is a stack of effect layers. Browse them with animated previews, star favourites, duplicate, rename or import one from a TOML snippet.' },
    { sel: '[data-tour="editor"]', view: 'editor', title: 'Layers', text: 'Reorder layers by dragging, solo one to see it alone, and tune every setting. Each setting has an ⓘ explaining what it does visually.' },
    { sel: '[data-tour="live"]', title: 'Live update', text: 'On: every slider drag reaches the keyboard instantly. Off: changes stay on screen until you Apply them, or Revert.' },
    { sel: '[data-tour="check"]', title: 'Live check', text: 'Every edit is checked as you type: unknown keys, bad colours, values out of range. Invalid changes are never sent or saved.' },
    { sel: '[data-tour="save"]', title: 'Save', text: 'Saving writes your profiles to ~/.config/sinodragon/profiles.d, so your hand-written config.toml and its comments stay untouched.' },
    { sel: '[data-tour="apps"]', view: 'apps', title: 'Apps', text: 'Every window you focus shows up here. Pick a profile for it in one click, or write a title rule and test it against the window you have open.' },
    { sel: null, title: 'Shortcuts', text: 'Ctrl+K opens the command palette. Ctrl+Z / Ctrl+Shift+Z undo and redo, Ctrl+S saves, 1–8 switch pages and L toggles live update. Enjoy!' },
  ];
  let i = $state(0);
  let rect = $state(null);
  const step = $derived(steps[i]);

  function place() {
    if (step.view) go(step.view);
    requestAnimationFrame(() => {
      const el = step.sel && document.querySelector(step.sel);
      rect = el ? el.getBoundingClientRect() : null;
    });
  }
  $effect(() => { i; place(); });
  onMount(() => { addEventListener('resize', place); return () => removeEventListener('resize', place); });
  function done() { app.tour = false; try { localStorage.setItem('sino.toured', '1'); } catch {} }
  const cardPos = $derived(rect
    ? `left:${Math.min(Math.max(12, rect.left), innerWidth - 372)}px;top:${rect.bottom + 14 > innerHeight - 220 ? Math.max(12, rect.top - 214) : rect.bottom + 14}px`
    : 'left:50%;top:40%;transform:translate(-50%,-50%)');
</script>

<svelte:window onkeydown={(e) => { if (e.key === 'Escape') done(); if (e.key === 'ArrowRight') i = Math.min(steps.length - 1, i + 1); if (e.key === 'ArrowLeft') i = Math.max(0, i - 1); }} />

<div class="tour" role="dialog" aria-modal="true" aria-label="Tour">
  {#if rect}
    <div class="hole" style="left:{rect.left - 6}px;top:{rect.top - 6}px;width:{rect.width + 12}px;height:{rect.height + 12}px"></div>
  {:else}<div class="dim"></div>{/if}
  <div class="card panel" style={cardPos}>
    <div class="faint step">Step {i + 1} of {steps.length}</div>
    <h2>{step.title}</h2>
    <p>{step.text}</p>
    <div class="row">
      <button class="btn ghost sm" onclick={done}>Skip tour</button>
      <span style="flex:1"></span>
      {#if i > 0}<button class="btn sm" onclick={() => i--}>Back</button>{/if}
      {#if i < steps.length - 1}<button class="btn sm primary" onclick={() => i++}>Next</button>
      {:else}<button class="btn sm primary" onclick={done}>Done</button>{/if}
    </div>
  </div>
</div>

<style>
  .tour { position: fixed; inset: 0; z-index: 1800; }
  .dim { position: absolute; inset: 0; background: rgba(0,0,0,.55); }
  .hole { position: absolute; border-radius: 12px; box-shadow: 0 0 0 9999px rgba(0,0,0,.55), 0 0 0 2px var(--accent), 0 0 30px var(--accent); transition: all .25s ease; pointer-events: none; }
  .card { position: absolute; width: 360px; padding: 16px 18px; box-shadow: var(--shadow); display: grid; gap: 8px; transition: all .25s ease; }
  .step { font-size: 12px; }
  p { margin: 0; color: var(--text-2); }
  .row { display: flex; gap: 6px; margin-top: 4px; }
</style>
