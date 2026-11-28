<script>
  import Icon from './Icon.svelte';
  import { app, dismissToast } from '../lib/state.svelte.js';
  const icon = { ok: 'check', err: 'alert', info: 'info', warn: 'alert' };
</script>

<div class="toasts" role="status" aria-live="polite">
  {#each app.toasts as t (t.id)}
    <div class="toast {t.kind}">
      <Icon name={icon[t.kind] || 'info'} size={16} />
      <span class="msg">{t.message}</span>
      {#if t.action}<button class="btn sm" onclick={() => { t.action.run(); dismissToast(t.id); }}>{t.action.label}</button>{/if}
      <button class="btn ghost icon sm" aria-label="Dismiss" onclick={() => dismissToast(t.id)}><Icon name="x" size={14} /></button>
    </div>
  {/each}
</div>

<style>
  .toasts { position: fixed; bottom: 44px; left: 50%; transform: translateX(-50%); display: grid; gap: 8px; z-index: 2000; width: min(460px, calc(100vw - 24px)); }
  .toast {
    display: flex; align-items: center; gap: 10px; padding: 8px 8px 8px 14px; border-radius: 12px;
    background: var(--panel); border: 1px solid var(--line-2); box-shadow: var(--shadow); animation: up .18s ease-out;
  }
  @keyframes up { from { transform: translateY(8px); opacity: 0; } }
  .msg { flex: 1; font-size: 13.5px; }
  .ok :global(svg:first-child) { color: var(--ok); }
  .err { border-color: color-mix(in srgb, var(--err) 50%, transparent); }
  .err :global(svg:first-child) { color: var(--err); }
  .info :global(svg:first-child) { color: var(--accent-text); }
</style>
