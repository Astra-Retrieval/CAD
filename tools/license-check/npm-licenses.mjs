#!/usr/bin/env node
// Fails if any npm package in the lockfile (direct or transitive, runtime or
// build-time) carries a licence outside the allowlist of
// THIRD_PARTY_LICENSES.md section 1.
//
// usage: node tools/license-check/npm-licenses.mjs [--dir ui] [--write-notices <file>]
import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const ALLOWED = new Set([
  'MIT', 'MIT-0', 'ISC', 'BSD-2-Clause', 'BSD-3-Clause', '0BSD', 'Apache-2.0', 'BSL-1.0', 'Zlib',
  'Unlicense', 'CC0-1.0', 'BlueOak-1.0.0', 'Python-2.0',
  'CC-BY-4.0', // data and documentation only (for example caniuse-lite)
  'MPL-2.0', // unmodified use only; see THIRD_PARTY_LICENSES.md
]);
// Packages whose metadata is non-standard, reviewed by hand. name -> elected licence.
const REVIEWED = new Map([]);

// Evaluates an SPDX expression: OR needs one allowed side, AND needs both.
function allowed(expr) {
  const tokens = expr.replace(/[()]/g, ' $& ').split(/\s+/).filter(Boolean);
  let pos = 0;
  const atom = () => {
    const t = tokens[pos++];
    if (t === '(') {
      const v = or();
      pos++; // ')'
      return v;
    }
    if (tokens[pos] === 'WITH') pos += 2; // licence exceptions only ever relax terms
    return ALLOWED.has(t);
  };
  const and = () => {
    let v = atom();
    while (tokens[pos] === 'AND') { pos++; v = atom() && v; }
    return v;
  };
  function or() {
    let v = and();
    while (tokens[pos] === 'OR') { pos++; v = and() || v; }
    return v;
  }
  const result = or();
  return pos === tokens.length && result;
}

const args = process.argv.slice(2);
const opt = (name, fallback) => (args.includes(name) ? args[args.indexOf(name) + 1] : fallback);
const root = resolve(dirname(fileURLToPath(import.meta.url)), '../..');
const dir = resolve(root, opt('--dir', 'ui'));
const lock = JSON.parse(readFileSync(join(dir, 'package-lock.json'), 'utf8'));

const bad = [];
const rows = [];
for (const [path, entry] of Object.entries(lock.packages)) {
  if (path === '') continue;
  const manifestPath = join(dir, path, 'package.json');
  if (!existsSync(manifestPath)) {
    if (entry.optional) continue; // platform-specific binary not installed on this OS
    bad.push(`${path}: not installed, cannot verify`);
    continue;
  }
  const manifest = JSON.parse(readFileSync(manifestPath, 'utf8'));
  const name = manifest.name ?? path;
  let licence = REVIEWED.get(name) ?? manifest.license;
  if (licence && typeof licence === 'object') licence = licence.type;
  if (typeof licence !== 'string' || licence.length === 0) {
    bad.push(`${name}@${manifest.version}: no licence declared`);
    continue;
  }
  rows.push({ name, version: manifest.version, licence, dev: Boolean(entry.dev) });
  if (!allowed(licence)) bad.push(`${name}@${manifest.version}: ${licence}`);
}

rows.sort((a, b) => a.name.localeCompare(b.name) || a.version.localeCompare(b.version));
const out = opt('--write-notices', null);
if (out) {
  const shipped = rows.filter((r) => !r.dev);
  writeFileSync(resolve(out), shipped.map((r) => `${r.name} ${r.version} — ${r.licence}`).join('\n') + '\n');
}

const counts = {};
for (const r of rows) counts[r.licence] = (counts[r.licence] ?? 0) + 1;
console.log(`npm licence check: ${rows.length} packages (${rows.filter((r) => !r.dev).length} shipped)`);
for (const [l, n] of Object.entries(counts).sort((a, b) => b[1] - a[1])) console.log(`  ${String(n).padStart(4)}  ${l}`);
if (bad.length > 0) {
  console.error(`\nDISALLOWED OR UNVERIFIABLE LICENCES (${bad.length}):`);
  for (const b of bad) console.error(`  ${b}`);
  process.exit(1);
}
console.log('OK: every package is on the allowlist.');
