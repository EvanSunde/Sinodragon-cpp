<script>
  // Colours from the wallpaper for one layer: follow the wallpaper outright
  // (`theme = true`), or pick a generated palette in one of several colour
  // harmonies. Every palette comes from a seed, shown so a set you like can be
  // found again.
  import { untrack } from 'svelte';
  import Icon from './Icon.svelte';
  import Info from './Info.svelte';
  import { app, backend, toast } from '../lib/state.svelte.js';
  import { cssColor, paletteSwatches } from '../lib/theme.js';

  let { schema, layer, apply, setTheme } = $props();

  const HELP = {
    wallpaper: 'Your wallpaper\'s own colours, lightly varied.',
    analogous: 'Neighbouring hues: calm and cohesive.',
    complementary: 'Your main colour and its opposite: punchy.',
    split: 'Your main colour and the two beside its opposite: lively but balanced.',
    triad: 'Three evenly spaced hues: playful.',
    mono: 'One hue from light to dark: minimal.',
  };

  let seed = $state(null);
  let seedText = $state('');
  let palettes = $state([]);
  let loading = $state(false);
  let failed = $state('');

  const themeOn = $derived(layer.params?.theme !== undefined && layer.params.theme !== false && layer.params.theme !== 'false');
  let leadPick = $state('primary');
  const lead = $derived(themeOn ? (layer.params.theme === 'tertiary' ? 'tertiary' : 'primary') : leadPick);
  const source = $derived(app.status?.theme?.source);
  const hasColours = $derived(palettes.some((p) => Object.keys(p.values || {}).length));

  async function load(nextSeed) {
    loading = true;
    failed = '';
    try {
      const res = await backend.palettes(schema.id, { ...(nextSeed != null ? { seed: nextSeed } : {}), lead });
      seed = res.seed;
      seedText = String(res.seed);
      palettes = res.palettes;
    } catch (err) {
      failed = err.message;
    } finally {
      loading = false;
    }
  }

  // New effect or lead: same seed, so the strip changes only as much as needed.
  $effect(() => {
    schema.id; lead;
    untrack(() => load(seed));
  });

  function pick(p) {
    apply(p.values);
    toast(`${p.harmony} palette (seed ${seed}) applied. Ctrl+Z to undo.`, { kind: 'ok', short: true });
  }
</script>

{#if hasColours || failed}
  <section class="wall" aria-label="Colours from your wallpaper">
    <div class="head">
      <div class="t">
        <h3>Colours from your wallpaper</h3>
        <Info title="Wallpaper colours" text="Palettes generated from your wallpaper's colours, arranged by a colour-harmony rule, then made vivid enough to read on LEDs. Click one to use it on this layer. 'Follow the wallpaper' instead keeps the layer matched to whatever wallpaper you set next." />
      </div>
      <span class="faint small src" title={source || 'No matugen or pywal colours found; using built-in colours'}>
        {source ? source.split('/').slice(-3).join('/') : 'built-in colours (no wallpaper file found)'}
      </span>
    </div>

    <div class="follow">
      <button type="button" class="switch" role="switch" aria-checked={themeOn} aria-label="Follow the wallpaper"
        onclick={() => setTheme(themeOn ? undefined : lead === 'tertiary' ? 'tertiary' : true, palettes[0]?.values)}><span class="knob"></span></button>
      <div class="fl">
        <b>Follow the wallpaper</b>
        <span class="faint small">{themeOn ? 'This layer recolours itself when your wallpaper changes. Colours you set below still win.' : 'Off: the layer keeps the colours set below.'}</span>
      </div>
      <Info title="theme" text="Writes theme = true on the layer. The effect then takes a colour combination made for it from the wallpaper's colours, and changes with the wallpaper. Lead picks which of the wallpaper's two main hues comes first." />
      <div class="seg" role="radiogroup" aria-label="Lead colour">
        {#each ['primary', 'tertiary'] as l}
          <button type="button" role="radio" aria-checked={lead === l} class:on={lead === l}
            onclick={() => { leadPick = l; if (themeOn) setTheme(l === 'tertiary' ? 'tertiary' : true, null); }}>{l}</button>
        {/each}
      </div>
    </div>

    {#if failed}
      <div class="msg"><Icon name="alert" size={13} /> {failed}</div>
    {:else}
      <div class="grid" aria-busy={loading}>
        {#each palettes as p (p.harmony)}
          {@const sw = paletteSwatches(p.values)}
          <button type="button" class="pal" onclick={() => pick(p)} title={HELP[p.harmony] || p.harmony} disabled={!sw.length}>
            <span class="strip">{#each sw as c, i (i)}<span style="background:{cssColor(c)}"></span>{/each}</span>
            <span class="name">{p.harmony}</span>
          </button>
        {/each}
      </div>
      <div class="foot">
        <button class="btn sm" type="button" onclick={() => load(null)} disabled={loading}><Icon name="dice" size={13} /> Shuffle</button>
        <label class="seed">Seed
          <input class="input mono" inputmode="numeric" bind:value={seedText} aria-label="Palette seed"
            onkeydown={(e) => { if (e.key === 'Enter') load(Number(seedText) || 0); }} onblur={() => { if (Number(seedText) !== seed) load(Number(seedText) || 0); }} /></label>
        <span class="faint small">The same seed always gives the same palettes.</span>
      </div>
    {/if}
  </section>
{/if}

<style>
  .wall { margin: 6px 0; padding: 12px; border-radius: 12px; border: 1px solid var(--line); display: grid; gap: 10px;
    background: linear-gradient(135deg, color-mix(in srgb, var(--accent-2) 10%, transparent), transparent 60%); }
  .head { display: flex; align-items: center; gap: 10px; flex-wrap: wrap; justify-content: space-between; }
  .t { display: flex; align-items: center; gap: 4px; }
  .src { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; max-width: 50%; }
  .small { font-size: 12px; }
  .follow { display: flex; align-items: center; gap: 10px; flex-wrap: wrap; }
  .fl { display: grid; flex: 1; min-width: 200px; }
  .switch { width: 38px; height: 22px; border-radius: 22px; border: 1px solid var(--line-2); background: var(--panel-3); position: relative; padding: 0; flex: none; }
  .switch .knob { position: absolute; top: 2px; left: 2px; width: 16px; height: 16px; border-radius: 50%; background: #fff; transition: left .15s; }
  .switch[aria-checked='true'] { background: var(--accent); border-color: transparent; }
  .switch[aria-checked='true'] .knob { left: 18px; }
  .seg { display: inline-flex; background: var(--bg-2); border: 1px solid var(--line-2); border-radius: 8px; padding: 2px; gap: 2px; }
  .seg button { border: 0; background: transparent; padding: 3px 10px; border-radius: 6px; color: var(--text-2); font-size: 12px; }
  .seg button.on { background: var(--accent); color: #fff; }
  .grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(120px, 1fr)); gap: 8px; }
  .grid[aria-busy='true'] { opacity: .6; }
  .pal { display: grid; gap: 4px; padding: 6px; border-radius: 9px; border: 1px solid var(--line); background: var(--panel-2); text-align: left; }
  .pal:hover:not(:disabled) { border-color: var(--accent); }
  .strip { display: flex; height: 22px; border-radius: 5px; overflow: hidden; }
  .strip span { flex: 1; }
  .name { font-size: 12px; text-transform: capitalize; color: var(--text-2); }
  .foot { display: flex; align-items: center; gap: 10px; flex-wrap: wrap; }
  .seed { display: flex; align-items: center; gap: 6px; font-size: 12px; color: var(--text-2); }
  .seed .input { width: 84px; height: 26px; }
  .msg { color: var(--warn); font-size: 12.5px; display: flex; gap: 6px; align-items: center; }
</style>
