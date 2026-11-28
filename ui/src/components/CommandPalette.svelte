<script>
  import { onMount } from 'svelte';
  import Icon from './Icon.svelte';
  import { app, go, save, discard, undo, redo, setLiveMode, setTheme, setBrightness, editProfile, backend, toast } from '../lib/state.svelte.js';
  import { addLayer, newProfile, activate } from '../lib/actions.js';

  let q = $state('');
  let sel = $state(0);
  let input = $state();

  const commands = $derived.by(() => {
    const list = [
      ...[['home', 'Go to Live'], ['profiles', 'Go to Profiles'], ['editor', 'Go to Layers'], ['effects', 'Go to Effects'], ['zones', 'Go to Zones'], ['apps', 'Go to Apps'], ['tools', 'Go to Games & tools'], ['settings', 'Go to Settings']]
        .map(([v, label]) => ({ label, icon: 'chevron', group: 'Navigate', run: () => go(v) })),
      { label: 'Save to disk', hint: 'Ctrl S', icon: 'save', group: 'Config', run: save },
      { label: 'Discard unsaved changes', icon: 'trash', group: 'Config', run: discard },
      { label: 'Undo', hint: 'Ctrl Z', icon: 'undo', group: 'Config', run: undo },
      { label: 'Redo', hint: 'Ctrl Shift Z', icon: 'redo', group: 'Config', run: redo },
      { label: 'New profile', icon: 'plus', group: 'Config', run: () => newProfile() },
      { label: `Turn live update ${app.liveMode ? 'off' : 'on'}`, hint: 'L', icon: 'zap', group: 'View', run: () => setLiveMode(!app.liveMode) },
      { label: `Switch to ${app.theme === 'dark' ? 'light' : 'dark'} theme`, icon: 'moon', group: 'View', run: () => setTheme(app.theme === 'dark' ? 'light' : 'dark') },
      { label: 'Take the tour', icon: 'info', group: 'View', run: () => (app.tour = true) },
      ...[0, 25, 50, 75, 100].map((b) => ({ label: `Brightness ${b}%`, icon: 'sun', group: 'Keyboard', run: () => setBrightness(b) })),
      ...Object.keys(app.draft.profiles).flatMap((p) => [
        { label: `Show ${p}`, icon: 'play', group: 'Profiles', run: () => activate(p) },
        { label: `Edit ${p}`, icon: 'edit', group: 'Profiles', run: () => editProfile(p) },
      ]),
      ...app.effects.filter((e) => e.category !== 'game').map((e) => ({ label: `Add ${e.name} layer to ${app.editing}`, icon: 'plus', group: 'Effects', run: () => { addLayer(app.editing, e.id); go('editor'); } })),
      ...(app.status.games ?? []).map((g) => ({ label: `Start ${g}`, icon: 'gamepad', group: 'Games', run: () => backend.command(`game ${g} start`).then(() => toast(`${g} started — press Esc on the keyboard or stop it here`, { kind: 'ok' })) })),
      { label: 'Stop the running game', icon: 'stop', group: 'Games', run: () => app.status.game && backend.command(`game ${app.status.game} stop`) },
      ...['start', 'pause', 'reset', 'skip'].map((a) => ({ label: `Pomodoro ${a}`, icon: 'clock', group: 'Tools', run: () => backend.command(`pomodoro ${a}`).then(() => toast(`Pomodoro ${a}`, { kind: 'ok', short: true })) })),
    ];
    return list;
  });

  function score(label, query) {
    if (!query) return 1;
    const l = label.toLowerCase(), qq = query.toLowerCase();
    if (l.includes(qq)) return 100 - l.indexOf(qq);
    let i = 0;
    for (const ch of l) if (ch === qq[i]) i++;
    return i === qq.length ? 10 : 0;
  }
  const results = $derived(
    commands.map((c) => ({ c, s: score(c.label, q) })).filter((r) => r.s > 0).sort((a, b) => b.s - a.s).slice(0, 40).map((r) => r.c)
  );
  $effect(() => { q; sel = 0; });

  onMount(() => input?.focus());
  function close() { app.palette = false; }
  function run(c) { close(); c.run(); }
  function key(e) {
    if (e.key === 'Escape') close();
    else if (e.key === 'ArrowDown') { e.preventDefault(); sel = Math.min(results.length - 1, sel + 1); }
    else if (e.key === 'ArrowUp') { e.preventDefault(); sel = Math.max(0, sel - 1); }
    else if (e.key === 'Enter' && results[sel]) run(results[sel]);
  }
</script>

<!-- svelte-ignore a11y_click_events_have_key_events, a11y_no_static_element_interactions -->
<div class="scrim" onclick={close}>
  <div class="pal panel" role="dialog" aria-modal="true" aria-label="Command palette" onclick={(e) => e.stopPropagation()}>
    <div class="q"><Icon name="search" size={18} />
      <input bind:this={input} bind:value={q} onkeydown={key} placeholder="Type a command, profile or effect…" aria-label="Search commands"
        role="combobox" aria-expanded="true" aria-controls="pal-list" aria-activedescendant="pal-{sel}" />
      <kbd>Esc</kbd></div>
    <ul id="pal-list" role="listbox">
      {#each results as c, i}
        <li id="pal-{i}" role="option" aria-selected={i === sel}>
          <button class:on={i === sel} onclick={() => run(c)} onpointermove={() => (sel = i)}>
            <Icon name={c.icon} size={15} /><span class="l">{c.label}</span><span class="g faint">{c.group}</span>
            {#if c.hint}<kbd>{c.hint}</kbd>{/if}
          </button>
        </li>
      {:else}<li class="faint none">No matching commands</li>{/each}
    </ul>
  </div>
</div>

<style>
  .scrim { position: fixed; inset: 0; background: rgba(0,0,0,.45); z-index: 1500; display: grid; justify-items: center; align-items: start; padding-top: 12vh; backdrop-filter: blur(2px); }
  .pal { width: min(620px, calc(100vw - 24px)); box-shadow: var(--shadow); overflow: hidden; animation: pop .14s ease-out; }
  @keyframes pop { from { transform: scale(.98); opacity: 0; } }
  .q { display: flex; align-items: center; gap: 10px; padding: 12px 14px; border-bottom: 1px solid var(--line); color: var(--text-3); }
  .q input { flex: 1; border: 0; background: transparent; outline: none; font-size: 16px; color: var(--text); }
  ul { list-style: none; margin: 0; padding: 6px; max-height: 50vh; overflow: auto; }
  li button { width: 100%; display: flex; align-items: center; gap: 10px; padding: 8px 10px; border: 0; background: transparent; border-radius: 8px; text-align: left; color: var(--text-2); }
  li button.on { background: var(--accent-soft); color: var(--text); }
  .l { flex: 1; }
  .g { font-size: 12px; }
  .none { padding: 14px; }
</style>
