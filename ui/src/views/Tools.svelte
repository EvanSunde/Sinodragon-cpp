<script>
  import Icon from '../components/Icon.svelte';
  import Info from '../components/Info.svelte';
  import MiniBoard from '../components/MiniBoard.svelte';
  import { app, backend, toast, edit } from '../lib/state.svelte.js';
  import { defaultsFor } from '../lib/actions.js';

  // Games the daemon can start are those some profile declares as a layer.
  const available = $derived(new Set(app.status.games ?? []));
  const games = $derived(app.effects.filter((e) => e.category === 'game'));
  const running = $derived(app.status.game || '');
  async function game(id, action) {
    try {
      const reply = await backend.command(action === 'stop' ? `game ${id} stop` : `game ${id} start`);
      toast(action === 'stop' ? 'Game stopped. Back to your profile.' : reply, { kind: 'ok' });
    } catch (err) {
      toast(err.message, { kind: 'err' });
    }
  }
  function declare(id) {
    const name = `${id}_game`;
    edit((d) => { d.profiles[name] = { layers: [{ type: id, params: defaultsFor(id), zones: [], keys: [], blend: 'normal', opacity: 1, enabled: true }] }; });
    toast(`Added a ${name} profile. Save to make the game playable.`, { kind: 'ok' });
  }

  const P = $derived(app.status.pomodoro);
  async function pomo(action) {
    const reply = await backend.command(`pomodoro ${action}`).catch((e) => e.message);
    toast(reply, { kind: 'info', short: true });
  }
  const mmss = (s) => { s = Math.max(0, Math.round(s)); return `${String(Math.floor(s / 60)).padStart(2, '0')}:${String(s % 60).padStart(2, '0')}`; };
  const C = $derived(app.status.chroma ?? {});

  let signal = $state('build');
  let metric = $state('custom');
  let metricValue = $state(0.5);
  const STATES = [['busy', '#ffaa00'], ['ok', '#00ff40'], ['warn', '#ffd000'], ['fail', '#ff0000'], ['off', '#333']];
  const hasStatusLayer = $derived(Object.values(app.draft.profiles).some((p) => p.layers.some((l) => l.type === 'status_light')));
</script>

<div class="page">
  <section>
    <div class="sh"><h2>Games</h2><Info title="Games" text="A running game takes the whole keyboard over and reads your keypresses. Stopping it hands the keyboard back to whatever profile was showing. Every game needs the keycodes file, which you already have." /></div>
    <div class="games">
      {#each games as g}
        <article class="panel game" class:running={running === g.id}>
          <MiniBoard layers={[{ type: g.id, params: defaultsFor(g.id) }]} />
          <div class="gm"><b>{g.name}</b>{#if running === g.id}<span class="chip ok">running</span>{/if}</div>
          <p class="faint small">{g.description}</p>
          {#if running === g.id}
            <button class="btn sm danger" onclick={() => game(g.id, 'stop')}><Icon name="stop" size={13} /> Stop</button>
          {:else if available.has(g.id)}
            <button class="btn sm primary" onclick={() => game(g.id, 'start')} disabled={!!running}><Icon name="play" size={13} /> Play on keyboard</button>
          {:else}
            <button class="btn sm" onclick={() => declare(g.id)} title="Games become playable once a profile has them as a layer"><Icon name="plus" size={13} /> Add to config</button>
          {/if}
        </article>
      {/each}
    </div>
  </section>

  <div class="tools">
    <section class="panel pad">
      <div class="sh"><h2>Pomodoro</h2><Info title="Pomodoro" text="Shows in any profile with a pomodoro layer: a run of keys burns down as the phase runs out, red for work, blue for a short break, green for the long one." /></div>
      {#if P}
      <div class="pomo">
        <div class="ring" style="--p:{(P.remaining / Math.max(1, P.length)) * 100}%;--c:{P.phase === 'work' ? '#ff3020' : P.phase === 'short break' ? '#2080ff' : '#20ff60'}"><span class="mono">{mmss(P.remaining)}</span></div>
        <div><div class="big">{P.phase}</div><div class="faint small">Round {P.round} of {P.rounds} · {P.running ? 'running' : 'paused'}</div></div>
      </div>
      <div class="row">
        {#if P.running}<button class="btn" onclick={() => pomo('pause')}><Icon name="pause" /> Pause</button>
        {:else}<button class="btn primary" onclick={() => pomo('start')}><Icon name="play" /> Start</button>{/if}
        <button class="btn" onclick={() => pomo('skip')}><Icon name="skip" /> Skip</button>
        <button class="btn ghost" onclick={() => pomo('reset')}><Icon name="reset" /> Reset</button>
      </div>
      <p class="faint small" style="margin:0">Shows on the keyboard in profiles with a pomodoro layer.</p>
      {:else}
      <p class="warnbox small">No profile has a pomodoro layer yet. Add one in Layers (try the focus profile) to get a timer on the keyboard.</p>
      {/if}
    </section>

    <section class="panel pad">
      <div class="sh"><h2>Status lights</h2><Info title="Status lights" text="Test what a status_light layer shows for each state. Scripts set the same states with `sinoctl state <signal> <state>`, e.g. from a CI job or git hook." /></div>
      {#if !hasStatusLayer}<p class="warnbox small">No profile has a status light layer yet, so this only shows once you add one.</p>{/if}
      <label class="lab">Signal<input class="input" bind:value={signal} /></label>
      <div class="row">
        {#each STATES as [s, c]}<button class="btn sm" onclick={() => backend.command(`state ${signal} ${s}`).then(() => toast(`${signal} → ${s}`, { kind: 'ok', short: true }))}><span class="dot" style="background:{c}"></span>{s}</button>{/each}
      </div>
      <code class="mono faint small">sinoctl state {signal} busy</code>
    </section>

    <section class="panel pad">
      <div class="sh"><h2>Metrics</h2><Info title="Metrics" text="Feed any number from 0 to 1 to system_meter layers whose metric has this name. cpu, memory, load and battery are read automatically." /></div>
      <label class="lab">Metric name<input class="input" bind:value={metric} /></label>
      <div class="row"><input type="range" min="0" max="1" step="0.01" bind:value={metricValue} style="--fill:{metricValue * 100}%" aria-label="Metric value"
        onchange={() => backend.command(`metric ${metric} ${metricValue}`)} /><span class="mono">{metricValue.toFixed(2)}</span></div>
      <code class="mono faint small">sinoctl metric {metric} {metricValue.toFixed(2)}</code>
    </section>

    <section class="panel pad">
      <div class="sh"><h2>Chroma games</h2><Info title="Chroma" text="Games with Razer Chroma support (through Proton or Wine) can light the keyboard directly. Auto takes the keyboard over while a game sends lighting; layer only shows it where a profile has a chroma layer; off ignores it." /></div>
      <div class="row"><span class="dot" style="background:{C.listening ? 'var(--ok)' : 'var(--text-3)'}"></span>
        {C.listening ? `Listening on 127.0.0.1:${C.port}` : C.error ? `Not listening: ${C.error}` : 'Not listening (disabled in [chroma])'}</div>
      <div class="seg" role="radiogroup" aria-label="Chroma mode">
        {#each ['auto', 'layer', 'off'] as m}<button role="radio" aria-checked={C.mode === m} class:on={C.mode === m} onclick={() => backend.command(`chroma ${m}`).then((r) => toast(r.split('\n')[0], { kind: 'info', short: true }))}>{m}</button>{/each}
      </div>
      {#if C.app && C.last_frame_ago !== undefined && C.last_frame_ago < 15}
        <div class="row small"><Icon name="gamepad" size={14} /> <b>{C.app}</b> <span class="faint">{C.showing ? 'is lighting the keyboard' : 'is sending lighting'}</span></div>
      {:else}<div class="faint small">No Chroma app is sending lighting right now.</div>{/if}
    </section>
  </div>
</div>

<style>
  .page { display: grid; gap: 22px; max-width: 1300px; margin: 0 auto; }
  .sh { display: flex; align-items: center; gap: 4px; margin-bottom: 10px; }
  .games { display: grid; grid-template-columns: repeat(auto-fill, minmax(210px, 1fr)); gap: 12px; }
  .game { padding: 8px; display: grid; gap: 6px; align-content: start; }
  .game.running { border-color: var(--ok); box-shadow: 0 0 0 1px var(--ok); }
  .gm { display: flex; gap: 6px; align-items: center; padding: 0 4px; }
  .game p { margin: 0 4px; }
  .game .btn { margin: 0 4px 4px; justify-self: start; }
  .tools { display: grid; grid-template-columns: repeat(auto-fit, minmax(280px, 1fr)); gap: 14px; }
  .pad { padding: 14px; display: grid; gap: 10px; align-content: start; }
  .pad .sh { margin: 0; }
  .row { display: flex; gap: 8px; align-items: center; flex-wrap: wrap; }
  .small { font-size: 12.5px; }
  .pomo { display: flex; gap: 16px; align-items: center; }
  .ring { width: 92px; height: 92px; border-radius: 50%; display: grid; place-items: center; background: conic-gradient(var(--c) var(--p), var(--panel-3) 0); position: relative; }
  .ring::before { content: ''; position: absolute; inset: 7px; border-radius: 50%; background: var(--panel); }
  .ring span { position: relative; font-size: 17px; font-weight: 600; }
  .big { font-size: 18px; font-weight: 650; text-transform: capitalize; }
  .lab { display: grid; gap: 4px; font-size: 12px; color: var(--text-2); }
  .seg { display: inline-flex; background: var(--bg-2); border: 1px solid var(--line-2); border-radius: 8px; padding: 2px; gap: 2px; justify-self: start; }
  .seg button { border: 0; background: transparent; padding: 4px 14px; border-radius: 6px; color: var(--text-2); }
  .seg button.on { background: var(--accent); color: #fff; }
  .warnbox { margin: 0; padding: 8px 10px; border-radius: 8px; background: var(--warn-soft); color: var(--warn); }
  code { display: block; }
</style>
