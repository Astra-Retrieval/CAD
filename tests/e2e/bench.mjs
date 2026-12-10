// Runs the render benchmark page in each installed browser engine and prints
// one JSON line per engine. Serves ui/dist-bench from a throwaway loopback
// server. Usage: node bench.mjs [chromium,firefox,webkit] [triangles]
import { createServer } from 'node:http';
import { readFileSync, existsSync } from 'node:fs';
import { dirname, extname, join, normalize, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { chromium, firefox, webkit } from '@playwright/test';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '../../ui/dist-bench');
if (!existsSync(join(root, 'index.html'))) {
  console.error('bench: build the page first (npm run bench:build in ui/)');
  process.exit(1);
}
const types = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css' };
const server = createServer((req, res) => {
  const path = normalize(new URL(req.url, 'http://x').pathname).replace(/^(\.\.[/\\])+/, '');
  const file = join(root, path === '/' ? 'index.html' : path);
  if (!file.startsWith(root) || !existsSync(file)) { res.writeHead(404).end(); return; }
  res.writeHead(200, { 'Content-Type': types[extname(file)] ?? 'application/octet-stream' }).end(readFileSync(file));
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const url = `http://127.0.0.1:${server.address().port}/`;

const engines = { chromium, firefox, webkit };
const wanted = (process.argv[2] ?? 'chromium').split(',');
const triangles = process.argv[3] ?? '1000000';
let failed = false;
for (const name of wanted) {
  try {
    const browser = await engines[name].launch();
    const page = await browser.newPage({ viewport: { width: 1280, height: 800 } });
    await page.goto(`${url}?triangles=${triangles}`);
    await page.waitForSelector('#result[data-done="true"]', { timeout: 300_000 });
    const result = JSON.parse(await page.textContent('#result'));
    console.log(JSON.stringify({ engine: name, version: browser.version(), ...result }));
    if (result.error) failed = true;
    await browser.close();
  } catch (error) {
    console.log(JSON.stringify({ engine: name, error: String(error).split('\n')[0] }));
    failed = true;
  }
}
server.close();
process.exit(failed ? 1 : 0);
