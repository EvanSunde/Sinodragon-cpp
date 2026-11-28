<script>
  // A small dropdown menu. items: [{ label, icon, run, danger, disabled }] or '-' for a divider.
  import Icon from './Icon.svelte';
  let { items, label = 'More actions', icon = 'more', align = 'right' } = $props();
  let open = $state(false);
  let root = $state();
  function onWin(e) { if (open && !root.contains(e.target)) open = false; }
  function key(e) {
    if (e.key === 'Escape') { open = false; root.querySelector('button')?.focus(); }
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      e.preventDefault();
      const b = [...root.querySelectorAll('.menu button:not(:disabled)')];
      const i = b.indexOf(document.activeElement);
      b[(i + (e.key === 'ArrowDown' ? 1 : -1) + b.length) % b.length]?.focus();
    }
  }
</script>

<svelte:window onpointerdown={onWin} />
<!-- svelte-ignore a11y_no_static_element_interactions -->
<div class="wrap" bind:this={root} onkeydown={key}>
  <button class="btn ghost icon sm" aria-label={label} aria-haspopup="menu" aria-expanded={open} onclick={(e) => { e.stopPropagation(); open = !open; }}>
    <Icon name={icon} />
  </button>
  {#if open}
    <div class="menu panel" class:left={align === 'left'} role="menu">
      {#each items as it}
        {#if it === '-'}<div class="div"></div>
        {:else}
          <button role="menuitem" class:danger={it.danger} disabled={it.disabled} onclick={(e) => { e.stopPropagation(); open = false; it.run(); }}>
            {#if it.icon}<Icon name={it.icon} size={14} />{/if}{it.label}
          </button>
        {/if}
      {/each}
    </div>
  {/if}
</div>

<style>
  .wrap { position: relative; }
  .menu { position: absolute; right: 0; top: calc(100% + 4px); min-width: 190px; padding: 4px; z-index: 60; box-shadow: var(--shadow); }
  .menu.left { right: auto; left: 0; }
  .menu button { width: 100%; display: flex; align-items: center; gap: 8px; padding: 7px 10px; border: 0; background: transparent; border-radius: 6px; text-align: left; font-size: 13px; }
  .menu button:hover, .menu button:focus-visible { background: var(--panel-2); outline: none; }
  .menu button.danger { color: var(--err); }
  .menu button:disabled { opacity: .4; }
  .div { height: 1px; background: var(--line); margin: 4px 0; }
</style>
