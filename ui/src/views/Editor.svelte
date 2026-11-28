<script>
  import Icon from '../components/Icon.svelte';
  import Info from '../components/Info.svelte';
  import Keyboard from '../components/Keyboard.svelte';
  import ParamControl from '../components/ParamControl.svelte';
  import WallpaperColours from '../components/WallpaperColours.svelte';
  import { cssColor } from '../lib/theme.js';
  import Menu from '../components/Menu.svelte';
  import { onDestroy, untrack } from 'svelte';
  import { app, live, edit, editProfile, effectsById, toast, go, backend, resumeAuto } from '../lib/state.svelte.js';
  import { ownerOf } from '../lib/frames.js';
  import { errorsAt } from '../lib/validate.js';
  import { addLayer, defaultsFor, randomize, activate, renameProfile, duplicateProfile, REACTION_GROUP } from '../lib/actions.js';

  const name = $derived(app.editing && app.draft.profiles[app.editing] ? app.editing : Object.keys(app.draft.profiles)[0]);
  const prof = $derived(app.draft.profiles[name]);
  const layers = $derived(prof?.layers ?? []);
  const sel = $derived(Math.min(app.selectedLayer, layers.length - 1));
  const layer = $derived(layers[sel]);
  const effs = $derived(effectsById());
  const eff = $derived(layer ? effs[layer.type] : null);
  const owner = $derived(ownerOf(layers, app.geo, app.draft.zones, app.solo));
  // The real keyboard while it is showing this draft; otherwise the daemon
  // renders the draft off-screen (always when a layer is soloed, which is
  // only ever on screen).
  const onKeyboard = $derived(app.liveMode && app.solo === null && app.status.live_profile === name);
  let previewColors = $state.raw([]);
  $effect(() => {
    if (onKeyboard) { backend.dropPreview('editor'); return; }
    const ls = $state.snapshot(layers).map((l, i) => (app.solo === null ? l : { ...l, enabled: i === app.solo }));
    const zs = $state.snapshot(app.draft.zones);
    untrack(() => backend.preview('editor', ls, zs, 30, (c) => (previewColors = c)));
  });
  onDestroy(() => backend.dropPreview('editor'));
  const colors = $derived(onKeyboard ? live.colors : previewColors);
  const base = $derived(`profiles.${name}.layers.${sel}`);
  const layerErrors = (i) => errorsAt(app.errors, `profiles.${name}.layers.${i}`).filter((e) => e.level !== 'warn');

  let picking = $state(null); // { key: 'keys' | param key }
  let adding = $state(false);
  let addQ = $state('');
  let showAdvanced = $state(false);
  let dragIndex = $state(-1);
  let dropIndex = $state(-1);
  let editingName = $state(false);
  let nameDraft = $state('');

  const BLEND_HELP = {
    normal: 'Covers what is below.',
    add: 'Adds light: colours get brighter where layers overlap. Great for glows over a dark base.',
    multiply: 'Darkens: the layer below shows through tinted by this one. Use for shading or masks.',
    screen: 'Lightens softly without clipping to white as quickly as add.',
  };

  function setParam(key, value, coalesce) {
    edit((d) => {
      const L = d.profiles[name].layers[sel];
      if (value === undefined) delete L.params[key];
      else L.params[key] = value;
    }, { key: coalesce ? `${name}.${sel}.${key}` : null });
  }
  function setLayer(field, value, coalesce = false) {
    edit((d) => { d.profiles[name].layers[sel][field] = value; }, { key: coalesce ? `${name}.${sel}.${field}` : null });
  }
  function toggleLayer(i) {
    edit((d) => { const L = d.profiles[name].layers[i]; L.enabled = L.enabled === false; });
  }
  function removeLayer(i) {
    const removed = JSON.parse(JSON.stringify(layers[i]));
    edit((d) => { d.profiles[name].layers.splice(i, 1); });
    app.selectedLayer = Math.max(0, i - 1);
    toast(`Removed ${effs[removed.type]?.name ?? removed.type}`, { action: { label: 'Undo', run: () => edit((d) => d.profiles[name].layers.splice(i, 0, removed)) } });
  }
  function dupLayer(i) {
    edit((d) => { d.profiles[name].layers.splice(i + 1, 0, JSON.parse(JSON.stringify(d.profiles[name].layers[i]))); });
    app.selectedLayer = i + 1;
  }
  function move(from, to) {
    if (from === to || to < 0 || to >= layers.length) return;
    edit((d) => { const L = d.profiles[name].layers; const [m] = L.splice(from, 1); L.splice(to, 0, m); });
    app.selectedLayer = to;
    if (app.solo === from) app.solo = to;
  }
  function changeType(type) {
    edit((d) => { const L = d.profiles[name].layers[sel]; L.type = type; L.params = defaultsFor(type); });
  }
  // A generated palette: its colour keys replace the layer's.
  function applyPalette(values) {
    edit((d) => {
      const L = d.profiles[name].layers[sel];
      Object.assign(L.params, JSON.parse(JSON.stringify(values)));
    });
  }
  // Follow the wallpaper (theme = true / "tertiary") or stop. Turning it on
  // clears the layer's own values for the colours the theme provides, since
  // a layer's own colours win over the theme's.
  function setLayerTheme(value, recipeValues) {
    edit((d) => {
      const L = d.profiles[name].layers[sel];
      if (value === undefined) {
        delete L.params.theme;
        return;
      }
      L.params.theme = value;
      for (const key of Object.keys(recipeValues || {})) delete L.params[key];
    });
  }

  function resetAll() {
    edit((d) => { d.profiles[name].layers[sel].params = defaultsFor(layer.type); });
    toast('Every setting back to its default', { kind: 'info', short: true });
  }

  // Targeting: all keys, or zones + individual keys.
  const target = $derived(layer && (layer.zones?.length || layer.keys?.length) ? 'some' : 'all');
  function toggleZone(z) {
    edit((d) => {
      const L = d.profiles[name].layers[sel];
      L.zones = L.zones?.includes(z) ? L.zones.filter((x) => x !== z) : [...(L.zones || []), z];
    });
  }
  const pickSet = $derived.by(() => {
    if (!picking || !layer) return null;
    if (picking.key === 'keys') return new Set(layer.keys || []);
    const v = layer.params[picking.key];
    return new Set(Array.isArray(v) ? v : []);
  });
  function paint(label, on) {
    edit((d) => {
      const L = d.profiles[name].layers[sel];
      if (picking.key === 'keys') {
        const s = new Set(L.keys || []);
        on ? s.add(label) : s.delete(label);
        L.keys = [...s];
      } else {
        const cur = Array.isArray(L.params[picking.key]) ? L.params[picking.key] : [];
        // Ordered lists (bar keys): append in click order.
        L.params[picking.key] = on ? (cur.includes(label) ? cur : [...cur, label]) : cur.filter((k) => k !== label);
      }
    }, { key: `paint.${name}.${sel}.${picking.key}` });
  }
  const zoneOverlay = $derived.by(() => {
    if (!layer || picking) return null;
    const o = {};
    for (const z of layer.zones || []) for (const k of app.draft.zones[z] || []) o[k] = '#ffffff';
    for (const k of layer.keys || []) o[k] = '#ffffff';
    return Object.keys(o).length && app.showTargets ? o : null;
  });

  const groups = $derived.by(() => {
    if (!eff) return [];
    const g = new Map();
    for (const p of eff.params) {
      const k = p.group || 'Settings';
      if (!g.has(k)) g.set(k, []);
      g.get(k).push(p);
    }
    const rank = (k) => (k === 'Advanced' ? 3 : k === REACTION_GROUP ? 2 : k === 'Own reaction' ? 1.5 : 0);
    return [...g.entries()].sort((a, b) => rank(a[0]) - rank(b[0]));
  });
  const addable = $derived(app.effects.filter((e) => !addQ || e.name.toLowerCase().includes(addQ.toLowerCase()) || e.id.includes(addQ.toLowerCase())));
  const swatch = (l) => {
    const p = l.params || {};
    let cs = [p.colors, p.palette].find(Array.isArray) || [p.color, p.color_low, p.color_a, p.background, p.base_color, p.star, p.color_high, p.color_b, p.color_tip].filter(Boolean);
    if (!cs.length && p.theme !== undefined && p.theme !== false) cs = ['@deep', '@accent', '@glow'];
    cs = cs.map((c) => cssColor(c, '#000000'));
    return cs.length ? `linear-gradient(135deg in oklab, ${cs.length > 1 ? cs.join(',') : `${cs[0]},${cs[0]}`})` : 'linear-gradient(135deg,#8b6cff,#00d8ff)';
  };
  async function testPress() {
    try {
      const { key } = await backend.testPress();
      toast(`Pressed ${key}`, { kind: 'info', short: true });
    } catch (err) {
      toast(err.message, { kind: 'err' });
    }
  }
  const order = $derived(layers.map((_, i) => i).reverse()); // top-most first
</script>

{#if !prof}
  <div class="faint">No profile selected. <button class="btn sm" onclick={() => go('profiles')}>Pick one</button></div>
{:else}
<div class="editor">
  <div class="ehead">
    <select class="input pick" value={name} onchange={(e) => editProfile(e.currentTarget.value)} aria-label="Profile to edit">
      {#each Object.keys(app.draft.profiles) as p}<option value={p}>{p}</option>{/each}
    </select>
    {#if editingName}
      <form onsubmit={(e) => { e.preventDefault(); if (renameProfile(name, nameDraft.trim())) editingName = false; }} class="rename">
        <input class="input" bind:value={nameDraft} aria-label="Profile name" />
        <button class="btn sm primary">Rename</button><button type="button" class="btn sm" onclick={() => (editingName = false)}>Cancel</button>
      </form>
    {:else}
      <button class="btn ghost sm" onclick={() => { nameDraft = name; editingName = true; }}><Icon name="edit" size={13} /> Rename</button>
    {/if}
    <span class="grow"></span>
    {#if app.status.live_profile === name}
      <span class="chip ok" title="The keyboard shows this draft until you save, discard or resume automatic switching"><span class="dot" style="background:var(--ok)"></span>On the keyboard</span>
      <button class="btn ghost sm" onclick={resumeAuto}>Resume automatic</button>
    {:else}
      <span class="chip" title="The board here is rendered by the daemon off-screen; the keyboard shows the focused window's profile">Screen only</span>
    {/if}
    {#if app.solo !== null}<span class="chip warn">Solo: layer {app.solo + 1} <button class="x" onclick={() => (app.solo = null)} aria-label="Stop solo">×</button></span>{/if}
    <label class="chip tgl"><input type="checkbox" bind:checked={app.showTargets} /> Show targeted keys</label>
    <button class="btn" onclick={() => activate(name)} title="Switch the keyboard to this profile"><Icon name="play" /> Show on keyboard</button>
    <button class="btn" onclick={() => duplicateProfile(name)}><Icon name="copy" /> Duplicate</button>
  </div>

  <div class="stage">
    {#if picking}
      <div class="pickbar"><Icon name="target" /> Click or drag across keys for <b>{picking.key === 'keys' ? 'this layer' : picking.key}</b>.
        {#if picking.key !== 'keys'}<span class="faint">Order matters: keys fill in the order you click them.</span>{/if}
        <span class="grow"></span><button class="btn sm primary" onclick={() => (picking = null)}>Done</button></div>
    {/if}
    <Keyboard {colors} {owner} {layers} mode={picking ? 'select' : 'view'} selected={pickSet} onpaint={paint} overlay={zoneOverlay}
      label="Preview of profile {name}" />
  </div>

  <div class="cols">
    <section class="stack panel" aria-label="Layer stack">
      <div class="sh"><h2>Layers</h2>
        <Info title="Layer stack" text="Layers paint from the bottom up: the top layer is drawn last and covers the ones below it (unless its blend mode mixes them). Drag to reorder, the eye hides a layer, solo shows just one." />
        <span class="grow"></span>
        <button class="btn sm primary" onclick={() => (adding = !adding)} aria-expanded={adding}><Icon name="plus" size={14} /> Add layer</button>
      </div>
      {#if adding}
        <div class="adder">
          <input class="input" placeholder="Search effects…" bind:value={addQ} aria-label="Search effects to add" />
          <div class="addlist">
            {#each addable as e}
              <button onclick={() => { addLayer(name, e.id); adding = false; addQ = ''; }}>
                <span class="cat {e.category}"></span><b>{e.name}</b><span class="faint small">{e.description}</span>
              </button>
            {/each}
          </div>
        </div>
      {/if}
      <ol class="layers">
        {#each order as i (i + ':' + layers[i].type)}
          {@const l = layers[i]}
          {@const bad = layerErrors(i).length}
          <li
            class:sel={i === sel} class:off={l.enabled === false} class:solo={app.solo === i}
            class:dropbefore={dropIndex === i && dragIndex > i} class:dropafter={dropIndex === i && dragIndex < i}
            draggable="true"
            ondragstart={(e) => { dragIndex = i; e.dataTransfer.effectAllowed = 'move'; }}
            ondragover={(e) => { e.preventDefault(); dropIndex = i; }}
            ondragend={() => { dragIndex = -1; dropIndex = -1; }}
            ondrop={(e) => { e.preventDefault(); move(dragIndex, i); dragIndex = -1; dropIndex = -1; }}
          >
            <span class="grip" title="Drag to reorder"><Icon name="grip" size={14} /></span>
            <button class="lmain" onclick={() => (app.selectedLayer = i)} aria-pressed={i === sel}
              onkeydown={(e) => { if (e.altKey && e.key === 'ArrowUp') { e.preventDefault(); move(i, i + 1); } if (e.altKey && e.key === 'ArrowDown') { e.preventDefault(); move(i, i - 1); } }}
              aria-label="Layer {i + 1}: {effs[l.type]?.name ?? l.type}. Alt+Up/Down to move.">
              <span class="sw" style="background:{swatch(l)}"></span>
              <span class="ltxt">
                <b>{effs[l.type]?.name ?? l.type}</b>
                <span class="faint small">{l.zones?.length || l.keys?.length ? [...(l.zones || []), ...(l.keys?.length ? [`${l.keys.length} keys`] : [])].join(', ') : 'All keys'}{l.blend && l.blend !== 'normal' ? ` · ${l.blend}` : ''}{(l.opacity ?? 1) < 1 ? ` · ${Math.round(l.opacity * 100)}%` : ''}</span>
              </span>
              {#if bad}<span class="chip err" title="{bad} problem(s)"><Icon name="alert" size={11} />{bad}</span>{/if}
            </button>
            <button class="ib" class:on={app.solo === i} aria-pressed={app.solo === i} title="Solo: show only this layer on screen" aria-label="Solo layer {i + 1}"
              onclick={() => (app.solo = app.solo === i ? null : i)}>S</button>
            <button class="ib" title={l.enabled === false ? 'Show layer' : 'Hide layer'} aria-label={l.enabled === false ? 'Show layer' : 'Hide layer'} onclick={() => toggleLayer(i)}>
              <Icon name={l.enabled === false ? 'eyeOff' : 'eye'} size={15} /></button>
            <Menu items={[
              { label: 'Move up', icon: 'chevron', run: () => move(i, i + 1), disabled: i === layers.length - 1 },
              { label: 'Move down', icon: 'chevronDown', run: () => move(i, i - 1), disabled: i === 0 },
              { label: 'Duplicate', icon: 'copy', run: () => dupLayer(i) },
              '-',
              { label: 'Delete layer', icon: 'trash', danger: true, run: () => removeLayer(i) },
            ]} />
          </li>
        {/each}
      </ol>
      <div class="faint small bottom">Bottom of the stack · drawn first</div>
    </section>

    {#if layer && eff}
      <section class="inspector panel" aria-label="Layer settings">
        <div class="ih">
          <span class="sw big" style="background:{swatch(layer)}"></span>
          <div class="it">
            <div class="row"><h2>{eff.name}</h2><Info title={eff.name} text={eff.description} /><span class="chip cat-chip {eff.category}">{eff.category}</span></div>
            <div class="faint small">{eff.description}</div>
          </div>
          <span class="grow"></span>
          <button class="btn sm" onclick={() => randomize(name, sel)} title="Vary this layer's settings within sensible ranges, with colours from a fresh wallpaper palette"><Icon name="dice" size={14} /> Randomize</button>
          <Menu items={[
            { label: 'Reset all settings', icon: 'reset', run: resetAll },
            { label: 'Show in effect library', icon: 'sparkles', run: () => go('effects') },
          ]} />
        </div>

        <div class="section">
          <h3>Effect</h3>
          <select class="input" value={layer.type} onchange={(e) => changeType(e.currentTarget.value)} aria-label="Effect type">
            {#each ['ambient', 'reactive', 'status', 'utility', 'game'] as cat}
              <optgroup label={cat}>
                {#each app.effects.filter((e) => e.category === cat) as e}<option value={e.id}>{e.name}</option>{/each}
              </optgroup>
            {/each}
          </select>
        </div>

        <div class="section comp">
          <h3>How it mixes</h3>
          <div class="param">
            <div class="ph"><span>Blend</span><Info title="blend" text="How this layer combines with the layers under it. Normal covers them; add and screen brighten (glows over a dark base); multiply darkens (tinting, shading)." range="normal · add · multiply · screen" def="normal" /></div>
            <div class="seg" role="radiogroup" aria-label="Blend mode">
              {#each ['normal', 'add', 'multiply', 'screen'] as b}
                <button role="radio" aria-checked={(layer.blend ?? 'normal') === b} class:on={(layer.blend ?? 'normal') === b} title={BLEND_HELP[b]} onclick={() => setLayer('blend', b)}>{b}</button>
              {/each}
            </div>
          </div>
          <div class="param">
            <div class="ph"><span>Opacity</span><Info title="opacity" text="How strongly this layer shows. 100% = fully as drawn; lower lets the layers below show through." range="0 – 100%" def="100%" />
              <span class="grow"></span><span class="mono faint">{Math.round((layer.opacity ?? 1) * 100)}%</span></div>
            <input type="range" min="0" max="1" step="0.01" value={layer.opacity ?? 1} style="--fill:{(layer.opacity ?? 1) * 100}%" aria-label="Opacity"
              oninput={(e) => setLayer('opacity', +e.currentTarget.value, true)} />
          </div>
          <div class="param">
            <div class="ph"><span>Keys it covers</span><Info title="zones / keys" text="Which keys this layer paints. All keys, or only named zones plus any individual keys you pick. Keys it doesn't cover keep whatever the layers below drew." /></div>
            <div class="seg" role="radiogroup" aria-label="Target">
              <button role="radio" aria-checked={target === 'all'} class:on={target === 'all'} onclick={() => edit((d) => { const L = d.profiles[name].layers[sel]; L.zones = []; L.keys = []; })}>All keys</button>
              <button role="radio" aria-checked={target === 'some'} class:on={target === 'some'} onclick={() => { if (target === 'all') picking = { key: 'keys' }; }}>Some keys</button>
            </div>
            <div class="zones">
              {#each Object.keys(app.draft.zones) as z}
                <button class="chip zone" class:accent={layer.zones?.includes(z)} aria-pressed={!!layer.zones?.includes(z)} onclick={() => toggleZone(z)}>{z} <span class="faint">{app.draft.zones[z].length}</span></button>
              {/each}
              <button class="btn sm" onclick={() => (picking = picking ? null : { key: 'keys' })}><Icon name="target" size={13} /> {picking?.key === 'keys' ? 'Done picking' : `Pick keys${layer.keys?.length ? ` (${layer.keys.length})` : ''}`}</button>
              <button class="btn ghost sm" onclick={() => go('zones')}>Edit zones…</button>
            </div>
            {#each errorsAt(app.errors, base + '.zones').concat(errorsAt(app.errors, base + '.keys')) as e}<div class="msg"><Icon name="alert" size={12} /> {e.message}</div>{/each}
          </div>
        </div>

        <WallpaperColours schema={eff} {layer} apply={applyPalette} setTheme={setLayerTheme} />

        {#each groups as [g, params]}
          {#if g !== 'Advanced' || showAdvanced}
            <div class="section" class:reaction={g === REACTION_GROUP}>
              {#if g === REACTION_GROUP}
                <div class="rhead">
                  <div><h3>{g}</h3>
                    <p class="faint small">How keys light up under your fingers. The same settings work on every effect that reacts.</p></div>
                  <span class="grow"></span>
                  <button class="btn sm" onclick={testPress} title="Fire a pretend keypress on a random key, on screen and on the keyboard">
                    <Icon name="zap" size={13} /> Press to test</button>
                </div>
              {:else}
                <h3>{g === 'Own reaction' ? `${eff.name}'s own reaction` : g}</h3>
              {/if}
              <div class="params">
                {#each params as p (p.key)}
                  <ParamControl {p} value={layer.params[p.key]} has={p.key in layer.params} set={(v, c) => setParam(p.key, v, c)}
                    errors={errorsAt(app.errors, `${base}.params.${p.key}`)} effect={eff} params={layer.params}
                    onpick={(key) => (picking = picking?.key === key ? null : { key })} />
                {/each}
              </div>
            </div>
          {/if}
        {/each}
        {#if groups.some(([g]) => g === 'Advanced')}
          <button class="btn ghost sm" onclick={() => (showAdvanced = !showAdvanced)}>{showAdvanced ? 'Hide' : 'Show'} advanced settings</button>
        {/if}
        {#each Object.keys(layer.params).filter((k) => k !== 'theme' && !eff.params.some((p) => p.key === k)) as k}
          <div class="msg warn"><Icon name="alert" size={12} /> <span class="mono">{k}</span> is not a setting of {eff.name} and is ignored.
            <button class="btn ghost sm" onclick={() => setParam(k, undefined, false)}>Remove</button></div>
        {/each}
      </section>
    {:else}
      <section class="inspector panel empty"><p class="faint">This profile has no layers yet.</p>
        <button class="btn primary" onclick={() => (adding = true)}><Icon name="plus" /> Add a layer</button></section>
    {/if}
  </div>
</div>
{/if}

<style>
  .editor { display: grid; gap: 16px; max-width: 1400px; margin: 0 auto; }
  .ehead { display: flex; gap: 8px; align-items: center; flex-wrap: wrap; }
  .pick { font-weight: 650; font-size: 15px; height: 36px; min-width: 200px; }
  .rename { display: flex; gap: 6px; }
  .grow { flex: 1; }
  .tgl { cursor: pointer; gap: 6px; }
  .x { border: 0; background: none; color: inherit; padding: 0 0 0 4px; }
  /* The preview stays pinned while the settings scroll underneath it. */
  .stage {
    display: grid; gap: 10px; padding: 6px 0 14px; position: sticky; top: -20px; z-index: 6;
    background: linear-gradient(var(--bg) 85%, transparent); justify-items: center;
  }
  .stage > :global(.board-wrap) { width: min(100%, calc(36vh * 2.55)); }
  .pickbar { width: 100%; }
  @media (max-height: 700px) { .stage { position: static; } }
  .pickbar { display: flex; gap: 8px; align-items: center; padding: 8px 12px; border-radius: 10px; background: var(--accent-soft); color: var(--accent-text); flex-wrap: wrap; }
  .cols { display: grid; grid-template-columns: minmax(280px, 360px) 1fr; gap: 16px; align-items: start; }
  @media (max-width: 960px) { .cols { grid-template-columns: 1fr; } }
  .stack { padding: 12px; display: grid; gap: 10px; }
  .sh { display: flex; align-items: center; gap: 4px; }
  .layers { list-style: none; margin: 0; padding: 0; display: grid; gap: 4px; }
  .layers li {
    display: flex; align-items: center; gap: 2px; border-radius: 10px; border: 1px solid transparent; padding: 4px 4px 4px 2px;
    background: var(--panel-2); transition: background .12s, border-color .12s;
  }
  .layers li:hover { border-color: var(--line-2); }
  .layers li.sel { border-color: var(--accent); background: var(--accent-soft); }
  .layers li.off { opacity: .5; }
  .layers li.dropbefore { box-shadow: 0 -2px 0 var(--accent); }
  .layers li.dropafter { box-shadow: 0 2px 0 var(--accent); }
  .grip { cursor: grab; color: var(--text-3); display: grid; padding: 0 2px; }
  .lmain { flex: 1; display: flex; align-items: center; gap: 10px; border: 0; background: none; text-align: left; padding: 4px; min-width: 0; }
  .ltxt { display: grid; min-width: 0; }
  .ltxt b { font-size: 13.5px; }
  .ltxt span { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .sw { width: 30px; height: 30px; border-radius: 8px; flex: none; box-shadow: inset 0 0 0 1px rgba(255,255,255,.1); }
  .sw.big { width: 42px; height: 42px; border-radius: 11px; }
  .ib { width: 28px; height: 28px; border: 0; border-radius: 6px; background: transparent; color: var(--text-3); display: grid; place-items: center; font-weight: 700; font-size: 12px; }
  .ib:hover { background: var(--panel-3); color: var(--text); }
  .ib.on { background: var(--warn); color: #000; }
  .small { font-size: 12px; }
  .bottom { text-align: center; }
  .adder { display: grid; gap: 6px; }
  .addlist { max-height: 300px; overflow: auto; display: grid; gap: 2px; }
  .addlist button { display: grid; grid-template-columns: auto 1fr; column-gap: 8px; text-align: left; border: 0; background: transparent; padding: 7px 8px; border-radius: 8px; }
  .addlist button:hover { background: var(--panel-2); }
  .addlist .faint { grid-column: 2; }
  .cat { width: 8px; height: 8px; border-radius: 50%; margin-top: 6px; grid-row: span 2; }
  .cat.ambient, .cat-chip.ambient { background: #8b6cff; } .cat.reactive, .cat-chip.reactive { background: #00c2e0; }
  .cat.status, .cat-chip.status { background: #3ddc97; } .cat.utility, .cat-chip.utility { background: #ffb547; } .cat.game, .cat-chip.game { background: #ff5d9e; }
  .cat-chip { color: #000; border: 0; font-weight: 600; }
  .inspector { padding: 14px; display: grid; gap: 6px; }
  .inspector.empty { place-items: center; padding: 40px; }
  .ih { display: flex; align-items: center; gap: 12px; padding: 2px 2px 10px; border-bottom: 1px solid var(--line); flex-wrap: wrap; }
  .it { display: grid; gap: 2px; min-width: 0; }
  .row { display: flex; align-items: center; gap: 6px; }
  .section { display: grid; gap: 4px; padding: 10px 0 4px; }
  .section > h3 { padding: 0 12px; }
  .section > select { margin: 0 12px; }
  .params { display: grid; grid-template-columns: repeat(auto-fill, minmax(280px, 1fr)); gap: 2px 8px; }
  .comp { grid-template-columns: 1fr; }
  .section.reaction { margin: 8px 0; padding: 12px 4px 6px; border-radius: 12px; background: linear-gradient(135deg, var(--accent-soft), transparent 60%); border: 1px solid var(--line); }
  .rhead { display: flex; align-items: flex-start; gap: 10px; padding: 0 12px; }
  .rhead p { margin: 2px 0 0; }
  .param { display: grid; gap: 6px; padding: 8px 12px; }
  .ph { display: flex; align-items: center; gap: 4px; font-weight: 550; font-size: 13px; }
  .seg { display: inline-flex; background: var(--bg-2); border: 1px solid var(--line-2); border-radius: 8px; padding: 2px; gap: 2px; justify-self: start; flex-wrap: wrap; }
  .seg button { border: 0; background: transparent; padding: 4px 12px; border-radius: 6px; color: var(--text-2); font-size: 12.5px; }
  .seg button.on { background: var(--accent); color: #fff; }
  .zones { display: flex; flex-wrap: wrap; gap: 6px; align-items: center; }
  .zone { cursor: pointer; }
  .msg { font-size: 12px; color: var(--err); display: flex; gap: 6px; align-items: center; padding: 0 12px; }
  .msg.warn { color: var(--warn); }
</style>
