// Production-bundle gate: no inline code, no source maps, and no reference to
// any third-party origin (SECURITY.md sections 8 and 12).
import { readdirSync, readFileSync, statSync } from 'node:fs';
import { join } from 'node:path';

const dist = new URL('../dist/', import.meta.url).pathname;
// Hosts that may appear as inert strings (XML namespaces, error-message links).
// None of them is ever fetched; the CSP would block it regardless.
const INERT = new Set(['www.w3.org', 'react.dev']);
const problems = [];

function walk(dir) {
  for (const name of readdirSync(dir)) {
    const p = join(dir, name);
    if (statSync(p).isDirectory()) walk(p);
    else check(p);
  }
}

function check(file) {
  const rel = file.slice(dist.length);
  if (file.endsWith('.map')) problems.push(`${rel}: source maps must not ship`);
  if (!/\.(html|js|css)$/.test(file)) return;
  const text = readFileSync(file, 'utf8');
  if (file.endsWith('.html')) {
    if (/<script(?![^>]*\bsrc=)[^>]*>/i.test(text)) problems.push(`${rel}: inline <script>`);
    if (/<style[\s>]/i.test(text)) problems.push(`${rel}: inline <style>`);
    if (/\son[a-z]+\s*=/i.test(text)) problems.push(`${rel}: inline event handler`);
    if (/\sstyle\s*=/i.test(text)) problems.push(`${rel}: inline style attribute`);
    if (/(src|href)\s*=\s*["']?(https?:)?\/\//i.test(text)) problems.push(`${rel}: external resource`);
  }
  if (/sourceMappingURL=/.test(text)) problems.push(`${rel}: sourceMappingURL reference`);
  for (const m of text.matchAll(/\b(?:https?|wss?):\/\/([a-z0-9.-]+)/gi)) {
    const host = m[1].toLowerCase();
    if (!INERT.has(host) && host !== '127.0.0.1') problems.push(`${rel}: reference to ${host}`);
  }
}

walk(dist);
if (problems.length > 0) {
  console.error('Bundle check FAILED:');
  for (const p of new Set(problems)) console.error(`  ${p}`);
  process.exit(1);
}
console.log('Bundle check OK: no inline code, no source maps, no third-party origins.');
