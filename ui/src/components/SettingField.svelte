<script>
  // One daemon-wide setting from the schema the daemon sends, saved to
  // profiles.d/ui.settings.toml. Shows when a change takes effect.
  import ParamControl from './ParamControl.svelte';
  import { app, edit } from '../lib/state.svelte.js';
  import { errorsAt } from '../lib/validate.js';

  let { section, name, onchange = null, placeholder = '' } = $props();

  const spec = $derived(app.settingsSchema.find((s) => s.section === section && s.key === name));
  const p = $derived(spec ? { ...spec, custom: spec.open ? 'color' : undefined, placeholder } : null);
  const value = $derived(app.draft[section]?.[name]);
  const WHEN = { live: 'applies at once', reload: 'applies on save', restart: 'after a daemon restart' };

  function set(v, coalesce) {
    const next = v === undefined ? spec.default : v;
    edit((d) => { d[section] = d[section] || {}; d[section][name] = next; }, { key: coalesce ? `${section}.${name}` : null });
    onchange?.(next);
  }
</script>

{#if p}
  <div class="field">
    <ParamControl {p} {value} has={value !== undefined} {set} errors={errorsAt(app.errors, `${section}.${name}`)} />
    <span class="when {spec.applies}">{WHEN[spec.applies] ?? ''}</span>
  </div>
{/if}

<style>
  .field { position: relative; }
  .when { position: absolute; right: 12px; bottom: 4px; font-size: 10.5px; color: var(--text-3); pointer-events: none; }
  .when.restart { color: var(--warn); }
</style>
