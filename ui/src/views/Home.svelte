<script>
  import Icon from '../components/Icon.svelte';
  import Info from '../components/Info.svelte';
  import Keyboard from '../components/Keyboard.svelte';
  import MiniBoard from '../components/MiniBoard.svelte';
  import { app, editProfile, edit, toast, go } from '../lib/state.svelte.js';
  import { clock } from '../lib/clock.svelte.js';
  import { renderLayers } from '../lib/sim.js';
  import { activate } from '../lib/actions.js';

  const active = $derived(app.status.profile);
  const layers = $derived(app.draft.profiles[active]?.layers ?? []);
  const frame = $derived(renderLayers(layers, app.geo, app.draft.zones, clock.t));
  const win = $derived(app.status.window ?? {});
  const why = $derived.by(() => {
    const rule = app.draft.title_rules.find((r) => r.profile && (win.title || '').toLowerCase().includes(r.contains.toLowerCase()) && (!r.class || r.class === win.class));
    if (rule) return `title rule “${rule.contains}”`;
    if (app.draft.mappings[win.class]?.profile) return `${win.class} is mapped to it`;
    return 'it is the default profile';
  });
  const favs = $derived(app.favorites.filter((f) => app.draft.profiles[f]));
  const mapped = $derived(app.draft.mappings[win.class]?.profile ?? '');

  function mapFocused(profile) {
    edit((d) => {
      if (!profile) { if (d.mappings[win.class]) delete d.mappings[win.class].profile; return; }
      d.mappings[win.class] = { ...(d.mappings[win.class] || {}), profile };
    });
    toast(profile ? `${win.class} now uses ${profile}` : `${win.class} uses the default profile`, { kind: 'ok' });
  }
  const ago = (s) => { const d = Date.now() / 1000 - s; return d < 60 ? 'just now' : d < 3600 ? `${Math.round(d / 60)} min ago` : `${Math.round(d / 3600)} h ago`; };
</script>

<div class="home">
  <section class="hero">
    <div class="hero-head">
      <div>
        <h3>Now on your keyboard</h3>
        <div class="now"><span class="live-dot"></span><b>{active}</b>
          <span class="muted">— because {why}</span></div>
      </div>
      <div class="acts">
        <button class="btn" onclick={() => editProfile(active)}><Icon name="layers" /> Edit layers</button>
      </div>
    </div>
    <Keyboard colors={frame.colors} owner={frame.owner} {layers} brightness={app.brightness} label="Live view of the keyboard" />
  </section>

  <div class="cols">
    <section class="panel card">
      <div class="ch"><h2>Focused window</h2>
        <Info title="Focused window" text="The window your compositor reports as focused right now. Pick a profile here and the keyboard switches to it whenever this app has focus." /></div>
      <div class="win">
        <div class="appicon">{(win.class || '?').slice(0, 1).toUpperCase()}</div>
        <div class="wmeta"><div class="mono">{win.class}</div><div class="faint ellip">{win.title}</div></div>
      </div>
      <label class="row">
        <span class="muted">Profile for this app</span>
        <select class="input" value={mapped} onchange={(e) => mapFocused(e.currentTarget.value)}>
          <option value="">Default ({app.draft.default_profile})</option>
          {#each Object.keys(app.draft.profiles) as p}<option value={p}>{p}</option>{/each}
        </select>
      </label>
      <button class="btn ghost sm" onclick={() => go('apps')}>All apps & title rules <Icon name="chevron" size={13} /></button>
    </section>

    <section class="panel card">
      <div class="ch"><h2>Favourites</h2><span class="faint">Click to show now</span></div>
      <div class="favs">
        {#each favs as f}
          <button class="fav" class:on={f === active} onclick={() => activate(f)} title="Show {f} on the keyboard">
            <MiniBoard layers={app.draft.profiles[f].layers} /><span>{f}</span>
          </button>
        {:else}
          <div class="faint">Star profiles in the gallery to pin them here.</div>
        {/each}
      </div>
    </section>

    <section class="panel card">
      <div class="ch"><h2>Recently used apps</h2></div>
      <ul class="recent">
        {#each app.recent.slice(0, 6) as r}
          <li>
            <span class="appicon sm">{r.class.slice(0, 1).toUpperCase()}</span>
            <span class="mono ellip">{r.class}</span>
            <span class="faint small">{ago(r.last)}</span>
            <span class="chip" class:accent={!!app.draft.mappings[r.class]?.profile}>{app.draft.mappings[r.class]?.profile ?? 'default'}</span>
          </li>
        {/each}
      </ul>
    </section>
  </div>
</div>

<style>
  .home { display: grid; gap: 22px; max-width: 1280px; margin: 0 auto; }
  .hero { display: grid; gap: 18px; padding: 8px 0 26px; }
  .hero-head { display: flex; align-items: flex-end; justify-content: space-between; gap: 12px; flex-wrap: wrap; }
  .now { font-size: 22px; display: flex; align-items: center; gap: 10px; margin-top: 4px; flex-wrap: wrap; }
  .now .muted { font-size: 14px; }
  .live-dot { width: 10px; height: 10px; border-radius: 50%; background: var(--ok); box-shadow: 0 0 0 0 var(--ok); animation: pulse 2s infinite; }
  @keyframes pulse { 0% { box-shadow: 0 0 0 0 color-mix(in srgb, var(--ok) 60%, transparent); } 70% { box-shadow: 0 0 0 10px transparent; } 100% { box-shadow: 0 0 0 0 transparent; } }
  .acts { display: flex; gap: 8px; }
  .cols { display: grid; grid-template-columns: repeat(auto-fit, minmax(300px, 1fr)); gap: 16px; }
  .card { padding: 16px; display: grid; gap: 12px; align-content: start; }
  .ch { display: flex; align-items: center; gap: 6px; justify-content: space-between; }
  .ch h2 { margin-right: auto; }
  .win { display: flex; gap: 12px; align-items: center; }
  .appicon { width: 40px; height: 40px; border-radius: 10px; display: grid; place-items: center; font-weight: 700; background: linear-gradient(135deg, var(--accent), var(--accent-2)); color: #fff; flex: none; }
  .appicon.sm { width: 24px; height: 24px; border-radius: 6px; font-size: 12px; }
  .wmeta { min-width: 0; }
  .ellip { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .row { display: grid; gap: 4px; font-size: 13px; }
  .favs { display: grid; grid-template-columns: repeat(2, 1fr); gap: 8px; }
  .fav { display: grid; gap: 4px; padding: 6px; border-radius: 10px; border: 1px solid var(--line); background: var(--panel-2); font-size: 12.5px; text-align: left; }
  .fav:hover { border-color: var(--line-2); }
  .fav.on { border-color: var(--accent); box-shadow: 0 0 0 1px var(--accent); }
  .recent { list-style: none; margin: 0; padding: 0; display: grid; gap: 8px; }
  .recent li { display: grid; grid-template-columns: auto 1fr auto auto; gap: 8px; align-items: center; font-size: 13px; }
  .small { font-size: 12px; }
</style>
