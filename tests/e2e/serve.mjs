// Starts the real core in server mode over TLS for the browser tests.
// Generates a throwaway self-signed certificate and a random access token
// under build/e2e (never committed), then execs nothing else: the core
// serves both the UI bundle and the WebSocket API, exactly as in production.
import { spawn, execFileSync } from 'node:child_process';
import { randomBytes } from 'node:crypto';
import { mkdirSync, writeFileSync, existsSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '../..');
const work = resolve(root, 'build/e2e');
const core = process.env.ASTRA_CORE ?? resolve(root, 'build/dist-core/astracad-core');
const ui = resolve(root, 'ui/dist');
const port = process.env.ASTRA_E2E_PORT ?? '47443';

for (const [what, path] of [['core binary', core], ['UI bundle', resolve(ui, 'index.html')]]) {
  if (!existsSync(path)) {
    console.error(`e2e: the ${what} is missing at ${path}; build it first.`);
    process.exit(1);
  }
}

mkdirSync(work, { recursive: true });
const cert = resolve(work, 'cert.pem');
const key = resolve(work, 'key.pem');
execFileSync('openssl', [
  'req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:prime256v1', '-nodes',
  '-keyout', key, '-out', cert, '-days', '2', '-subj', '/CN=127.0.0.1',
  '-addext', 'subjectAltName=IP:127.0.0.1,DNS:localhost',
], { stdio: 'ignore' });

const tokenFile = resolve(work, 'token');
writeFileSync(tokenFile, randomBytes(32).toString('hex') + '\n', { mode: 0o600 });

const child = spawn(core, [
  'server', '--bind', '127.0.0.1', '--port', port, '--token-file', tokenFile,
  '--static-dir', ui, '--tls-cert', cert, '--tls-key', key,
], { stdio: ['ignore', 'inherit', 'inherit'] });

const stop = () => child.kill('SIGTERM');
process.on('SIGTERM', stop);
process.on('SIGINT', stop);
child.on('exit', (code) => process.exit(code ?? 1));
