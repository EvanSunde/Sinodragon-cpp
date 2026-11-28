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
  server: {
    proxy: {
      '/api': { target: process.env.SINODRAGON_UI || 'http://127.0.0.1:54236', changeOrigin: false },
    },
  },
});
