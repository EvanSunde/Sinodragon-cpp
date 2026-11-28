<script>
  import Icon from '../components/Icon.svelte';
  import MiniBoard from '../components/MiniBoard.svelte';
  import Menu from '../components/Menu.svelte';
  import Modal from '../components/Modal.svelte';
  import { app, editProfile, toggleFavorite, edit, toast, backend, effectsById } from '../lib/state.svelte.js';
  import { newProfile, duplicateProfile, renameProfile, deleteProfile, setDefault, activate, uniqueName } from '../lib/actions.js';

  let q = $state('');
  let filter = $state('all');
  let sort = $state('name');
  let renaming = $state(null);
  let renameTo = $state('');
  let exporting = $state(null);
  let exportText = $state('');
  let importing = $state(false);
  let importText = $state('');
  let importErr = $state('');
  let dragOver = $state(false);

  const FILTERS = [
    ['all', 'All'], ['fav', 'Favourites'], ['ambient', 'Ambient'], ['reactive', 'Reactive'],
    ['status', 'Status'], ['game', 'Games'], ['mapped', 'Used by apps'], ['ui', 'Made here'],
  ];
  const effs = $derived(effectsById());
  const cats = (p) => new Set(p.layers.map((l) => effs[l.type]?.category).filter(Boolean));
  const usedBy = (name) => [
    ...Object.entries(app.draft.mappings).filter(([, m]) => m.profile === name).map(([c]) => c),
    ...app.draft.title_rules.filter((r) => r.profile === name).map((r) => `“${r.contains}”`),
  ];
  const list = $derived.by(() => {
    let names = Object.keys(app.draft.profiles);
    const qq = q.trim().toLowerCase();
    if (qq) names = names.filter((n) => n.toLowerCase().includes(qq) || app.draft.profiles[n].layers.some((l) => l.type.includes(qq) || effs[l.type]?.name.toLowerCase().includes(qq)));
    if (filter === 'fav') names = names.filter((n) => app.favorites.includes(n));
    else if (filter === 'mapped') names = names.filter((n) => usedBy(n).length);
    else if (filter === 'ui') names = names.filter((n) => app.draft.profiles[n].source === 'ui');
    else if (filter !== 'all') names = names.filter((n) => cats(app.draft.profiles[n]).has(filter));
    names.sort((a, b) => (sort === 'layers' ? app.draft.profiles[b].layers.length - app.draft.profiles[a].layers.length : 0) || a.localeCompare(b));
    // Favourites first.
    return names.sort((a, b) => (app.favorites.includes(b) ? 1 : 0) - (app.favorites.includes(a) ? 1 : 0));
  });

  async function openExport(name) {
    exporting = name;
    exportText = await backend.exportProfile(name, app.draft.profiles[name]);
  }
  function download(name, text) {
    const a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([text], { type: 'application/toml' }));
    a.download = `${name}.toml`;
    a.click();
    URL.revokeObjectURL(a.href);
  }
  let importIssues = $state([]);
  async function doImport(text) {
    importErr = '';
    importIssues = [];
    try {
      const res = await backend.importToml(text);
      const errs = (res.issues || []).filter((i) => i.level !== 'warn');
      if (!res.ok || errs.length) {
        importIssues = res.issues || [];
        importErr = errs.length ? `${errs.length} problem${errs.length > 1 ? 's' : ''}; nothing was imported.` : 'Nothing to import.';
        return;
      }
      const names = [];
      edit((d) => {
        for (const [name, profile] of Object.entries(res.profiles || {})) {
          const final = d.profiles[name] ? uniqueName(name) : name;
          d.profiles[final] = { layers: profile.layers, source: 'ui' };
          names.push(final);
        }
      });
      importing = false; importText = '';
      toast(`Imported ${names.join(', ')}. Save to keep ${names.length > 1 ? 'them' : 'it'}.`, { kind: 'ok', action: { label: 'Edit', run: () => editProfile(names[0]) } });
    } catch (err) {
      importErr = err.message || String(err);
    }
  }
  async function onDrop(e) {
    e.preventDefault(); dragOver = false;
    const file = e.dataTransfer.files?.[0];
    const text = file ? await file.text() : e.dataTransfer.getData('text/plain');
    if (text) { importing = true; importText = text; doImport(text); }
  }
  function onPaste(e) {
    if (importing || e.target.closest('input, textarea')) return;
    const text = e.clipboardData.getData('text/plain');
    if (text.includes('[[profiles.')) { importing = true; importText = text; doImport(text); }
  }
</script>

<svelte:window onpaste={onPaste} />

<!-- svelte-ignore a11y_no_static_element_interactions -->
<div class="page" ondragover={(e) => { e.preventDefault(); dragOver = true; }} ondragleave={(e) => { if (!e.currentTarget.contains(e.relatedTarget)) dragOver = false; }} ondrop={onDrop}>
  <div class="bar">
    <div class="search"><Icon name="search" /><input class="input" placeholder="Search profiles or effects…" bind:value={q} aria-label="Search profiles" /></div>
    <div class="filters" role="tablist" aria-label="Filter profiles">
      {#each FILTERS as [id, label]}
        <button role="tab" aria-selected={filter === id} class="chip" class:accent={filter === id} onclick={() => (filter = id)}>{label}</button>
      {/each}
    </div>
    <span class="grow"></span>
    <select class="input" bind:value={sort} aria-label="Sort"><option value="name">Name</option><option value="layers">Most layers</option></select>
    <button class="btn" onclick={() => (importing = true)}><Icon name="upload" /> Import</button>
    <button class="btn primary" onclick={() => newProfile()}><Icon name="plus" /> New profile</button>
  </div>

  <div class="count faint">{list.length} of {Object.keys(app.draft.profiles).length} profiles · drop a .toml file or paste a snippet anywhere to import</div>

  <div class="grid">
    {#each list as name (name)}
      {@const p = app.draft.profiles[name]}
      {@const users = usedBy(name)}
      <article class="card panel" class:active={app.status.profile === name}>
        <button class="thumb" onclick={() => editProfile(name)} aria-label="Edit {name}">
          <MiniBoard layers={p.layers} />
          {#if app.status.profile === name}<span class="onkb chip ok"><span class="dot" style="background:var(--ok)"></span>On keyboard</span>{/if}
        </button>
        <div class="meta">
          <div class="title">
            <b class="ellip" title={name}>{name}</b>
            {#if app.draft.default_profile === name}<span class="chip accent">default</span>{/if}
            <span class="grow"></span>
            <button class="star" class:on={app.favorites.includes(name)} aria-pressed={app.favorites.includes(name)} aria-label="Favourite {name}" onclick={() => toggleFavorite(name)}><Icon name="star" /></button>
            <Menu items={[
              { label: 'Show on keyboard', icon: 'play', run: () => activate(name) },
              { label: 'Edit layers', icon: 'layers', run: () => editProfile(name) },
              { label: 'Duplicate', icon: 'copy', run: () => duplicateProfile(name) },
              { label: 'Rename…', icon: 'edit', run: () => { renaming = name; renameTo = name; } },
              { label: 'Set as default', icon: 'check', run: () => setDefault(name), disabled: app.draft.default_profile === name },
              { label: 'Export as TOML…', icon: 'download', run: () => openExport(name) },
              '-',
              { label: 'Delete', icon: 'trash', danger: true, run: () => deleteProfile(name) },
            ]} />
          </div>
          <div class="sub">
            {#each p.layers.slice(0, 3) as l}<span class="chip">{effs[l.type]?.name ?? l.type}</span>{/each}
            {#if p.layers.length > 3}<span class="chip">+{p.layers.length - 3}</span>{/if}
          </div>
          {#if users.length}<div class="faint small ellip" title={users.join(', ')}><Icon name="link" size={12} /> {users.join(', ')}</div>{/if}
        </div>
      </article>
    {:else}
      <div class="empty faint">No profiles match. <button class="btn sm" onclick={() => { q = ''; filter = 'all'; }}>Clear filters</button></div>
    {/each}
  </div>

  {#if dragOver}<div class="drop"><Icon name="upload" size={36} /><b>Drop a TOML file to import it</b></div>{/if}
</div>

{#if renaming}
  <Modal title="Rename {renaming}" onclose={() => (renaming = null)} width={420}>
    <form onsubmit={(e) => { e.preventDefault(); if (renameProfile(renaming, renameTo.trim())) renaming = null; }}>
      <input class="input" style="width:100%" bind:value={renameTo} aria-label="New name" class:invalid={!/^[A-Za-z0-9_-]*$/.test(renameTo)} />
      <p class="faint small">Letters, digits, _ and -. App mappings and title rules that use it are updated too.</p>
      <div style="display:flex;justify-content:flex-end;gap:8px"><button type="button" class="btn" onclick={() => (renaming = null)}>Cancel</button><button class="btn primary">Rename</button></div>
    </form>
  </Modal>
{/if}

{#if exporting}
  <Modal title="Export {exporting}" onclose={() => (exporting = null)} width={620}>
    <p class="faint small" style="margin-top:0">Paste this into config.toml or a file in profiles.d, or share it. It includes unsaved changes.</p>
    <pre class="code mono">{exportText}</pre>
    {#snippet footer()}
      <button class="btn" onclick={() => { navigator.clipboard?.writeText(exportText); toast('Copied to clipboard', { kind: 'ok', short: true }); }}><Icon name="copy" /> Copy</button>
      <button class="btn primary" onclick={() => download(exporting, exportText)}><Icon name="download" /> Download .toml</button>
    {/snippet}
  </Modal>
{/if}

{#if importing}
  <Modal title="Import a profile" onclose={() => { importing = false; importErr = ''; }} width={620}>
    <p class="faint small" style="margin-top:0">Paste a <span class="mono">[[profiles.&lt;name&gt;.layers]]</span> snippet, or drop a .toml file here. It is checked by the daemon's real config loader before it is added.</p>
    <textarea class="input code mono" rows="12" bind:value={importText} placeholder={'[[profiles.my_glow.layers]]\n  type = "liquid_plasma"\n  colors = ["#000000", "#330000", "#FF4500"]'}
      ondrop={(e) => { e.stopPropagation(); onDrop(e); }}></textarea>
    {#if importErr}<div class="err" role="alert"><Icon name="alert" size={14} /> {importErr}</div>{/if}
    {#each importIssues as i}
      <div class="issue" class:warn={i.level === 'warn'}><span class="mono">{i.line ? `line ${i.line}` : 'file'}</span> {i.message}</div>
    {/each}
    {#snippet footer()}
      <label class="btn"><Icon name="upload" /> Choose file<input type="file" accept=".toml,text/plain" hidden onchange={async (e) => { importText = await e.currentTarget.files[0].text(); }} /></label>
      <button class="btn primary" disabled={!importText.trim()} onclick={() => doImport(importText)}>Import</button>
    {/snippet}
  </Modal>
{/if}

<style>
  .page { position: relative; display: grid; gap: 14px; min-height: 100%; }
  .bar { display: flex; gap: 10px; align-items: center; flex-wrap: wrap; }
  .search { position: relative; display: flex; align-items: center; }
  .search :global(svg) { position: absolute; left: 10px; color: var(--text-3); }
  .search .input { padding-left: 34px; width: 260px; }
  .filters { display: flex; gap: 6px; flex-wrap: wrap; }
  .filters .chip { cursor: pointer; }
  .grow { flex: 1; }
  .count { font-size: 12.5px; }
  .grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(250px, 1fr)); gap: 14px; }
  .card { overflow: visible; display: grid; transition: transform .12s, border-color .12s, box-shadow .12s; }
  .card:hover { transform: translateY(-2px); border-color: var(--line-2); box-shadow: var(--shadow-sm); }
  .card.active { border-color: color-mix(in srgb, var(--ok) 50%, transparent); }
  .thumb { position: relative; padding: 8px 8px 0; border: 0; background: transparent; }
  .onkb { position: absolute; left: 14px; top: 14px; font-size: 11px; backdrop-filter: blur(6px); }
  .meta { padding: 8px 12px 12px; display: grid; gap: 6px; min-width: 0; }
  .title { display: flex; align-items: center; gap: 6px; min-width: 0; }
  .ellip { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .sub { display: flex; gap: 4px; flex-wrap: wrap; }
  .star { border: 0; background: none; padding: 2px; color: var(--text-3); display: grid; }
  .star.on { color: #ffc93c; }
  .star.on :global(svg) { fill: #ffc93c; }
  .small { font-size: 12px; }
  .empty { padding: 40px; text-align: center; grid-column: 1 / -1; }
  .drop { position: fixed; inset: 20px; border: 2px dashed var(--accent); border-radius: 18px; background: color-mix(in srgb, var(--bg) 80%, transparent); display: grid; place-content: center; justify-items: center; gap: 10px; z-index: 100; pointer-events: none; color: var(--accent-text); }
  .code { width: 100%; background: var(--bg-2); border: 1px solid var(--line); border-radius: 8px; padding: 12px; white-space: pre; overflow: auto; max-height: 50vh; margin: 0; height: auto; }
  textarea.code { resize: vertical; }
  .issue { font-size: 12.5px; color: var(--err); padding: 3px 0; display: flex; gap: 8px; }
  .issue.warn { color: var(--warn); }
  .issue .mono { color: var(--text-3); min-width: 52px; }
  .err { color: var(--err); margin-top: 8px; display: flex; gap: 6px; align-items: center; font-size: 13px; }
</style>
