<script>
  import { icons } from '../lib/icons.js';
  let { name, size = 16, stroke = 1.8, ...rest } = $props();
</script>

<svg {...rest} width={size} height={size} viewBox="0 0 24 24" fill="none" stroke="currentColor"
  stroke-width={stroke} stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">{@html icons[name] || ''}</svg>
