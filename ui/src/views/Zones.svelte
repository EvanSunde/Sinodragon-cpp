<script>
  // Zone painter: named groups of keys, painted by clicking or dragging.
  import Icon from '../components/Icon.svelte';
  import Info from '../components/Info.svelte';
  import Keyboard from '../components/Keyboard.svelte';
  import { app, edit, toast } from '../lib/state.svelte.js';
  import { errorsAt } from '../lib/validate.js';

  const COLORS = ['#ff5d6c', '#ffb547', '#3ddc97', '#00d8ff', '#8b6cff', '#ff4fd8', '#c0ff3c', '#ff8a3c'];
  const names = $derived(Object.keys(app.draft.zones));
  let current = $state(null);
  const zone = $derived(current && app.draft.zones[current] ? current : names[0]);
  const colorOf = (z) => COLORS[names.indexOf(z) % COLORS.length];
  const dim = $derived(app.geo.keys.reduce((a, k) => { a[k.index] = [22, 24, 30]; return a; }, []));
  const overlay = $derived.by(() => {
    const o = {};
    for (const z of names) if (z !== zone) for (const k of app.draft.zones[z]) o[k] ??= colorOf(z);
    for (const k of app.draft.zones[zone] || []) o[k] = colorOf(zone);
    return o;
  });
  const selected = $derived(new Set(app.draft.zones[zone] || []));
  const usedBy = (z) => Object.entries(app.draft.profiles).filter(([, p]) => p.layers.some((l) => l.zones?.includes(z))).map(([n]) => n);

  function paint(label, on) {
    edit((d) => {
      const s = new Set(d.zones[zone]);
      on ? s.add(label) : s.delete(label);
      d.zones[zone] = [...s];
    }, { key: `zone.${zone}` });
  }
  function add() {
    let n = 'zone', i = 1;
    while (app.draft.zones[`${n}${i}`]) i++;
    edit((d) => { d.zones[`${n}${i}`] = []; });
    current = `${n}${i}`;
  }
  function rename(from, to) {
    to = to.trim();
    if (!to || to === from) return;
    if (!/^[A-Za-z0-9_-]+$/.test(to)) return toast('Use letters, digits, _ and - only', { kind: 'err' });
    if (app.draft.zones[to]) return toast(`${to} already exists`, { kind: 'err' });
    edit((d) => {
      d.zones = Object.fromEntries(Object.entries(d.zones).map(([k, v]) => [k === from ? to : k, v]));
      for (const p of Object.values(d.profiles)) for (const l of p.layers) if (l.zones) l.zones = l.zones.map((z) => (z === from ? to : z));
    });
    current = to;
    toast(`Renamed zone to ${to}; layers using it were updated`, { kind: 'ok' });
  }
  function remove(z) {
    const keys = app.draft.zones[z];
    const users = usedBy(z);
    edit((d) => { delete d.zones[z]; });
    toast(`Deleted ${z}${users.length ? ` — still used by ${users.join(', ')}` : ''}`, { kind: users.length ? 'err' : 'info', action: { label: 'Undo', run: () => edit((d) => { d.zones[z] = keys; }) } });
  }
  function bulk(kind) {
    edit((d) => {
      if (kind === 'clear') d.zones[zone] = [];
      if (kind === 'invert') d.zones[zone] = app.geo.keys.map((k) => k.label).filter((l) => !selected.has(l));
      if (kind === 'row') {
        const rows = new Set(app.geo.keys.filter((k) => selected.has(k.label)).map((k) => k.row));
        d.zones[zone] = app.geo.keys.filter((k) => rows.has(k.row)).map((k) => k.label);
      }
    });
  }
</script>

<div class="page">
  <div class="intro">
    <p class="muted">Zones are named groups of keys that layers can target, like <span class="mono">function</span> or <span class="mono">wasd</span>. Pick a zone, then click or drag across the board to add or remove keys.</p>
    <Info title="Zones" text="A layer set to a zone only paints those keys. One zone can be used by many layers and profiles, so changing it here updates all of them." />
  </div>
  <div class="board">
    <Keyboard colors={dim} mode="select" {selected} onpaint={paint} {overlay} glow={false} label="Zone painter" />
  </div>
  <div class="cols">
    <section class="panel list">
      <div class="lh"><h2>Zones</h2><span class="grow"></span><button class="btn sm primary" onclick={add}><Icon name="plus" size={13} /> New zone</button></div>
      <ul>
        {#each names as z (z)}
          <li class:on={z === zone}>
            <button class="zbtn" onclick={() => (current = z)} aria-pressed={z === zone}>
              <span class="dot" style="background:{colorOf(z)}"></span><b>{z}</b>
              <span class="faint small">{app.draft.zones[z].length} keys{usedBy(z).length ? ` · ${usedBy(z).length} profile${usedBy(z).length > 1 ? 's' : ''}` : ''}</span>
            </button>
            {#if errorsAt(app.errors, `zones.${z}`).length}<span class="chip err" title={errorsAt(app.errors, `zones.${z}`).map((e) => e.message).join('\n')}><Icon name="alert" size={11} /></span>{/if}
            <button class="btn ghost icon sm" aria-label="Delete zone {z}" onclick={() => remove(z)}><Icon name="trash" size={14} /></button>
          </li>
        {/each}
      </ul>
    </section>
    {#if zone}
      <section class="panel detail">
        <div class="lh">
          <span class="dot big" style="background:{colorOf(zone)}"></span>
          <input class="input name" value={zone} aria-label="Zone name" onchange={(e) => rename(zone, e.currentTarget.value)} />
          <span class="grow"></span>
          <button class="btn sm" onclick={() => bulk('row')}>Fill rows</button>
          <button class="btn sm" onclick={() => bulk('invert')}>Invert</button>
          <button class="btn sm" onclick={() => bulk('clear')}>Clear</button>
        </div>
        <div class="keys">
          {#each app.draft.zones[zone] as k}<span class="chip">{k}</span>{:else}<span class="faint">No keys yet — click some on the board.</span>{/each}
        </div>
        {#each errorsAt(app.errors, `zones.${zone}`) as e}<div class="msg"><Icon name="alert" size={12} /> {e.message}</div>{/each}
        <div class="faint small">Used by: {usedBy(zone).join(', ') || 'nothing yet'}</div>
      </section>
    {/if}
  </div>
</div>

<style>
  .page { display: grid; gap: 14px; max-width: 1300px; margin: 0 auto; }
  .intro { display: flex; gap: 6px; align-items: center; }
  .intro p { margin: 0; }
  .board { padding: 6px 0 12px; }
  .cols { display: grid; grid-template-columns: 320px 1fr; gap: 16px; align-items: start; }
  @media (max-width: 860px) { .cols { grid-template-columns: 1fr; } }
  .list, .detail { padding: 12px; display: grid; gap: 10px; }
  .lh { display: flex; align-items: center; gap: 8px; flex-wrap: wrap; }
  .grow { flex: 1; }
  ul { list-style: none; margin: 0; padding: 0; display: grid; gap: 3px; }
  li { display: flex; align-items: center; gap: 4px; border-radius: 9px; padding-right: 4px; }
  li.on { background: var(--accent-soft); }
  .zbtn { flex: 1; display: grid; grid-template-columns: auto 1fr; column-gap: 8px; align-items: center; text-align: left; border: 0; background: none; padding: 7px 10px; }
  .zbtn .small { grid-column: 2; }
  .dot.big { width: 14px; height: 14px; }
  .name { font-weight: 650; width: 200px; }
  .keys { display: flex; flex-wrap: wrap; gap: 5px; }
  .small { font-size: 12px; }
  .msg { color: var(--warn); font-size: 12.5px; display: flex; gap: 6px; align-items: center; }
</style>
