<script>
  import { onMount } from 'svelte';
  import Icon from './components/Icon.svelte';
  import Info from './components/Info.svelte';
  import Toasts from './components/Toasts.svelte';
  import CommandPalette from './components/CommandPalette.svelte';
  import Tour from './components/Tour.svelte';
  import Offline from './components/Offline.svelte';
  import Home from './views/Home.svelte';
  import Profiles from './views/Profiles.svelte';
  import Editor from './views/Editor.svelte';
  import Effects from './views/Effects.svelte';
  import Zones from './views/Zones.svelte';
  import Apps from './views/Apps.svelte';
  import Tools from './views/Tools.svelte';
  import Settings from './views/Settings.svelte';
  import {
    app, boot, go, undo, redo, canUndo, canRedo, save, discard, dirty, unapplied, hasErrors,
    setLiveMode, applyNow, revert, setBrightness, setTheme, backend, allIssues, resumeAuto,
  } from './lib/state.svelte.js';

  const NAV = [
    { id: 'home', label: 'Live', icon: 'home' },
    { id: 'profiles', label: 'Profiles', icon: 'grid' },
    { id: 'editor', label: 'Layers', icon: 'layers' },
    { id: 'effects', label: 'Effects', icon: 'sparkles' },
    { id: 'zones', label: 'Zones', icon: 'brush' },
    { id: 'apps', label: 'Apps', icon: 'app' },
    { id: 'tools', label: 'Games & tools', icon: 'gamepad' },
    { id: 'settings', label: 'Settings', icon: 'settings' },
  ];

  let showProblems = $state(false);
  let navOpen = $state(false);

  onMount(() => {
    let theme = 'dark';
    try { theme = localStorage.getItem('sino.theme') || (matchMedia('(prefers-color-scheme: light)').matches ? 'light' : 'dark'); } catch {}
    setTheme(theme);
    try { if (localStorage.getItem('sino.live') === '0') app.liveMode = false; } catch {}
    boot().then(() => {
      try { if (!localStorage.getItem('sino.toured')) app.tour = true; } catch {}
    });
    const beforeUnload = (e) => { if (dirty()) { e.preventDefault(); e.returnValue = ''; } };
    window.addEventListener('beforeunload', beforeUnload);
    return () => window.removeEventListener('beforeunload', beforeUnload);
  });

  function onKey(e) {
    const mod = e.ctrlKey || e.metaKey;
    const inField = e.target.closest?.('input, textarea, select, [contenteditable]');
    if (mod && e.key.toLowerCase() === 'k') { e.preventDefault(); app.palette = !app.palette; return; }
    if (mod && e.key.toLowerCase() === 's') { e.preventDefault(); save(); return; }
    if (mod && e.key.toLowerCase() === 'z' && !inField) { e.preventDefault(); e.shiftKey ? redo() : undo(); return; }
    if (mod && e.key.toLowerCase() === 'y' && !inField) { e.preventDefault(); redo(); return; }
    if (inField || mod || e.altKey) return;
    if (e.key === '?') { app.palette = true; return; }
    const n = Number(e.key);
    if (n >= 1 && n <= NAV.length) go(NAV[n - 1].id);
    if (e.key === 'l') setLiveMode(!app.liveMode);
  }

  const issues = $derived(allIssues());
  const problemCount = $derived(issues.filter((e) => e.level !== 'warn').length);
  const warnCount = $derived(issues.filter((e) => e.level === 'warn').length);
  const isDirty = $derived(app.ready && dirty());
  const isUnapplied = $derived(app.ready && !app.liveMode && unapplied());
  const s = $derived(app.status);
  const title = $derived(NAV.find((n) => n.id === app.view)?.label ?? '');
</script>

<svelte:window onkeydown={onKey} onpointerdown={(e) => { if (showProblems && !e.target.closest('.check-wrap')) showProblems = false; }} />

{#if app.offline}
  <Offline />
{:else if !app.ready}
  <div class="loading"><div class="spinner"></div><span class="muted">Connecting to the daemon…</span></div>
{:else}
  <div class="shell" class:nav-open={navOpen}>
    <nav class="side" aria-label="Main">
      <div class="brand">
        <div class="logo" aria-hidden="true"><span></span><span></span><span></span></div>
        <div><b>Sinodragon</b><div class="faint" style="font-size:11.5px">{s.device?.name ?? 'Keyboard'} lighting</div></div>
      </div>
      <ul>
        {#each NAV as item, i}
          <li>
            <button class="nav" class:on={app.view === item.id} aria-current={app.view === item.id ? 'page' : undefined}
              onclick={() => { go(item.id); navOpen = false; }} data-tour={item.id}>
              <Icon name={item.icon} size={18} />
              <span>{item.label}</span>
              <kbd class="k">{i + 1}</kbd>
            </button>
          </li>
        {/each}
      </ul>
      <div class="side-foot">
        <button class="btn ghost sm" onclick={() => (app.palette = true)}><Icon name="command" size={14} /> Commands <kbd>Ctrl K</kbd></button>
        <button class="btn ghost sm" onclick={() => (app.tour = true)}><Icon name="info" size={14} /> Take the tour</button>
      </div>
    </nav>

    <div class="main">
      <header class="top">
        <button class="btn ghost icon hamb" aria-label="Menu" onclick={() => (navOpen = !navOpen)}><Icon name="more" /></button>
        <h1>{title}</h1>

        <div class="check-wrap">
          <button class="chip check" class:ok={!problemCount} class:err={problemCount > 0} data-tour="check"
            onclick={() => (showProblems = !showProblems)} aria-expanded={showProblems}>
            <Icon name={problemCount ? 'alert' : 'check'} size={12} />
            {problemCount ? `${problemCount} problem${problemCount > 1 ? 's' : ''}` : app.serverChecking ? 'Checking…' : 'Config valid'}
            {#if warnCount}<span class="faint">· {warnCount} note{warnCount > 1 ? 's' : ''}</span>{/if}
          </button>
          {#if showProblems}
            <div class="problems panel" role="dialog" aria-label="Live check results">
              <div class="ph"><b>Live check</b><span class="faint">Checked on every edit. Nothing invalid can be saved.</span></div>
              {#each [...issues].sort((a, b) => (a.level === 'warn') - (b.level === 'warn')) as e}
                <div class="prob" class:warn={e.level === 'warn'}>
                  <Icon name="alert" size={13} />
                  <div><div class="mono faint">{e.path}{e.line ? ` · line ${e.line}` : ''}</div>{e.message}</div>
                </div>
              {:else}
                <div class="faint" style="padding:10px">No problems. Everything on screen would load.</div>
              {/each}
            </div>
          {/if}
        </div>

        <span class="grow"></span>

        <div class="live" data-tour="live">
          <button class="switch" role="switch" aria-checked={app.liveMode} aria-label="Live update" onclick={() => setLiveMode(!app.liveMode)}><span class="knob"></span></button>
          <span class="live-label">{app.liveMode ? 'Live' : 'Preview only'}</span>
          <Info title="Live update" text="On: every slider drag or colour change is sent to the keyboard instantly. Off: changes only show on the on-screen board, and Apply or Revert pushes or discards them. Either way nothing touches your config files until you Save." />
          {#if isUnapplied}
            <button class="btn sm primary" onclick={applyNow}><Icon name="zap" size={13} /> Apply</button>
            <button class="btn sm" onclick={revert}>Revert</button>
          {/if}
        </div>

        <div class="sep"></div>
        <button class="btn ghost icon" aria-label="Undo (Ctrl+Z)" title="Undo (Ctrl+Z)" disabled={!canUndo()} onclick={undo}><Icon name="undo" /></button>
        <button class="btn ghost icon" aria-label="Redo (Ctrl+Shift+Z)" title="Redo (Ctrl+Shift+Z)" disabled={!canRedo()} onclick={redo}><Icon name="redo" /></button>
        <div class="sep"></div>

        <div class="savebox" data-tour="save">
          {#if isDirty}
            <span class="unsaved" title="You have changes that are not on disk yet"><span class="dot" style="background:var(--warn)"></span>Unsaved</span>
            <button class="btn sm ghost" onclick={discard}>Discard</button>
          {:else}
            <span class="faint saved"><Icon name="check" size={13} /> Saved</span>
          {/if}
          <button class="btn sm primary" disabled={!isDirty || hasErrors() || app.saving} onclick={save} title="Save to disk (Ctrl+S)">
            <Icon name="save" size={14} /> {app.saving ? 'Saving…' : 'Save'}
          </button>
        </div>

        <div class="sep"></div>
        <div class="bright" data-tour="brightness" title="Master brightness">
          <Icon name="sun" size={16} />
          <input type="range" min="0" max="100" value={app.brightness} aria-label="Brightness" style="--fill:{app.brightness}%"
            oninput={(e) => setBrightness(+e.currentTarget.value)} />
          <span class="mono faint bval">{app.brightness}%</span>
        </div>
        <button class="btn ghost icon" aria-label="Switch to {app.theme === 'dark' ? 'light' : 'dark'} theme" onclick={() => setTheme(app.theme === 'dark' ? 'light' : 'dark')}>
          <Icon name={app.theme === 'dark' ? 'sun' : 'moon'} />
        </button>
      </header>

      {#if app.connection !== 'ok'}
        <div class="banner" role="status">
          <Icon name="alert" size={15} />
          {app.connection === 'restarting' ? 'The daemon is restarting to reopen the keyboard. Your unsaved edits are safe here.' : 'Lost the connection to the daemon. Reconnecting… your unsaved edits are safe here.'}
        </div>
      {/if}
      {#if s.live_profile && app.view !== 'editor'}
        <div class="banner live" role="status">
          <span class="dot" style="background:var(--ok)"></span>
          The keyboard is showing your edit of <b>{s.live_profile}</b>, whatever window is focused.
          <button class="btn sm" onclick={resumeAuto}>Resume automatic switching</button>
        </div>
      {/if}
      <main class="content" id="content">
        {#if app.view === 'home'}<Home />
        {:else if app.view === 'profiles'}<Profiles />
        {:else if app.view === 'editor'}<Editor />
        {:else if app.view === 'effects'}<Effects />
        {:else if app.view === 'zones'}<Zones />
        {:else if app.view === 'apps'}<Apps />
        {:else if app.view === 'tools'}<Tools />
        {:else if app.view === 'settings'}<Settings />{/if}
      </main>

      <footer class="status" aria-label="Status">
        <span class="st"><span class="dot" style="background:{s.device?.connected ? 'var(--ok)' : 'var(--err)'}"></span>
          <Icon name="keyboard" size={14} /> {s.device?.name} {s.device?.connected ? 'connected' : 'not found'}
          <span class="faint">· {s.device?.transport}</span></span>
        <span class="st"><span class="dot" style="background:{s.compositor?.connected ? 'var(--ok)' : 'var(--warn)'}"></span>
          <Icon name="monitor" size={14} /> {s.compositor?.name ?? 'no compositor'}</span>
        <span class="st" title={s.input?.devices?.join('\n')}><span class="dot" style="background:{s.input?.devices?.length ? 'var(--ok)' : 'var(--warn)'}"></span>
          {s.input?.devices?.length ?? 0} input devices</span>
        <span class="st"><span class="dot" style="background:{s.chroma?.listening ? 'var(--ok)' : 'var(--text-3)'}"></span>Chroma {s.chroma?.listening ? `:${s.chroma.port}` : 'off'}</span>
        <span class="grow"></span>
        <span class="st focus"><Icon name="app" size={14} /> <span class="mono">{s.window?.class || 'no window'}</span>
          <Icon name="chevron" size={12} /> <b>{s.game || s.live_profile || s.profile}</b>
          {#if s.live_profile}<span class="faint">(your edit)</span>{/if}</span>
        {#if backend.mock}<span class="chip warn">Mockup · fake data</span>{/if}
      </footer>
    </div>
  </div>
{/if}

<Toasts />
{#if app.palette}<CommandPalette />{/if}
{#if app.tour}<Tour />{/if}

<style>
  .loading { height: 100%; display: grid; place-content: center; justify-items: center; gap: 14px; }
  .spinner { width: 28px; height: 28px; border-radius: 50%; border: 3px solid var(--panel-3); border-top-color: var(--accent); animation: spin 0.8s linear infinite; }
  @keyframes spin { to { transform: rotate(360deg); } }
  .shell { display: grid; grid-template-columns: 228px 1fr; height: 100%; }
  .side {
    background: var(--bg-2); border-right: 1px solid var(--line); display: flex; flex-direction: column; padding: 14px 10px; gap: 10px; min-height: 0;
  }
  .brand { display: flex; gap: 10px; align-items: center; padding: 4px 8px 14px; }
  .logo { width: 34px; height: 34px; border-radius: 10px; background: #0b0d12; display: grid; grid-template-columns: repeat(3, 1fr); gap: 3px; padding: 8px 6px; box-shadow: 0 0 18px -4px var(--accent); }
  .logo span { border-radius: 2px; background: var(--accent); animation: hue 6s linear infinite; }
  .logo span:nth-child(2) { animation-delay: -2s; } .logo span:nth-child(3) { animation-delay: -4s; }
  @keyframes hue { 0% { background: #8b6cff; } 33% { background: #00d8ff; } 66% { background: #ff4fd8; } 100% { background: #8b6cff; } }
  .side ul { list-style: none; margin: 0; padding: 0; display: grid; gap: 2px; }
  .nav {
    width: 100%; display: flex; align-items: center; gap: 10px; padding: 8px 10px; border-radius: 9px; border: 0;
    background: transparent; color: var(--text-2); font-weight: 520; text-align: left;
  }
  .nav:hover { background: var(--panel); color: var(--text); }
  .nav.on { background: var(--accent-soft); color: var(--accent-text); }
  .nav span { flex: 1; }
  .nav .k { opacity: 0; transition: opacity .15s; }
  .nav:hover .k { opacity: 1; }
  .side-foot { margin-top: auto; display: grid; gap: 2px; }
  .side-foot .btn { justify-content: flex-start; width: 100%; }
  .side-foot kbd { margin-left: auto; }
  .main { display: flex; flex-direction: column; min-width: 0; min-height: 0; }
  .top {
    display: flex; align-items: center; gap: 8px; padding: 10px 18px; border-bottom: 1px solid var(--line);
    background: color-mix(in srgb, var(--bg) 85%, transparent); backdrop-filter: blur(10px); flex-wrap: wrap; position: relative; z-index: 30;
  }
  .top h1 { margin-right: 6px; }
  .grow { flex: 1; }
  .sep { width: 1px; height: 22px; background: var(--line-2); margin: 0 4px; }
  .check { border: 0; cursor: pointer; }
  .check-wrap { position: relative; }
  .problems { position: absolute; top: calc(100% + 8px); left: 0; width: 420px; max-height: 380px; overflow: auto; z-index: 40; padding: 6px; box-shadow: var(--shadow); }
  .ph { display: grid; padding: 8px 10px; gap: 2px; border-bottom: 1px solid var(--line); margin-bottom: 4px; font-size: 13px; }
  .prob { display: flex; gap: 8px; padding: 8px 10px; color: var(--err); font-size: 13px; }
  .prob.warn { color: var(--warn); }
  .prob > div { color: var(--text); }
  .live { display: flex; align-items: center; gap: 8px; }
  .live-label { font-weight: 600; font-size: 13px; min-width: 84px; }
  .switch { width: 38px; height: 22px; border-radius: 22px; border: 1px solid var(--line-2); background: var(--panel-3); position: relative; padding: 0; }
  .switch .knob { position: absolute; top: 2px; left: 2px; width: 16px; height: 16px; border-radius: 50%; background: #fff; transition: left .15s; }
  .switch[aria-checked='true'] { background: linear-gradient(90deg, var(--accent), var(--accent-2)); border-color: transparent; }
  .switch[aria-checked='true'] .knob { left: 18px; }
  .savebox { display: flex; align-items: center; gap: 6px; }
  .unsaved { display: inline-flex; align-items: center; gap: 6px; font-size: 13px; color: var(--warn); font-weight: 550; }
  .saved { display: inline-flex; align-items: center; gap: 4px; font-size: 13px; }
  .bright { display: flex; align-items: center; gap: 8px; width: 170px; color: var(--text-2); }
  .bval { width: 34px; text-align: right; font-size: 12px; }
  .banner { display: flex; align-items: center; gap: 8px; padding: 7px 18px; background: var(--warn-soft); color: var(--warn); font-size: 13px; border-bottom: 1px solid var(--line); flex-wrap: wrap; }
  .banner.live { background: var(--ok-soft); color: var(--text); }
  .content { flex: 1; overflow: auto; min-height: 0; padding: 20px 24px 40px; }
  .status {
    display: flex; gap: 16px; align-items: center; padding: 6px 18px; border-top: 1px solid var(--line);
    background: var(--bg-2); font-size: 12px; color: var(--text-2); flex-wrap: wrap;
  }
  .st { display: inline-flex; align-items: center; gap: 6px; white-space: nowrap; }
  .focus b { color: var(--text); }
  .hamb { display: none; }
  @media (max-width: 1100px) { .bright { width: 120px; } .live-label { display: none; } }
  @media (max-width: 860px) {
    .shell { grid-template-columns: 1fr; }
    .side { position: fixed; inset: 0 auto 0 0; width: 240px; z-index: 50; transform: translateX(-100%); transition: transform .2s; box-shadow: var(--shadow); }
    .nav-open .side { transform: none; }
    .hamb { display: inline-flex; }
    .content { padding: 14px; }
    .status .st:nth-child(n+3):not(.focus) { display: none; }
  }
</style>
