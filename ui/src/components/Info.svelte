<script>
  // The ⓘ next to every setting. Hover or focus shows the help; click pins it.
  import Icon from './Icon.svelte';
  import MiniBoard from './MiniBoard.svelte';

  let { title = '', text = '', range = '', def = undefined, example = null, size = 14 } = $props();
  let open = $state(false);
  let pinned = $state(false);
  let btn = $state();
  let pos = $state({ x: 0, y: 0, below: true });
  let hoverTimer = 0;
  const id = 'info-' + Math.random().toString(36).slice(2, 8);

  function place() {
    const r = btn.getBoundingClientRect();
    const below = r.top < window.innerHeight * 0.55;
    pos = { x: Math.min(Math.max(r.left + r.width / 2, 170), window.innerWidth - 170), y: below ? r.bottom + 8 : r.top - 8, below };
  }
  function show() { place(); open = true; }
  function hide() { if (!pinned) open = false; }
  function toggle(e) {
    e.stopPropagation();
    pinned = !pinned;
    if (pinned) show(); else open = false;
  }
  function onWindow(e) {
    if (pinned && !btn?.contains(e.target) && !e.target.closest?.('#' + id)) { pinned = false; open = false; }
  }
  const fmt = (v) => (Array.isArray(v) ? (v.length ? v.join(', ') : 'none') : typeof v === 'boolean' ? (v ? 'on' : 'off') : v === '' ? '(empty)' : String(v));
</script>

<svelte:window onpointerdown={onWindow} onkeydown={(e) => e.key === 'Escape' && open && ((pinned = false), (open = false))} />

<button
  bind:this={btn}
  class="info"
  class:on={open}
  type="button"
  aria-label={`About ${title}`}
  aria-describedby={open ? id : undefined}
  aria-expanded={open}
  onclick={toggle}
  onpointerenter={() => { clearTimeout(hoverTimer); hoverTimer = setTimeout(show, 250); }}
  onpointerleave={() => { clearTimeout(hoverTimer); hide(); }}
  onfocus={show}
  onblur={hide}
><Icon name="info" size={size} /></button>

{#if open}
  <div {id} role="tooltip" class="pop" class:above={!pos.below} style="left:{pos.x}px;top:{pos.y}px">
    {#if title}<div class="t">{title}</div>{/if}
    <div class="body">{text}</div>
    {#if range || def !== undefined}
      <div class="meta">
        {#if range}<span><span class="faint">Range</span> <span class="mono">{range}</span></span>{/if}
        {#if def !== undefined}<span><span class="faint">Default</span> <span class="mono">{fmt(def)}</span></span>{/if}
      </div>
    {/if}
    {#if example}
      <div class="ex">
        <div><MiniBoard layers={example.low} /><span class="faint">{example.lowLabel}</span></div>
        <div><MiniBoard layers={example.high} /><span class="faint">{example.highLabel}</span></div>
      </div>
    {/if}
    {#if pinned}<div class="faint hint">Click outside or press Esc to close</div>{/if}
  </div>
{/if}

<style>
  .info {
    display: inline-grid; place-items: center; width: 20px; height: 20px; padding: 0; border: 0; border-radius: 50%;
    background: transparent; color: var(--text-3); flex: none; vertical-align: middle;
  }
  .info:hover, .info.on { color: var(--accent-text); background: var(--accent-soft); }
  .pop {
    position: fixed; z-index: 1000; transform: translateX(-50%); width: 320px; max-width: calc(100vw - 24px);
    background: var(--panel); border: 1px solid var(--line-2); border-radius: 12px; padding: 12px 14px;
    box-shadow: var(--shadow); font-size: 13px; animation: pop .14s ease-out;
  }
  .pop.above { transform: translate(-50%, -100%); }
  @keyframes pop { from { opacity: 0; margin-top: 4px; } }
  .t { font-weight: 650; margin-bottom: 4px; font-family: var(--mono); font-size: 12.5px; color: var(--accent-text); }
  .body { color: var(--text); line-height: 1.5; }
  .meta { display: flex; gap: 14px; flex-wrap: wrap; margin-top: 8px; font-size: 12px; }
  .ex { display: grid; grid-template-columns: 1fr 1fr; gap: 8px; margin-top: 10px; }
  .ex > div { display: grid; gap: 3px; font-size: 11.5px; text-align: center; }
  .hint { font-size: 11px; margin-top: 6px; }
</style>
