<script>
  // Calibrate the LEDs by eye in three steps: make white look white, make
  // greys step evenly, then check a few familiar colours. Every change shows
  // on the keyboard at once; nothing is kept until Save.
  import { onMount, onDestroy } from 'svelte';
  import Icon from './Icon.svelte';
  import ParamControl from './ParamControl.svelte';
  import { app, edit, save, backend, toast } from '../lib/state.svelte.js';
  import { toBalance, fromBalance, hint } from '../lib/whitebalance.js';

  let { onclose } = $props();

  // What is on disk: the starting point, and what Cancel goes back to.
  const saved = (() => {
    try { return JSON.parse(app.savedSnap).device ?? {}; } catch { return {}; }
  })();
  const savedBalance = Array.isArray(saved.color_balance) && saved.color_balance.length === 3 ? saved.color_balance : [1, 1, 1];
  const savedGamma = typeof saved.gamma === 'number' ? saved.gamma : 1;
  const start = fromBalance(savedBalance);

  let step = $state(1);
  let w = $state(start.w);
  let t = $state(start.t);
  let gamma = $state(Math.min(3, Math.max(1, savedGamma)));
  let recheckWhite = $state(false);
  let saving = $state(false);
  const balance = $derived(toBalance(w, t));
  const hints = $derived(hint(w, t));

  // --- The keyboard -------------------------------------------------------
  let sending = false;
  let queued = null;
  async function pushLed(b, g) {
    if (sending) { queued = [b, g]; return; }
    sending = true;
    try { await backend.led(b, g); } catch {}
    sending = false;
    if (queued) { const [qb, qg] = queued; queued = null; pushLed(qb, qg); }
  }
  $effect(() => { pushLed(balance, gamma); });

  const layer = (color, keys = []) => ({ type: 'static_color', params: { color }, zones: [], keys, blend: 'normal', opacity: 1, enabled: true });
  const grey = (level) => { const v = Math.round(255 * level).toString(16).padStart(2, '0'); return `#${v}${v}${v}`; };
  const CHECK = [
    ['Purple', '#9b30ff'], ['Orange', '#ff8000'], ['Yellow', '#ffd000'],
    ['Cyan', '#00e0ff'], ['Pink', '#ff4fa0'], ['Warm skin', '#e8a27c'],
  ];
  // Equal steps in sRGB across the physical columns, darkest on the left.
  const rampLevels = $derived(Array.from({ length: app.geo.cols }, (_, x) => (x + 1) / app.geo.cols));
  function pattern(s, white) {
    const keys = app.geo.keys;
    if (s === 1 || white) return [layer('#FFFFFF')];
    if (s === 2) {
      return [layer('#000000'), ...rampLevels.map((lv, x) => layer(grey(lv), keys.filter((k) => k.x === x).map((k) => k.label))).filter((l) => l.keys.length)];
    }
    return [layer('#000000'), ...CHECK.map(([, c], r) => layer(c, keys.filter((k) => k.row === r).map((k) => k.label))).filter((l) => l.keys.length)];
  }
  $effect(() => {
    const layers = pattern(step, recheckWhite && step === 2);
    backend.live('calibration', layers, {}).catch((err) => toast(err.message, { kind: 'err' }));
  });

  // --- Leaving ---------------------------------------------------------------
  let finished = false;
  async function cancel() {
    finished = true;
    await backend.led(savedBalance, savedGamma).catch(() => {});
    await backend.liveClear().catch(() => {});
    onclose();
  }
  async function finish() {
    saving = true;
    edit((d) => {
      d.device = d.device || {};
      d.device.color_balance = [...balance];
      d.device.gamma = Math.round(gamma * 100) / 100;
    });
    await save();
    saving = false;
    if (JSON.parse(app.savedSnap).device?.gamma === Math.round(gamma * 100) / 100) {
      finished = true;
      await backend.liveClear().catch(() => {});
      onclose();
    }
  }
  function startOver() {
    w = 0; t = 0; gamma = 1; recheckWhite = false; step = 1;
  }
  onMount(() => {
    const key = (e) => { if (e.key === 'Escape' && !e.defaultPrevented) { e.preventDefault(); cancel(); } };
    window.addEventListener('keydown', key);
    return () => window.removeEventListener('keydown', key);
  });
  // Closing the page or switching away without finishing counts as Cancel.
  onDestroy(() => { if (!finished) { backend.led(savedBalance, savedGamma).catch(() => {}); backend.liveClear().catch(() => {}); } });

  const STEPS = ['White', 'Greys', 'Check'];
</script>

<div class="wiz" role="dialog" aria-label="Calibrate the LEDs">
  <ol class="steps">
    {#each STEPS as s, i}
      <li class:on={step === i + 1} class:done={step > i + 1}>
        <button type="button" onclick={() => (step = i + 1)} aria-current={step === i + 1 ? 'step' : undefined}>
          <span class="n">{step > i + 1 ? '✓' : i + 1}</span>{s}</button>
      </li>
    {/each}
  </ol>

  {#if step === 1}
    <div class="body">
      <div class="ref">
        <div class="paper" aria-hidden="true"></div>
        <p class="muted">Your keyboard is showing full white. Compare it with a white page on your monitor or a sheet of paper; look at the keys, not the gaps between them.</p>
      </div>
      <div class="sliders">
        <ParamControl p={{ key: 'warmth', label: 'Warmth', type: 'float', min: -1, max: 1, step: 0.01, default: 0,
          help: 'Left = cooler (bluer), right = warmer (more amber). If the keyboard white looks blue next to the page, move right.' }}
          value={w} has={true} set={(v) => (w = v ?? 0)} />
        <ParamControl p={{ key: 'tint', label: 'Tint', type: 'float', min: -1, max: 1, step: 0.01, default: 0,
          help: 'Left = greener, right = more magenta. If the white looks green, move right; if it looks pink, move left.' }}
          value={t} has={true} set={(v) => (t = v ?? 0)} />
      </div>
      <ul class="fixes">
        <li>Too blue → warmer</li><li>Too green → more magenta</li><li>Too pink → more green</li>
      </ul>
      {#if hints.length}<p class="now"><Icon name="check" size={13} /> Now {hints.join('; ')}.</p>{/if}
    </div>
  {:else if step === 2}
    <div class="body">
      <p class="muted">Your keyboard shows greys in equal steps, darkest on the left. Move gamma until the steps look evenly spaced and the dark keys stay grey, not blue or green.</p>
      <div class="ramp" aria-label="The greys on screen">{#each rampLevels as lv}<span style="background:{grey(lv)}"></span>{/each}</div>
      <div class="sliders">
        <ParamControl p={{ key: 'gamma', label: 'Gamma', type: 'float', min: 1, max: 3, step: 0.05, default: 1,
          help: 'Higher = dark greys get darker, so the steps spread out like they do on screen. Most keyboards look right around 2 to 2.2.' }}
          value={gamma} has={true} set={(v) => (gamma = v ?? 1)} />
      </div>
      <label class="recheck"><input type="checkbox" bind:checked={recheckWhite} /> Show full white again to re-check it (gamma does not change full white)</label>
    </div>
  {:else}
    <div class="body">
      <p class="muted">Your keyboard shows a row of each colour below. They should look like these.</p>
      <div class="check">
        {#each CHECK as [name, c]}<div class="sw"><span style="background:{c}"></span>{name}</div>{/each}
      </div>
      <p class="faint small">If one looks off, go back: a purple that swamps everything usually means warmth needs to go up.</p>
    </div>
  {/if}

  <div class="foot">
    <span class="mono faint small" title="What will be saved as [device] color_balance and gamma">
      color_balance = [{balance.join(', ')}] · gamma = {gamma.toFixed(2)}</span>
    <span class="grow"></span>
    <button class="btn sm ghost" onclick={cancel}>Cancel</button>
    {#if step === 3}<button class="btn sm ghost" onclick={startOver}><Icon name="reset" size={13} /> Start over</button>{/if}
    {#if step > 1}<button class="btn sm" onclick={() => step--}>Back</button>{/if}
    {#if step < 3}<button class="btn sm primary" onclick={() => step++}>Next</button>
    {:else}<button class="btn sm primary" onclick={finish} disabled={saving}><Icon name="save" size={13} /> {saving ? 'Saving…' : 'Save'}</button>{/if}
  </div>
</div>

<style>
  .wiz { display: grid; gap: 12px; padding: 14px; border-radius: 12px; border: 1px solid var(--accent); background: var(--panel-2); }
  .steps { list-style: none; margin: 0; padding: 0; display: flex; gap: 6px; flex-wrap: wrap; }
  .steps button { display: inline-flex; align-items: center; gap: 6px; border: 0; background: transparent; color: var(--text-3); font-weight: 600; padding: 4px 8px; border-radius: 8px; }
  .steps li.on button { color: var(--text); background: var(--accent-soft); }
  .steps li.done button { color: var(--ok); }
  .n { width: 20px; height: 20px; border-radius: 50%; display: grid; place-items: center; font-size: 11px; background: var(--panel-3); }
  .steps li.on .n { background: var(--accent); color: #fff; }
  .body { display: grid; gap: 10px; }
  .body p { margin: 0; font-size: 13px; }
  .ref { display: flex; gap: 12px; align-items: center; }
  .paper { width: 64px; height: 44px; border-radius: 6px; background: #ffffff; box-shadow: 0 0 0 1px var(--line-2), 0 4px 14px rgba(0,0,0,.3); flex: none; }
  .sliders { display: grid; grid-template-columns: repeat(auto-fit, minmax(220px, 1fr)); gap: 2px; margin: 0 -12px; }
  .fixes { display: flex; gap: 12px; flex-wrap: wrap; margin: 0; padding: 0; list-style: none; font-size: 12px; color: var(--text-2); }
  .now { color: var(--accent-text); display: flex; gap: 6px; align-items: center; }
  .ramp { display: flex; height: 26px; border-radius: 6px; overflow: hidden; border: 1px solid var(--line); }
  .ramp span { flex: 1; }
  .recheck { display: flex; gap: 8px; align-items: center; font-size: 12.5px; color: var(--text-2); }
  .check { display: grid; grid-template-columns: repeat(auto-fill, minmax(100px, 1fr)); gap: 8px; }
  .sw { display: grid; gap: 4px; font-size: 12px; color: var(--text-2); }
  .sw span { height: 30px; border-radius: 6px; box-shadow: 0 0 12px -3px currentColor; }
  .foot { display: flex; gap: 8px; align-items: center; flex-wrap: wrap; }
  .grow { flex: 1; }
  .small { font-size: 11.5px; }
</style>
