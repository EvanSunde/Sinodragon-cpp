<script>
  import Icon from '../components/Icon.svelte';
  import Info from '../components/Info.svelte';
  import Keyboard from '../components/Keyboard.svelte';
  import { app, edit, toast } from '../lib/state.svelte.js';
  import { errorsAt } from '../lib/validate.js';
  import { hexToRgb } from '../lib/sim.js';

  let tab = $state('recent');
  const TABS = [['recent', 'Recently used'], ['rules', 'Title rules'], ['shortcuts', 'Shortcut overlays'], ['all', 'All mappings']];
  const profiles = $derived(Object.keys(app.draft.profiles));
  const sets = $derived(Object.keys(app.draft.shortcuts));
  const win = $derived(app.status.window ?? {});
  const ago = (s) => { const d = Date.now() / 1000 - s; return d < 60 ? 'just now' : d < 3600 ? `${Math.round(d / 60)} min ago` : d < 86400 ? `${Math.round(d / 3600)} h ago` : `${Math.round(d / 86400)} d ago`; };

  function setMapping(cls, field, value) {
    edit((d) => {
      const m = { ...(d.mappings[cls] || {}) };
      if (value) m[field] = value; else delete m[field];
      if (!m.profile && !m.shortcut) delete d.mappings[cls]; else d.mappings[cls] = m;
    });
    toast(value ? `${cls} → ${value}` : `${cls} back to default`, { kind: 'ok', short: true });
  }

  // --- Title rules ---
  let testTitle = $state('');
  let testClass = $state('');
  let useFocused = $state(true);
  $effect(() => { if (useFocused) { testTitle = win.title ?? ''; testClass = win.class ?? ''; } });
  const matchIndex = $derived(app.draft.title_rules.findIndex((r) => r.contains && testTitle.toLowerCase().includes(r.contains.toLowerCase()) && (!r.class || r.class === testClass)));
  const resolved = $derived.by(() => {
    const r = app.draft.title_rules[matchIndex];
    if (r?.profile) return { profile: r.profile, why: `rule ${matchIndex + 1} (“${r.contains}”)` };
    if (app.draft.mappings[testClass]?.profile) return { profile: app.draft.mappings[testClass].profile, why: `the ${testClass} mapping` };
    return { profile: app.draft.default_profile, why: 'the default profile' };
  });
  function addRule() {
    edit((d) => d.title_rules.push({ contains: win.title?.split(' — ')[0] ?? '', class: win.class ?? '', profile: '', shortcut: '' }));
  }
  function setRule(i, field, value, coalesce = false) { edit((d) => { d.title_rules[i][field] = value; }, { key: coalesce ? `rule.${i}.${field}` : null }); }
  function moveRule(i, to) { if (to < 0 || to >= app.draft.title_rules.length) return; edit((d) => { const [r] = d.title_rules.splice(i, 1); d.title_rules.splice(to, 0, r); }); }
  function removeRule(i) { const r = app.draft.title_rules[i]; edit((d) => d.title_rules.splice(i, 1)); toast('Rule removed', { action: { label: 'Undo', run: () => edit((d) => d.title_rules.splice(i, 0, r)) } }); }

  // --- Shortcut overlays ---
  let set = $state(null);
  const curSet = $derived(set && app.draft.shortcuts[set] ? set : sets[0]);
  let combo = $state(null);
  const combos = $derived(Object.keys(app.draft.shortcuts[curSet]?.combos ?? {}));
  const curCombo = $derived(combo && combos.includes(combo) ? combo : combos[0]);
  const scKeys = $derived(new Set(app.draft.shortcuts[curSet]?.combos?.[curCombo] ?? []));
  const scColor = $derived(app.draft.shortcuts[curSet]?.color || '#ffcb0e');
  const scFrame = $derived(app.geo.keys.reduce((a, k) => { a[k.index] = scKeys.has(k.label) ? hexToRgb(scColor) : [14, 15, 20]; return a; }, []));
  let mods = $state({ ctrl: true, shift: false, alt: false, win: false });
  const prettyCombo = (c) => c.split('_').map((m) => m[0].toUpperCase() + m.slice(1)).join(' + ');
  function paintSc(label, on) {
    edit((d) => {
      const s = new Set(d.shortcuts[curSet].combos[curCombo]);
      on ? s.add(label) : s.delete(label);
      d.shortcuts[curSet].combos[curCombo] = [...s];
    }, { key: `sc.${curSet}.${curCombo}` });
  }
  function addCombo() {
    const name = ['ctrl', 'alt', 'shift', 'win'].filter((m) => mods[m]).join('_');
    if (!name) return;
    if (app.draft.shortcuts[curSet].combos[name]) { combo = name; return; }
    edit((d) => { d.shortcuts[curSet].combos[name] = []; });
    combo = name;
  }
  function addSet() {
    let n = (win.class || 'app').toLowerCase().replace(/[^a-z0-9_-]/g, '_');
    while (app.draft.shortcuts[n]) n += '_2';
    edit((d) => { d.shortcuts[n] = { color: '#ffcb0e', combos: { ctrl: [] } }; });
    set = n;
  }
  const setUsers = (s) => Object.entries(app.draft.mappings).filter(([, m]) => m.shortcut === s).map(([c]) => c);
</script>

<div class="page">
  <div class="tabs" role="tablist">
    {#each TABS as [id, label]}<button role="tab" aria-selected={tab === id} class:on={tab === id} onclick={() => (tab = id)}>{label}</button>{/each}
    <span class="grow"></span>
    <label class="def">Default profile <Info title="default_profile" text="Shown for any window that has no mapping or title rule." />
      <select class="input" value={app.draft.default_profile} onchange={(e) => edit((d) => (d.default_profile = e.currentTarget.value))}>
        {#each profiles as p}<option>{p}</option>{/each}
      </select></label>
  </div>

  {#if tab === 'recent'}
    <p class="muted lead">Every window the daemon has seen focused, newest first. Pick a profile and the keyboard switches whenever that app has focus.</p>
    <div class="panel table" role="table" aria-label="Recently used apps">
      <div class="tr th" role="row"><span>App</span><span>Last window title</span><span>Seen</span><span>Profile</span><span>Shortcut overlay</span></div>
      {#each app.recent as r (r.class)}
        {@const m = app.draft.mappings[r.class] ?? {}}
        <div class="tr" role="row" class:now={r.class === win.class}>
          <span class="app"><span class="appicon">{r.class.slice(0, 1).toUpperCase()}</span><span class="mono ellip">{r.class}</span>
            {#if r.class === win.class}<span class="chip ok">focused</span>{/if}</span>
          <span class="faint ellip" title={r.title}>{r.title}</span>
          <span class="faint small">{ago(r.last)} · {r.count}×</span>
          <select class="input" class:set={!!m.profile} value={m.profile ?? ''} aria-label="Profile for {r.class}" onchange={(e) => setMapping(r.class, 'profile', e.currentTarget.value)}>
            <option value="">Default</option>{#each profiles as p}<option value={p}>{p}</option>{/each}
          </select>
          <select class="input" class:set={!!m.shortcut} value={m.shortcut ?? ''} aria-label="Shortcut set for {r.class}" onchange={(e) => setMapping(r.class, 'shortcut', e.currentTarget.value)}>
            <option value="">Default</option>{#each sets as s}<option value={s}>{s}</option>{/each}
          </select>
        </div>
      {/each}
    </div>

  {:else if tab === 'rules'}
    <div class="rules-grid">
      <section class="panel pad">
        <div class="rh"><h2>Title rules</h2><Info title="title_rules" text="Match on the window title, not just the app. Checked top to bottom before app mappings; the first rule that matches wins. Matching ignores case. Useful for browsers: YouTube in one profile, GitHub in another." />
          <span class="grow"></span><button class="btn sm primary" onclick={addRule}><Icon name="plus" size={13} /> Add rule</button></div>
        <ol class="rules">
          {#each app.draft.title_rules as r, i}
            <li class:hit={i === matchIndex}>
              <div class="order"><button class="btn ghost icon sm" aria-label="Move rule up" disabled={i === 0} onclick={() => moveRule(i, i - 1)}><Icon name="chevron" size={13} style="transform:rotate(-90deg)" /></button>
                <span class="faint mono">{i + 1}</span>
                <button class="btn ghost icon sm" aria-label="Move rule down" disabled={i === app.draft.title_rules.length - 1} onclick={() => moveRule(i, i + 1)}><Icon name="chevronDown" size={13} /></button></div>
              <div class="fields">
                <label>Title contains<input class="input" class:invalid={errorsAt(app.errors, `title_rules.${i}.contains`).length} value={r.contains} oninput={(e) => setRule(i, 'contains', e.currentTarget.value, true)} /></label>
                <label>Only in app <span class="faint">(optional)</span><input class="input mono" value={r.class} list="classes" oninput={(e) => setRule(i, 'class', e.currentTarget.value, true)} /></label>
                <label>Profile<select class="input" class:invalid={errorsAt(app.errors, `title_rules.${i}.profile`).length} value={r.profile} onchange={(e) => setRule(i, 'profile', e.currentTarget.value)}><option value="">—</option>{#each profiles as p}<option>{p}</option>{/each}</select></label>
                <label>Shortcut set<select class="input" value={r.shortcut} onchange={(e) => setRule(i, 'shortcut', e.currentTarget.value)}><option value="">—</option>{#each sets as s}<option>{s}</option>{/each}</select></label>
              </div>
              {#if i === matchIndex}<span class="chip ok match">matches</span>{/if}
              <button class="btn ghost icon sm" aria-label="Delete rule" onclick={() => removeRule(i)}><Icon name="trash" size={14} /></button>
              {#each errorsAt(app.errors, `title_rules.${i}`) as e}<div class="msg"><Icon name="alert" size={12} /> {e.message}</div>{/each}
            </li>
          {:else}<li class="faint">No title rules yet.</li>{/each}
        </ol>
        <datalist id="classes">{#each app.recent as r}<option value={r.class}></option>{/each}</datalist>
      </section>

      <section class="panel pad tester">
        <div class="rh"><h2>Live tester</h2><Info title="Rule tester" text="Type a window title and app, or follow the window you have focused right now, to see exactly which rule fires and which profile the keyboard would show." /></div>
        <label class="chk"><input type="checkbox" bind:checked={useFocused} /> Follow the focused window</label>
        <label>Window title<input class="input" bind:value={testTitle} disabled={useFocused} /></label>
        <label>App (class)<input class="input mono" bind:value={testClass} disabled={useFocused} list="classes" /></label>
        <div class="result">
          <div class="faint small">The keyboard would show</div>
          <div class="big">{resolved.profile}</div>
          <div class="muted small">because of {resolved.why}</div>
        </div>
      </section>
    </div>

  {:else if tab === 'shortcuts'}
    <p class="muted lead">While you hold a modifier, the keys that do something in the focused app light up. Pick a set and a modifier combination, then click keys on the board.</p>
    <div class="sc-head">
      <select class="input" value={curSet} onchange={(e) => (set = e.currentTarget.value)} aria-label="Shortcut set">{#each sets as s}<option>{s}</option>{/each}</select>
      <button class="btn sm" onclick={addSet}><Icon name="plus" size={13} /> New set</button>
      <label class="swatch" style="background:{scColor}" title="Overlay colour"><input type="color" value={scColor} aria-label="Overlay colour" oninput={(e) => edit((d) => (d.shortcuts[curSet].color = e.currentTarget.value), { key: `sc.color.${curSet}` })} /></label>
      <span class="faint small">Used by: {setUsers(curSet).join(', ') || (curSet === app.draft.default_shortcut ? 'every app without its own set' : 'no app yet')}</span>
    </div>
    <div class="combos" role="tablist">
      {#each combos as c}<button role="tab" aria-selected={c === curCombo} class="chip" class:accent={c === curCombo} onclick={() => (combo = c)}>{prettyCombo(c)} <span class="faint">{app.draft.shortcuts[curSet].combos[c].length}</span></button>{/each}
      <span class="addc">
        {#each ['ctrl', 'alt', 'shift', 'win'] as m}<label class="chip"><input type="checkbox" bind:checked={mods[m]} />{m}</label>{/each}
        <button class="btn sm" onclick={addCombo}>Add combo</button>
      </span>
    </div>
    <Keyboard colors={scFrame} mode="select" selected={scKeys} onpaint={paintSc} label="Shortcut keys for {prettyCombo(curCombo || '')}" />
    {#each errorsAt(app.errors, `shortcuts.${curSet}`) as e}<div class="msg"><Icon name="alert" size={12} /> {e.message}</div>{/each}

  {:else}
    <div class="panel table" role="table">
      <div class="tr th all" role="row"><span>App class</span><span>Profile</span><span>Shortcut set</span><span></span></div>
      {#each Object.entries(app.draft.mappings) as [cls, m] (cls)}
        <div class="tr all" role="row">
          <span class="mono">{cls}</span>
          <select class="input" value={m.profile ?? ''} onchange={(e) => setMapping(cls, 'profile', e.currentTarget.value)}><option value="">Default</option>{#each profiles as p}<option>{p}</option>{/each}</select>
          <select class="input" value={m.shortcut ?? ''} onchange={(e) => setMapping(cls, 'shortcut', e.currentTarget.value)}><option value="">Default</option>{#each sets as s}<option>{s}</option>{/each}</select>
          <button class="btn ghost icon sm" aria-label="Remove mapping for {cls}" onclick={() => edit((d) => delete d.mappings[cls])}><Icon name="trash" size={14} /></button>
        </div>
        {#each errorsAt(app.errors, `mappings.${cls}`) as e}<div class="msg pad-l"><Icon name="alert" size={12} /> {e.message}</div>{/each}
      {/each}
    </div>
  {/if}
</div>

<style>
  .page { display: grid; gap: 14px; max-width: 1300px; margin: 0 auto; }
  .tabs { display: flex; gap: 4px; align-items: center; flex-wrap: wrap; border-bottom: 1px solid var(--line); }
  .tabs button[role='tab'] { border: 0; background: none; padding: 9px 14px; color: var(--text-2); font-weight: 550; border-bottom: 2px solid transparent; margin-bottom: -1px; }
  .tabs button.on { color: var(--text); border-bottom-color: var(--accent); }
  .grow { flex: 1; }
  .def { display: flex; align-items: center; gap: 6px; font-size: 13px; color: var(--text-2); padding-bottom: 6px; }
  .lead { margin: 0; font-size: 13.5px; }
  .table { display: grid; overflow: auto; }
  .tr { display: grid; grid-template-columns: minmax(180px, 1.2fr) minmax(160px, 2fr) 130px 170px 170px; gap: 12px; align-items: center; padding: 8px 14px; border-bottom: 1px solid var(--line); min-width: 860px; }
  .tr.all { grid-template-columns: 1fr 220px 220px 40px; min-width: 560px; }
  .tr:last-child { border-bottom: 0; }
  .th { font-size: 12px; color: var(--text-3); text-transform: uppercase; letter-spacing: .05em; }
  .tr.now { background: var(--ok-soft); }
  .app { display: flex; gap: 8px; align-items: center; min-width: 0; }
  .appicon { width: 24px; height: 24px; border-radius: 6px; display: grid; place-items: center; font-weight: 700; font-size: 12px; background: linear-gradient(135deg, var(--accent), var(--accent-2)); color: #fff; flex: none; }
  .ellip { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .small { font-size: 12px; }
  select.set { border-color: var(--accent); }
  .rules-grid { display: grid; grid-template-columns: 1fr 340px; gap: 16px; align-items: start; }
  @media (max-width: 980px) { .rules-grid { grid-template-columns: 1fr; } }
  .pad { padding: 14px; display: grid; gap: 10px; }
  .rh { display: flex; align-items: center; gap: 4px; }
  .rules { list-style: none; margin: 0; padding: 0; display: grid; gap: 8px; }
  .rules li { display: flex; gap: 8px; align-items: center; flex-wrap: wrap; padding: 10px; border-radius: 10px; border: 1px solid var(--line); background: var(--panel-2); position: relative; }
  .rules li.hit { border-color: var(--ok); box-shadow: 0 0 0 1px var(--ok); }
  .order { display: grid; justify-items: center; }
  .fields { flex: 1; display: grid; grid-template-columns: repeat(auto-fit, minmax(150px, 1fr)); gap: 8px; }
  .fields label, .tester label { display: grid; gap: 4px; font-size: 12px; color: var(--text-2); }
  .match { position: absolute; top: -10px; right: 12px; }
  .msg { width: 100%; color: var(--err); font-size: 12px; display: flex; gap: 6px; align-items: center; }
  .pad-l { padding: 0 14px 8px; }
  .chk { display: flex !important; grid-auto-flow: column; align-items: center; gap: 8px !important; }
  .result { padding: 14px; border-radius: 10px; background: linear-gradient(135deg, var(--accent-soft), transparent); border: 1px solid var(--line); display: grid; gap: 2px; }
  .big { font-size: 22px; font-weight: 700; }
  .sc-head { display: flex; gap: 10px; align-items: center; flex-wrap: wrap; }
  .swatch { position: relative; width: 32px; height: 32px; border-radius: 8px; border: 1px solid var(--line-2); cursor: pointer; }
  .swatch input { position: absolute; inset: 0; opacity: 0; cursor: pointer; }
  .combos { display: flex; flex-wrap: wrap; gap: 6px; align-items: center; }
  .combos .chip { cursor: pointer; }
  .addc { display: inline-flex; gap: 4px; align-items: center; margin-left: auto; }
  .addc .chip { gap: 4px; }
</style>
