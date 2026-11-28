import { defineConfig } from 'vite';
import { svelte } from '@sveltejs/vite-plugin-svelte';

// The built bundle is committed under ui/dist and embedded into the daemon at
// CMake time, so building the C++ never needs Node. Keep it to one JS and one
// CSS file with stable names: the embedder and the daemon's router expect them.
export default defineConfig({
  plugins: [svelte()],
  base: './',
  build: {
    outDir: 'dist',
    emptyOutDir: true,
    assetsInlineLimit: 0,
    cssCodeSplit: false,
    modulePreload: false,
    rollupOptions: {
      output: {
        entryFileNames: 'app.js',
        chunkFileNames: 'app-[name].js',
        assetFileNames: 'app.[ext]',
      },
    },
  },
  // Development against a running daemon:
  //   SINODRAGON_URL="$(sinoctl ui --print)" npm run dev
  // The proxy adds the token and drops the dev server's Origin, so only use
  // it on your own machine. `npm run dev -- --mode mock` needs no daemon.
  server: {
    proxy: {
      '/api': {
        target: (process.env.SINODRAGON_URL || 'http://127.0.0.1:54236/').replace(/\/\?.*$/, ''),
        changeOrigin: true,
        configure(proxy) {
          const token = /token=([0-9a-f]+)/.exec(process.env.SINODRAGON_URL || '')?.[1];
          proxy.on('proxyReq', (req) => {
            req.removeHeader('origin');
            req.removeHeader('sec-fetch-site');
            req.removeHeader('cookie');
            if (token) req.setHeader('X-Sinodragon-Token', token);
          });
        },
      },
    },
  },
});
