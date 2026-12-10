// The only place that knows whether the UI runs in the desktop shell or in a
// browser. Feature code never branches on platform.
import type { ConnectionInfo } from '../api/connection';
import { parseTokenHex } from '../api/connection';

interface TauriInternals {
  invoke(command: string, args?: Record<string, unknown>): Promise<unknown>;
}

function tauri(): TauriInternals | null {
  const t = (globalThis as { __TAURI_INTERNALS__?: TauriInternals }).__TAURI_INTERNALS__;
  return t ?? null;
}

export function isDesktop(): boolean {
  return tauri() !== null;
}

// Desktop: the shell hands over the sidecar's port and per-session token.
// Returns null in a browser, where the user supplies an access token.
export async function desktopConnectionInfo(): Promise<ConnectionInfo | null> {
  const t = tauri();
  if (!t) return null;
  const raw = await t.invoke('connection_info');
  const info = raw as { port?: unknown; token?: unknown };
  if (typeof info.port !== 'number' || typeof info.token !== 'string') {
    throw new Error('The desktop shell did not provide connection details.');
  }
  const token = parseTokenHex(info.token);
  if (!token || !Number.isInteger(info.port) || info.port < 1 || info.port > 65535) {
    throw new Error('The desktop shell provided invalid connection details.');
  }
  return { url: `ws://127.0.0.1:${info.port}/ws`, token, clientKind: 'desktop' };
}

// Browser: same origin as the page, so the server's CSP (connect-src 'self')
// and Origin check both hold.
export function browserConnectionInfo(tokenHex: string): ConnectionInfo | null {
  const token = parseTokenHex(tokenHex);
  if (!token) return null;
  const scheme = location.protocol === 'https:' ? 'wss:' : 'ws:';
  return { url: `${scheme}//${location.host}/ws`, token, clientKind: 'browser' };
}
