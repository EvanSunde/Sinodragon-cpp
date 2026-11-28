<script>
  import Icon from '../components/Icon.svelte';
  import Info from '../components/Info.svelte';
  import MiniBoard from '../components/MiniBoard.svelte';
  import { app, go } from '../lib/state.svelte.js';
  import { addLayer, defaultsFor, newProfile } from '../lib/actions.js';

  let q = $state('');
  let cat = $state('all');
  const CATS = [['all', 'All'], ['ambient', 'Ambient'], ['reactive', 'Reactive'], ['status', 'Status'], ['utility', 'Utility'], ['game', 'Games']];
  const list = $derived(app.effects.filter((e) => (cat === 'all' || e.category === cat) &&
    (!q || `${e.name} ${e.id} ${e.description}`.toLowerCase().includes(q.toLowerCase()))));
  const demo = (e) => [{ type: e.id, params: defaultsFor(e.id), enabled: true }];
</script>

<div class="page">
  <div class="bar">
    <div class="search"><Icon name="search" /><input class="input" placeholder="Search {app.effects.length} effects…" bind:value={q} aria-label="Search effects" /></div>
    <div class="filters" role="tablist">
      {#each CATS as [id, label]}<button role="tab" aria-selected={cat === id} class="chip" class:accent={cat === id} onclick={() => (cat = id)}>{label}
        <span class="faint">{id === 'all' ? app.effects.length : app.effects.filter((e) => e.category === id).length}</span></button>{/each}
    </div>
  </div>
  <p class="faint lead">Previews run with each effect's default settings. Add one to <b>{app.editing}</b> in one click, or start a new profile from it.</p>
  <div class="grid">
    {#each list as e (e.id)}
      <article class="card panel">
        <MiniBoard layers={demo(e)} />
        <div class="meta">
          <div class="t"><b>{e.name}</b><Info title={e.id} text={e.description} /><span class="grow"></span><span class="chip cat {e.category}">{e.category}</span></div>
          <p class="muted">{e.description}</p>
          <div class="faint small">{e.params.length} settings{e.params.some((p) => p.group === 'Reactive') || e.category === 'reactive' ? ' · reacts to typing' : ''}{e.category === 'game' ? ' · takes over the keyboard while running' : ''}</div>
          <div class="acts">
            <button class="btn sm primary" onclick={() => { addLayer(app.editing, e.id); go('editor'); }}><Icon name="plus" size={13} /> Add to {app.editing}</button>
            <button class="btn sm" onclick={() => newProfile(e.id)}>New profile</button>
          </div>
        </div>
      </article>
    {/each}
  </div>
</div>

<style>
  .page { display: grid; gap: 12px; }
  .bar { display: flex; gap: 10px; align-items: center; flex-wrap: wrap; }
  .search { position: relative; display: flex; align-items: center; }
  .search :global(svg) { position: absolute; left: 10px; color: var(--text-3); }
  .search .input { padding-left: 34px; width: 260px; }
  .filters { display: flex; gap: 6px; flex-wrap: wrap; }
  .filters .chip { cursor: pointer; }
  .lead { margin: 0; font-size: 13px; }
  .grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(280px, 1fr)); gap: 14px; }
  .card { padding: 8px; display: grid; gap: 8px; align-content: start; }
  .meta { padding: 2px 6px 6px; display: grid; gap: 6px; }
  .t { display: flex; align-items: center; gap: 4px; }
  .grow { flex: 1; }
  p { margin: 0; font-size: 13px; }
  .small { font-size: 12px; }
  .acts { display: flex; gap: 6px; flex-wrap: wrap; }
  .cat { color: #000; border: 0; font-weight: 600; }
  .cat.ambient { background: #8b6cff; } .cat.reactive { background: #00c2e0; } .cat.status { background: #3ddc97; } .cat.utility { background: #ffb547; } .cat.game { background: #ff5d9e; }
</style>
