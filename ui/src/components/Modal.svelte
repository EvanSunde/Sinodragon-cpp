<script>
  import { onMount } from 'svelte';
  import Icon from './Icon.svelte';
  let { title, onclose, children, footer = null, width = 560 } = $props();
  let box = $state();
  onMount(() => {
    const prev = document.activeElement;
    box?.querySelector('input, textarea, select, button:not(.x)')?.focus();
    return () => prev?.focus?.();
  });
  function trap(e) {
    if (e.key === 'Escape') { e.stopPropagation(); onclose(); }
    if (e.key !== 'Tab') return;
    const f = [...box.querySelectorAll('button, input, textarea, select, [tabindex]:not([tabindex="-1"])')].filter((x) => !x.disabled);
    if (!f.length) return;
    if (e.shiftKey && document.activeElement === f[0]) { e.preventDefault(); f.at(-1).focus(); }
    else if (!e.shiftKey && document.activeElement === f.at(-1)) { e.preventDefault(); f[0].focus(); }
  }
</script>

<!-- svelte-ignore a11y_click_events_have_key_events, a11y_no_static_element_interactions -->
<div class="scrim" onclick={onclose}>
  <div bind:this={box} class="modal panel" style="width:min({width}px, calc(100vw - 24px))" role="dialog" aria-modal="true" aria-label={title}
    tabindex="-1" onclick={(e) => e.stopPropagation()} onkeydown={trap}>
    <div class="mh"><h2>{title}</h2><button class="btn ghost icon sm x" aria-label="Close" onclick={onclose}><Icon name="x" /></button></div>
    <div class="mb">{@render children()}</div>
    {#if footer}<div class="mf">{@render footer()}</div>{/if}
  </div>
</div>

<style>
  .scrim { position: fixed; inset: 0; background: rgba(0,0,0,.5); z-index: 1400; display: grid; place-items: center; padding: 12px; backdrop-filter: blur(2px); }
  .modal { box-shadow: var(--shadow); max-height: calc(100vh - 24px); display: flex; flex-direction: column; animation: pop .14s ease-out; outline: none; }
  @keyframes pop { from { transform: scale(.98); opacity: 0; } }
  .mh { display: flex; align-items: center; justify-content: space-between; padding: 14px 16px; border-bottom: 1px solid var(--line); }
  .mb { padding: 16px; overflow: auto; }
  .mf { padding: 12px 16px; border-top: 1px solid var(--line); display: flex; gap: 8px; justify-content: flex-end; }
</style>
