<script>
  // One effect setting, drawn from its schema: slider, switch, colour, palette,
  // choice or key list. Shows its ⓘ, a reset-to-default and any live-check error.
  import Icon from './Icon.svelte';
  import Info from './Info.svelte';
  import { app } from '../lib/state.svelte.js';
  import { cssColor, isToken, themeColors } from '../lib/theme.js';

  let { p, value, set, has = true, errors = [], effect = null, params = {}, onpick = null } = $props();

  const v = $derived(has ? value : p.default);
  const isDefault = $derived(!has || JSON.stringify(value) === JSON.stringify(p.default));
  const err = $derived(errors.find((e) => e.level !== 'warn'));
  const warn = $derived(errors.find((e) => e.level === 'warn'));
  const pretty = (k) => k.replace(/_/g, ' ').replace(/^./, (c) => c.toUpperCase());
  let text = $state('');
  let editingText = $state(false);

  const fill = $derived(
    (p.type === 'float' || p.type === 'int') && p.max > p.min ? `${((Number(v) - p.min) / (p.max - p.min)) * 100}%` : '0%'
  );
  const range = $derived(p.type === 'float' || p.type === 'int' ? `${p.min} – ${p.max}` : p.type === 'enum' ? (p.options || []).join(' · ') : '');
  const example = $derived(
    effect && (p.type === 'float' || p.type === 'int') && effect.category !== 'game'
      ? {
          low: [{ type: effect.id, params: { ...params, [p.key]: p.min + (p.max - p.min) * 0.1 } }],
          high: [{ type: effect.id, params: { ...params, [p.key]: p.min + (p.max - p.min) * 0.8 } }],
          lowLabel: 'Lower', highLabel: 'Higher',
        }
      : null
  );
  const asList = (x) => (Array.isArray(x) ? x : String(x ?? '').split(',').map((s) => s.trim()).filter(Boolean));
  const id = `p-${p.key}-${Math.random().toString(36).slice(2, 6)}`;

  function num(raw, coalesce = true) {
    const n = p.type === 'int' ? Math.round(Number(raw)) : Number(raw);
    set(Number.isNaN(n) ? raw : n, coalesce);
  }
  function fmtNum(n) {
    if (p.type === 'int') return String(n);
    const step = p.step || 0.01;
    const dec = Math.max(0, Math.min(4, Math.ceil(-Math.log10(step))));
    return Number(n).toFixed(dec);
  }
  let dragFrom = -1;
  // An open choice whose custom value is a colour (reactive_color, chroma fill).
  const colorCustom = $derived(p.custom === 'color' || p.key.includes('color'));
  let pick = $state(-1);
</script>

<div class="param" class:err={!!err} class:changed={!isDefault}>
  <div class="head">
    <label for={id}>{p.label || pretty(p.key)}</label>
    <Info title={p.key} text={p.help} {range} def={p.default} {example} />
    <span class="grow"></span>
    {#if !isDefault}
      <button class="btn ghost icon sm reset" type="button" title="Reset to default ({Array.isArray(p.default) ? p.default.join(', ') : p.default})"
        aria-label="Reset {p.key} to default" onclick={() => set(undefined, false)}><Icon name="reset" size={13} /></button>
    {/if}
    {#if p.type === 'float' || p.type === 'int'}
      <input class="input mono numbox" class:invalid={!!err} type="text" inputmode="decimal" aria-label="{p.key} value"
        value={editingText ? text : fmtNum(v)}
        onfocus={(e) => { editingText = true; text = fmtNum(v); e.currentTarget.select(); }}
        oninput={(e) => { text = e.currentTarget.value; num(text, false); }}
        onblur={() => (editingText = false)}
        onkeydown={(e) => {
          if (e.key === 'ArrowUp' || e.key === 'ArrowDown') {
            e.preventDefault();
            const d = (p.step || 0.01) * (e.shiftKey ? 10 : 1) * (e.key === 'ArrowUp' ? 1 : -1);
            const n = Math.min(p.max, Math.max(p.min, Number(v) + d));
            text = fmtNum(n); num(n);
          }
          if (e.key === 'Enter') e.currentTarget.blur();
        }} />
    {/if}
  </div>

  {#if p.type === 'float' || p.type === 'int'}
    <input {id} type="range" min={p.min} max={p.max} step={p.step || (p.type === 'int' ? 1 : 0.01)} value={v}
      style="--fill:{fill}" aria-valuetext={fmtNum(v)} oninput={(e) => num(e.currentTarget.value)} />
  {:else if p.type === 'bool'}
    <button {id} type="button" class="switch" role="switch" aria-checked={!!v} aria-label={p.key} onclick={() => set(!v, false)}>
      <span class="knob"></span>
    </button>
  {:else if p.type === 'color'}
    <div class="color-row">
      <label class="swatch" class:token={isToken(v)} style="background:{cssColor(v)}" title={isToken(v) ? `${v}: follows your wallpaper` : v}>
        <input type="color" value={cssColor(v)} aria-label="{p.key} colour picker"
          oninput={(e) => set(e.currentTarget.value, true)} />
      </label>
      <input {id} class="input mono" class:invalid={!!err} value={v} spellcheck="false"
        oninput={(e) => set(e.currentTarget.value.trim(), true)} />
    </div>
    {#if themeColors().length}
      <div class="tokens" role="group" aria-label="Wallpaper colours for {p.key}">
        {#each themeColors() as t (t.name)}
          <button type="button" class="tok" class:on={v === '@' + t.name} style="background:{t.hex}" title="@{t.name} ({t.hex}): follows your wallpaper"
            aria-label="Use wallpaper colour @{t.name}" onclick={() => set('@' + t.name, false)}></button>
        {/each}
        <span class="faint tokhint">wallpaper</span>
      </div>
    {/if}
  {:else if p.type === 'colors'}
    {@const list = asList(v)}
    <div class="palette" role="list" aria-label="{p.key} palette">
      <div class="grad" title="Blended in OKLab, as the keyboard blends it" style="background:linear-gradient(90deg in oklab,{list.map((c) => cssColor(c, '')).filter(Boolean).join(',') || '#000,#000'})"></div>
      <div class="sw-row">
        {#each list as c, i (i + c)}
          <div class="pal-item" role="listitem" draggable="true"
            ondragstart={() => (dragFrom = i)}
            ondragover={(e) => e.preventDefault()}
            ondrop={() => { if (dragFrom < 0 || dragFrom === i) return; const n = [...list]; const [m] = n.splice(dragFrom, 1); n.splice(i, 0, m); set(n, false); dragFrom = -1; }}>
            <label class="swatch big" class:token={isToken(c)} class:bad={!/^#[0-9a-f]{6}$/i.test(c) && !isToken(c)} class:picked={pick === i}
              style="background:{cssColor(c)}" title="{c}{isToken(c) ? ' (follows your wallpaper)' : ''}. Drag to reorder.">
              <input type="color" value={cssColor(c)} aria-label="Colour {i + 1}"
                onfocus={() => (pick = i)}
                oninput={(e) => { const n = [...list]; n[i] = e.currentTarget.value; set(n, true); }} />
            </label>
            {#if list.length > 1}
              <button class="rm" type="button" aria-label="Remove colour {i + 1}" onclick={() => set(list.filter((_, j) => j !== i), false)}>×</button>
            {/if}
          </div>
        {/each}
        <button class="swatch big add" type="button" aria-label="Add colour" onclick={() => set([...list, list[list.length - 1] || '#ffffff'], false)}><Icon name="plus" size={14} /></button>
      </div>
      {#if themeColors().length}
        <div class="tokens" role="group" aria-label="Wallpaper colours for {p.key}">
          {#each themeColors() as t (t.name)}
            <button type="button" class="tok" style="background:{t.hex}" title="@{t.name} ({t.hex}): {pick >= 0 && pick < list.length ? `replaces colour ${pick + 1}` : 'adds it'}"
              aria-label="Use wallpaper colour @{t.name}"
              onclick={() => { const n = [...list]; if (pick >= 0 && pick < n.length) n[pick] = '@' + t.name; else n.push('@' + t.name); set(n, false); }}></button>
          {/each}
          <span class="faint tokhint">{pick >= 0 && pick < list.length ? `wallpaper → colour ${pick + 1}` : 'wallpaper: click a swatch first to replace it'}</span>
        </div>
      {/if}
    </div>
  {:else if p.type === 'enum' && p.open}
    {@const opts = (p.options || []).map((o) => (typeof o === 'string' ? o : o.value))}
    {@const custom = !opts.includes(v)}
    <div class="open-enum">
      <div class="seg" role="radiogroup" aria-label={p.key}>
        {#each opts as o}
          <button type="button" role="radio" aria-checked={v === o} class:on={v === o} onclick={() => set(o, false)}>{o}</button>
        {/each}
        <button type="button" role="radio" aria-checked={custom} class:on={custom}
          onclick={() => { if (!custom) set(colorCustom ? '#FFFFFF' : '', false); }}>{colorCustom ? 'colour' : 'custom'}</button>
      </div>
      {#if custom}
        {#if colorCustom}
          <div class="color-row">
            <label class="swatch" style="background:{/^#[0-9a-f]{6}$/i.test(v) ? v : '#000'}">
              <input type="color" value={/^#[0-9a-f]{6}$/i.test(v) ? v : '#ffffff'} aria-label="{p.key} colour picker" oninput={(e) => set(e.currentTarget.value, true)} />
            </label>
            <input class="input mono" class:invalid={!!err} value={v} spellcheck="false" aria-label="{p.key} value" oninput={(e) => set(e.currentTarget.value.trim(), true)} />
          </div>
        {:else}
          <input {id} class="input" value={v ?? ''} aria-label="{p.key} value" oninput={(e) => set(e.currentTarget.value, true)} />
        {/if}
      {/if}
    </div>
  {:else if p.type === 'enum'}
    {@const opts = (p.options || []).map((o) => (typeof o === 'string' ? o : o.value))}
    {#if opts.length <= 4}
      <div class="seg" role="radiogroup" aria-label={p.key}>
        {#each opts as o}
          <button type="button" role="radio" aria-checked={v === o} class:on={v === o} onclick={() => set(o, false)}>{o}</button>
        {/each}
      </div>
    {:else}
      <select {id} class="input" value={v} onchange={(e) => set(e.currentTarget.value, false)}>
        {#each opts as o}<option value={o}>{o}</option>{/each}
      </select>
    {/if}
  {:else if p.type === 'keys'}
    {@const list = asList(v)}
    <div class="keys">
      {#each list as k, i}
        <span class="chip" class:err={!app.geo.keys.some((x) => x.label === k)}>{k}
          <button type="button" class="x" aria-label="Remove {k}" onclick={() => set(list.filter((_, j) => j !== i), false)}>×</button></span>
      {/each}
      {#if !list.length}<span class="faint">All keys</span>{/if}
      {#if onpick}<button class="btn sm" type="button" onclick={() => onpick(p.key, list)}><Icon name="target" size={13} /> Pick on board</button>{/if}
    </div>
  {:else}
    <input {id} class="input" value={v ?? ''} placeholder={p.placeholder || ''} spellcheck="false" oninput={(e) => set(e.currentTarget.value, true)} />
  {/if}

  {#if err}<div class="msg err" role="alert"><Icon name="alert" size={12} /> {err.message}</div>
  {:else if warn}<div class="msg warn"><Icon name="alert" size={12} /> {warn.message}</div>{/if}
</div>

<style>
  .param { display: grid; gap: 6px; padding: 10px 12px; border-radius: 10px; transition: background .15s; }
  .param:hover { background: var(--panel-2); }
  .param.err { background: var(--err-soft); }
  .head { display: flex; align-items: center; gap: 4px; min-height: 26px; }
  .head label { font-weight: 550; font-size: 13px; }
  .changed .head label::after { content: '•'; color: var(--accent); margin-left: 5px; }
  .grow { flex: 1; }
  .numbox { width: 72px; height: 26px; text-align: right; padding: 0 8px; }
  .reset { color: var(--text-3); }
  .switch {
    width: 38px; height: 22px; border-radius: 22px; border: 1px solid var(--line-2); background: var(--panel-3);
    position: relative; padding: 0; transition: background .15s;
  }
  .switch .knob { position: absolute; top: 2px; left: 2px; width: 16px; height: 16px; border-radius: 50%; background: #fff; transition: left .15s; box-shadow: 0 1px 3px rgba(0,0,0,.4); }
  .switch[aria-checked='true'] { background: var(--accent); border-color: transparent; }
  .switch[aria-checked='true'] .knob { left: 18px; }
  .color-row { display: flex; gap: 8px; align-items: center; }
  .color-row .input { flex: 1; height: 30px; }
  .swatch {
    position: relative; display: block; width: 30px; height: 30px; border-radius: 8px; border: 1px solid var(--line-2); flex: none; cursor: pointer;
    box-shadow: inset 0 0 0 2px rgba(0,0,0,.15);
  }
  .swatch input { position: absolute; inset: 0; opacity: 0; cursor: pointer; width: 100%; height: 100%; }
  .swatch.big { width: 34px; height: 34px; }
  .swatch.bad { outline: 2px solid var(--err); }
  .swatch.token::after { content: '@'; position: absolute; right: 2px; bottom: 0; font-size: 10px; font-weight: 800; color: #fff; text-shadow: 0 0 2px #000; pointer-events: none; }
  .swatch.picked { outline: 2px solid var(--accent); outline-offset: 2px; }
  .tokens { display: flex; flex-wrap: wrap; gap: 4px; align-items: center; }
  .tok { width: 18px; height: 18px; border-radius: 5px; border: 1px solid var(--line-2); padding: 0; cursor: pointer; }
  .tok:hover { transform: scale(1.15); }
  .tok.on { outline: 2px solid var(--accent); outline-offset: 1px; }
  .tokhint { font-size: 11px; margin-left: 4px; }
  .swatch.add { display: grid; place-items: center; background: var(--panel-2); color: var(--text-2); border-style: dashed; }
  .palette { display: grid; gap: 8px; }
  .grad { height: 10px; border-radius: 6px; border: 1px solid var(--line); }
  .sw-row { display: flex; flex-wrap: wrap; gap: 8px; }
  .pal-item { position: relative; }
  .pal-item .rm {
    position: absolute; top: -6px; right: -6px; width: 16px; height: 16px; border-radius: 50%; border: 0; padding: 0;
    background: var(--panel-3); color: var(--text-2); font-size: 12px; line-height: 16px; display: none;
  }
  .pal-item:hover .rm, .pal-item:focus-within .rm { display: block; }
  .seg { display: inline-flex; background: var(--bg-2); border: 1px solid var(--line-2); border-radius: 8px; padding: 2px; gap: 2px; flex-wrap: wrap; }
  .seg button { border: 0; background: transparent; padding: 4px 10px; border-radius: 6px; color: var(--text-2); font-size: 12.5px; }
  .seg button.on { background: var(--accent); color: #fff; }
  .open-enum { display: grid; gap: 8px; }
  .keys { display: flex; flex-wrap: wrap; gap: 5px; align-items: center; }
  .chip .x { border: 0; background: none; padding: 0 0 0 2px; color: inherit; opacity: .6; }
  .chip.err { background: var(--err-soft); color: var(--err); }
  .msg { font-size: 12px; display: flex; gap: 5px; align-items: center; }
  .msg.err { color: var(--err); }
  .msg.warn { color: var(--warn); }
</style>
