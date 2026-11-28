<script>
  import Icon from './Icon.svelte';
  import { app, boot } from '../lib/state.svelte.js';
  let retrying = $state(false);
  async function retry() { retrying = true; await boot(); retrying = false; }
  let copied = $state('');
  function copy(t) { navigator.clipboard?.writeText(t); copied = t; setTimeout(() => (copied = ''), 1500); }
</script>

<div class="wrap">
  <div class="card panel">
    <div class="ico"><Icon name="alert" size={28} /></div>
    <h1>The Sinodragon daemon isn't running</h1>
    <p class="muted">This page is served by the daemon, so it can't change anything until the daemon is back. Start it, then retry.</p>
    <div class="cmds">
      {#each ['systemctl --user start sinodragon', 'journalctl --user -u sinodragon -n 50', 'sinoctl ui'] as c}
        <button class="cmd mono" onclick={() => copy(c)} title="Copy">{c}<span class="faint">{copied === c ? 'copied' : 'copy'}</span></button>
      {/each}
    </div>
    <p class="faint small">The second command shows why it stopped, if it crashed. If you started it with a new token, run <span class="mono">sinoctl ui</span> again to get a fresh link.</p>
    <details><summary class="faint">Details</summary><pre class="mono">{app.offlineReason}</pre></details>
    <button class="btn primary" onclick={retry} disabled={retrying}>{retrying ? 'Retrying…' : 'Retry now'}</button>
  </div>
</div>

<style>
  .wrap { height: 100%; display: grid; place-items: center; padding: 20px; }
  .card { max-width: 520px; padding: 28px; display: grid; gap: 12px; }
  .ico { width: 52px; height: 52px; border-radius: 14px; display: grid; place-items: center; background: var(--err-soft); color: var(--err); }
  p { margin: 0; }
  .small { font-size: 12.5px; }
  .cmds { display: grid; gap: 6px; }
  .cmd { display: flex; justify-content: space-between; padding: 9px 12px; border-radius: 8px; background: var(--bg-2); border: 1px solid var(--line-2); text-align: left; }
  pre { white-space: pre-wrap; font-size: 12px; background: var(--bg-2); padding: 8px; border-radius: 8px; }
  .btn { justify-self: start; }
</style>
