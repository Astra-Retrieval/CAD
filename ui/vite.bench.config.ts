import { defineConfig } from 'vite';

// The render benchmark page. Separate from the product build on purpose: none
// of this ships.
export default defineConfig({
  root: 'bench',
  base: './',
  build: { target: 'es2022', sourcemap: false, outDir: '../dist-bench', emptyOutDir: true },
});
