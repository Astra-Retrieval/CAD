import react from '@vitejs/plugin-react';
import { defineConfig } from 'vitest/config';

// One bundle for the desktop webview and the browser. No source maps in
// production, no inlined assets (the CSP forbids inline scripts and styles),
// and relative asset URLs so the same files work under tauri:// and https://.
export default defineConfig({
  base: './',
  plugins: [react()],
  build: {
    target: 'es2022',
    sourcemap: false,
    assetsInlineLimit: 0,
    cssCodeSplit: false,
    modulePreload: { polyfill: false },
    outDir: 'dist',
    emptyOutDir: true,
  },
  server: { port: 5173, strictPort: true },
  test: { environment: 'node', include: ['tests/**/*.test.ts'] },
});
