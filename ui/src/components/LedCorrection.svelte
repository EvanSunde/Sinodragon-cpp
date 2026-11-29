<script>
  // Colour balance and gamma for the LEDs, applied to the real keyboard while
  // you drag, with test patterns to judge them by. Saved like any setting.
  import { onDestroy } from 'svelte';
  import Icon from './Icon.svelte';
  import Info from './Info.svelte';
  import ParamControl from './ParamControl.svelte';
  import WhiteBalanceWizard from './WhiteBalanceWizard.svelte';
  import { app, edit, backend, toast } from '../lib/state.svelte.js';
  import { errorsAt } from '../lib/validate.js';

  const PRESETS = [
    { name: 'Neutral', balance: [1, 1, 1], gamma: 1, note: 'No correction: exactly what effects ask for.' },
    { name: 'Tame blue', balance: [1, 0.9, 0.7], gamma: 1, note: 'For boards whose blue and purple overpower the rest.' },
    { name: 'Budget keyboard', balance: [1, 0.9, 0.72], gamma: 2, note: 'Tamer blue plus gamma, so dim colours and gradients look right.' },
  ];
  const CH = ['Red', 'Green', 'Blue'];
  let wizard = $state(false);
  let advanced = $state(false);
  async function openWizard() {
    if (pattern) await stop();
    wizard = true;
  }

  const balanceSpec = $derived(app.settingsSchema.find((s) => s.key === 'color_balance'));
  const gammaSpec = $derived(app.settingsSchema.find((s) => s.key === 'gamma'));
  const balance = $derived(app.draft.device?.color_balance ?? [1, 1, 1]);
  const gamma = $derived(app.draft.device?.gamma ?? 1);
  const preset = $derived(PRESETS.find((p) => p.gamma === gamma && p.balance.every((v, i) => Math.abs(v - balance[i]) < 0.005)));

  // Live: send at most one request at a time, always the latest values.
  let sending = false;
  let queued = null;
  async function push(b, g) {
    if (sending) { queued = [b, g]; return; }
    sending = true;
    try { await backend.led(b, g); } catch {}
    sending = false;
    if (queued) { const [qb, qg] = queued; queued = null; push(qb, qg); }
  }
  function setBalance(i, v, coalesce) {
    const next = [...balance];
    next[i] = v === undefined ? 1 : v;
    edit((d) => { d.device = d.device || {}; d.device.color_balance = next; }, { key: coalesce ? 'device.color_balance' : null });
    push(next, gamma);
  }
  function setGamma(v, coalesce) {
    const next = v === undefined ? 1 : v;
    edit((d) => { d.device = d.device || {}; d.device.gamma = next; }, { key: coalesce ? 'device.gamma' : null });
    push(balance, next);
  }
  function usePreset(p) {
    edit((d) => { d.device = d.device || {}; d.device.color_balance = [...p.balance]; d.device.gamma = p.gamma; });
    push(p.balance, p.gamma);
  }

  // --- Test patterns, shown on the real keyboard as a live edit ----------
  let pattern = $state(null);
  const hex = (v) => '#' + [v, v, v].map((x) => Math.round(x).toString(16).padStart(2, '0')).join('');
  const layer = (color, keys = []) => ({ type: 'static_color', params: { color }, zones: [], keys, blend: 'normal', opacity: 1, enabled: true });
  function layersFor(kind) {
    const keys = app.geo.keys;
    if (kind === 'white') return [layer('#FFFFFF')];
    if (kind === 'ramp') {
      // Columns from black to white, left to right.
      const cols = app.geo.cols;
      return [layer('#000000'), ...Array.from({ length: cols }, (_, c) => layer(hex((255 * c) / Math.max(1, cols - 1)), keys.filter((k) => k.x === c).map((k) => k.label))).filter((l) => l.keys.length)];
    }
    // One colour per row: what to compare.
    const rows = ['#FF0000', '#00FF00', '#0000FF', '#FF00FF', '#FFFFFF', '#808080'];
    return [layer('#000000'), ...rows.map((c, r) => layer(c, keys.filter((k) => k.row === r).map((k) => k.label))).filter((l) => l.keys.length)];
  }
  async function show(kind) {
    if (pattern === kind) return stop();
    pattern = kind;
    try { await backend.live('calibration', layersFor(kind), {}); } catch (err) { toast(err.message, { kind: 'err' }); }
  }
  async function stop() {
    pattern = null;
    await backend.liveClear().catch(() => {});
  }
  onDestroy(() => { if (pattern) backend.liveClear().catch(() => {}); });
  const PATTERNS = [
    ['white', 'White', 'Should look white, not blue or pink. Lower the colour it leans towards.'],
    ['ramp', 'Grey ramp', 'Black to white across the board. Raise gamma until the dark half is not washed out.'],
    ['bars', 'Colour bars', 'Rows of red, green, blue, purple, white and grey. Purple should not outshine red or blue.'],
  ];
  const tip = $derived(PATTERNS.find((p) => p[0] === pattern)?.[2]);
</script>

<section class="panel pad led" aria-label="LED correction">
  <div class="th">
    <div class="row"><h2>LED correction</h2>
      <Info title="LED correction" text="Corrects what reaches the LEDs, not what effects draw: previews here show true colours, the keyboard shows corrected ones. Use a test pattern, then adjust until white looks white and purple does not swamp the rest." /></div>
    <span class="faint small">Applies to the keyboard as you drag; Save keeps it.</span>
  </div>

  {#if wizard}
    <WhiteBalanceWizard onclose={() => (wizard = false)} />
  {:else}
    <div class="cta">
      <button class="btn primary" onclick={openWizard}><Icon name="wand" size={15} /> Calibrate</button>
      <span class="muted small">Three quick steps by eye: make white look white, even out the greys, check a few colours. Everything else follows from that.</span>
    </div>
  <div class="presets" role="group" aria-label="Presets">
    {#each PRESETS as p (p.name)}
      <button type="button" class="preset" class:on={preset === p} onclick={() => usePreset(p)} title={p.note}>
        <span class="chips">{#each p.balance as v, i}<span style="background:{['#ff3030', '#30ff60', '#3070ff'][i]};opacity:{0.25 + v * 0.75}"></span>{/each}</span>
        <b>{p.name}</b><span class="faint small">{p.balance.join(' / ')} · γ {p.gamma}</span>
      </button>
    {/each}
  </div>

  <button class="btn ghost sm adv" onclick={() => (advanced = !advanced)} aria-expanded={advanced}>
    <Icon name={advanced ? 'chevronDown' : 'chevron'} size={13} /> Advanced: red, green, blue and gamma</button>
  {#if advanced && balanceSpec && gammaSpec}
    <div class="sliders">
      {#each CH as ch, i}
        <ParamControl p={{ key: ['red', 'green', 'blue'][i], label: ch, type: 'float', min: 0, max: 1, step: 0.01, default: 1, help: balanceSpec.help }}
          value={balance[i]} has={true} set={(v, c) => setBalance(i, v, c)} errors={i === 0 ? errorsAt(app.errors, 'device.color_balance') : []} />
      {/each}
      <ParamControl p={gammaSpec} value={gamma} has={true} set={setGamma} errors={errorsAt(app.errors, 'device.gamma')} />
    </div>
  {/if}

  <div class="cal">
    <span class="muted small">Test pattern on the keyboard</span>
    <div class="seg" role="radiogroup" aria-label="Test pattern">
      {#each PATTERNS as [id, label]}
        <button type="button" role="radio" aria-checked={pattern === id} class:on={pattern === id} onclick={() => show(id)}>{label}</button>
      {/each}
    </div>
    {#if pattern}<button class="btn sm" onclick={stop}><Icon name="x" size={13} /> Stop</button>{/if}
  </div>
  {#if tip}<p class="tip"><Icon name="info" size={13} /> {tip}</p>{/if}
  {/if}
</section>

<style>
  .pad { padding: 16px; display: grid; gap: 12px; align-content: start; }
  .th { display: grid; gap: 2px; }
  .row { display: flex; align-items: center; gap: 4px; }
  .small { font-size: 12px; }
  .cta { display: flex; gap: 12px; align-items: center; flex-wrap: wrap; }
  .cta .muted { flex: 1; min-width: 220px; }
  .adv { justify-self: start; }
  .presets { display: grid; grid-template-columns: repeat(auto-fit, minmax(150px, 1fr)); gap: 8px; }
  .preset { display: grid; gap: 3px; text-align: left; padding: 8px 10px; border-radius: 10px; border: 1px solid var(--line); background: var(--panel-2); }
  .preset.on { border-color: var(--accent); box-shadow: 0 0 0 1px var(--accent); }
  .chips { display: flex; gap: 3px; }
  .chips span { width: 14px; height: 8px; border-radius: 3px; }
  .sliders { display: grid; grid-template-columns: repeat(auto-fit, minmax(220px, 1fr)); gap: 2px; margin: 0 -12px; }
  .cal { display: flex; align-items: center; gap: 10px; flex-wrap: wrap; }
  .seg { display: inline-flex; background: var(--bg-2); border: 1px solid var(--line-2); border-radius: 8px; padding: 2px; gap: 2px; flex-wrap: wrap; }
  .seg button { border: 0; background: transparent; padding: 4px 12px; border-radius: 6px; color: var(--text-2); font-size: 12.5px; }
  .seg button.on { background: var(--accent); color: #fff; }
  .tip { margin: 0; font-size: 12.5px; color: var(--accent-text); display: flex; gap: 6px; align-items: center; }
</style>
