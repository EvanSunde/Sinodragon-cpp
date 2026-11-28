<script>
  import Icon from '../components/Icon.svelte';
  import Info from '../components/Info.svelte';
  import ParamControl from '../components/ParamControl.svelte';
  import { app, setTheme, backend, toast, edit } from '../lib/state.svelte.js';
  import { errorsAt } from '../lib/validate.js';
  import { DEVICE_TIMING } from '../lib/device.js';
  const s = $derived(app.status);
  const T = $derived(app.status?.theme ?? {});
  const SHORTCUTS = [['Ctrl K', 'Command palette'], ['Ctrl Z', 'Undo'], ['Ctrl Shift Z', 'Redo'], ['Ctrl S', 'Save to disk'], ['1 – 8', 'Switch page'], ['L', 'Toggle live update'], ['Alt ↑ / ↓', 'Move the focused layer'], ['Space / Enter', 'Toggle a key while painting'], ['Esc', 'Close dialogs and popovers']];
</script>

<div class="page">
  <section class="panel pad">
    <h2>Keyboard</h2>
    <dl>
      <dt>Device</dt><dd>{s.device?.name} <span class="faint mono">{s.device?.vid}:{s.device?.pid}</span></dd>
      <dt>Connection</dt><dd><span class="dot" style="background:{s.device?.connected ? 'var(--ok)' : 'var(--err)'}"></span> {s.device?.connected ? 'Connected' : 'Not found'} via {s.device?.transport}</dd>
      <dt>Keys</dt><dd>{app.geo.keys.length} keys, {app.geo.cols} × {app.geo.rows} grid</dd>
      <dt>Input devices</dt><dd>{#each s.input?.devices ?? [] as d}<div>{d}</div>{/each}</dd>
    </dl>
  </section>
  <section class="panel pad">
    <div class="th"><h2>Timing</h2><span class="faint small">Saved to profiles.d/ui.settings.toml, over [device] in config.toml</span></div>
    <div class="timing">
      {#each DEVICE_TIMING as p (p.key)}
        <ParamControl {p} value={app.draft.device?.[p.key]} has={app.draft.device?.[p.key] !== undefined}
          set={(v, c) => edit((d) => { d.device = d.device || {}; d.device[p.key] = v === undefined ? p.default : v; }, { key: c ? `device.${p.key}` : null })}
          errors={errorsAt(app.errors, `device.${p.key}`)} />
      {/each}
    </div>
  </section>
  <section class="panel pad">
    <h2>Wallpaper colours</h2>
    <dl>
      <dt>Source <Info title="[theme] source" text="Colours from matugen or pywal, found automatically (or set with [theme] source in config.toml). When the wallpaper changes, layers that follow it recolour themselves with a crossfade." /></dt>
      <dd class="mono">{T.source || 'Built-in colours: no matugen or pywal file found'}</dd>
      <dt>In use</dt><dd>{T.used ? 'Yes, some layers follow the wallpaper' : 'No layer uses them yet'}</dd>
    </dl>
    <div class="leds" role="list" aria-label="LED colours from the wallpaper">
      {#each T.colors ?? [] as c (c.name)}
        <button type="button" class="led" role="listitem" title="Copy @{c.name}"
          onclick={() => { navigator.clipboard?.writeText('@' + c.name); toast(`Copied @${c.name}: use it in any colour setting`, { kind: 'ok', short: true }); }}>
          <span class="sw" style="background:{c.hex}"></span>
          <span class="mono">@{c.name}</span><span class="faint mono">{c.hex}</span>
        </button>
      {/each}
    </div>
    <p class="faint small" style="margin:0">Pastel wallpaper colours are made vivid for LEDs; the hue is kept. Use @name in any colour setting, or switch on "Follow the wallpaper" on a layer.</p>
  </section>
  <section class="panel pad">
    <h2>Desktop</h2>
    <dl>
      <dt>Compositor</dt><dd><span class="dot" style="background:{s.compositor?.connected ? 'var(--ok)' : 'var(--warn)'}"></span> {s.compositor?.name} <span class="faint mono">{s.compositor?.socket}</span></dd>
      <dt>Focused</dt><dd class="mono">{s.window?.class}</dd>
    </dl>
  </section>
  <section class="panel pad">
    <h2>Config files</h2>
    <dl>
      <dt>Main config <Info title="config.toml" text="Your hand-written config. The UI never rewrites it, so your comments and layout stay as they are." /></dt><dd class="mono">{s.config_path}</dd>
      <dt>UI profiles <Info title="profiles.d" text="Profiles saved from this UI go here, one file per profile, and are read after config.toml. A profile here overrides one of the same name in config.toml." /></dt><dd class="mono">{s.profiles_dir}</dd>
      <dt>Hot reload <Info title="config_watch_mode" text="When on, the daemon reloads by itself whenever a config file changes, including edits made in a text editor. A file that fails to parse is rejected and the running config kept." /></dt><dd>{s.watching_config ? 'On: edits to either file apply automatically' : 'Off'}</dd>
    </dl>
    <div class="row"><button class="btn sm" onclick={() => backend.command('reload').then(() => toast('Config reloaded from disk', { kind: 'ok' }))}><Icon name="reset" size={13} /> Reload from disk</button></div>
  </section>
  <section class="panel pad">
    <h2>Appearance</h2>
    <div class="seg" role="radiogroup" aria-label="Theme">
      {#each ['dark', 'light'] as t}<button role="radio" aria-checked={app.theme === t} class:on={app.theme === t} onclick={() => setTheme(t)}><Icon name={t === 'dark' ? 'moon' : 'sun'} size={14} /> {t}</button>{/each}
    </div>
    <button class="btn sm" onclick={() => (app.tour = true)}>Replay the tour</button>
  </section>
  <section class="panel pad wide">
    <h2>Keyboard shortcuts</h2>
    <div class="sc">{#each SHORTCUTS as [k, d]}<div><kbd>{k}</kbd><span>{d}</span></div>{/each}</div>
  </section>
</div>

<style>
  .page { display: grid; grid-template-columns: repeat(auto-fit, minmax(380px, 1fr)); gap: 14px; max-width: 1200px; margin: 0 auto; }
  .pad { padding: 16px; display: grid; gap: 12px; align-content: start; }
  .wide { grid-column: 1 / -1; }
  .th { display: grid; gap: 2px; }
  .leds { display: grid; grid-template-columns: repeat(auto-fill, minmax(150px, 1fr)); gap: 6px; }
  .led { display: grid; grid-template-columns: 22px 1fr; column-gap: 8px; align-items: center; text-align: left; padding: 6px 8px; border-radius: 8px; border: 1px solid var(--line); background: var(--panel-2); font-size: 12px; }
  .led .faint { grid-column: 2; }
  .led .sw { width: 22px; height: 22px; border-radius: 6px; grid-row: span 2; box-shadow: 0 0 10px -2px currentColor; }
  .small { font-size: 12px; }
  .timing { display: grid; gap: 2px; margin: 0 -12px; }
  dl { display: grid; grid-template-columns: 150px 1fr; gap: 8px 12px; margin: 0; font-size: 13.5px; }
  dt { color: var(--text-2); display: flex; align-items: center; gap: 2px; }
  dd { margin: 0; display: flex; gap: 6px; align-items: center; flex-wrap: wrap; overflow-wrap: anywhere; }
  .row { display: flex; gap: 8px; }
  .seg { display: inline-flex; background: var(--bg-2); border: 1px solid var(--line-2); border-radius: 8px; padding: 2px; gap: 2px; justify-self: start; }
  .seg button { border: 0; background: transparent; padding: 5px 14px; border-radius: 6px; color: var(--text-2); display: inline-flex; gap: 6px; align-items: center; text-transform: capitalize; }
  .seg button.on { background: var(--accent); color: #fff; }
  .btn { justify-self: start; }
  .sc { display: grid; grid-template-columns: repeat(auto-fill, minmax(260px, 1fr)); gap: 8px; }
  .sc div { display: flex; gap: 10px; align-items: center; font-size: 13px; }
  .sc kbd { min-width: 96px; text-align: center; }
</style>
