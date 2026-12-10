import { useCallback, useEffect, useRef, useState } from 'react';

import type { ConnectionInfo } from './api/connection';
import { Connection } from './api/connection';
import { CoreMode } from './api/gen/astra/cad/v1/session_pb';
import type { DecodedBodyMesh } from './api/meshDecode';
import { decodeBodyMesh } from './api/meshDecode';
import { browserConnectionInfo, desktopConnectionInfo, isDesktop } from './platform';
import type { TopoKey } from './render/Renderer';
import { Viewport } from './shell/Viewport';

type Phase =
  | { kind: 'starting' }
  | { kind: 'needToken'; error: string | null }
  | { kind: 'connecting' }
  | { kind: 'ready'; mode: string; core: string; kernel: string }
  | { kind: 'failed'; error: string };

function message(e: unknown): string {
  return e instanceof Error ? e.message : 'An unexpected error occurred.';
}

export function App(): React.JSX.Element {
  const [phase, setPhase] = useState<Phase>({ kind: 'starting' });
  const [bodies, setBodies] = useState<readonly DecodedBodyMesh[]>([]);
  const [hover, setHover] = useState<TopoKey | null>(null);
  const [token, setToken] = useState('');
  const started = useRef(false);

  const open = useCallback(async (info: ConnectionInfo): Promise<void> => {
    setPhase({ kind: 'connecting' });
    const connection = new Connection();
    const ack = await connection.connect(info);
    connection.onStateChange((s) => {
      if (s === 'closed') setPhase({ kind: 'failed', error: 'The connection to the CAD core was closed.' });
    });
    // Coarse level of detail first, then the standard one (ARCHITECTURE.md 12.4).
    for (const lod of [0, 1]) {
      const update = await connection.requestScene('builtin:cube', lod);
      setBodies(update.upserted.map(decodeBodyMesh));
    }
    setPhase({
      kind: 'ready',
      mode: ack.mode === CoreMode.SERVER ? 'server' : 'desktop',
      core: ack.coreVersion,
      kernel: ack.kernelVersion,
    });
  }, []);

  useEffect(() => {
    if (started.current) return;
    started.current = true;
    if (!isDesktop()) {
      setPhase({ kind: 'needToken', error: null });
      return;
    }
    desktopConnectionInfo()
      .then((info) => {
        if (!info) throw new Error('The desktop shell is not available.');
        return open(info);
      })
      .catch((e: unknown) => {
        setPhase({ kind: 'failed', error: message(e) });
      });
  }, [open]);

  const submit = (e: React.SyntheticEvent): void => {
    e.preventDefault();
    const info = browserConnectionInfo(token);
    if (!info) {
      setPhase({ kind: 'needToken', error: 'The access token must be 64 hexadecimal characters.' });
      return;
    }
    setToken('');
    open(info).catch((err: unknown) => {
      setPhase({ kind: 'needToken', error: message(err) });
    });
  };

  return (
    <div className="app">
      <header className="titlebar">
        <span className="name">Astra CAD</span>
        <span className="mode" data-testid="mode">
          {phase.kind === 'ready' ? `${phase.mode} · core ${phase.core} · OCCT ${phase.kernel}` : ''}
        </span>
      </header>
      <main className="viewport">
        <Viewport bodies={bodies} onHover={setHover} />
        {phase.kind === 'needToken' && (
          <div className="overlay">
            <form className="card" onSubmit={submit}>
              <h1>Connect to the CAD core</h1>
              <p>Enter the access token your administrator configured for this server.</p>
              <label htmlFor="token">Access token</label>
              <input
                id="token"
                type="password"
                autoComplete="off"
                spellCheck={false}
                value={token}
                onChange={(e) => {
                  setToken(e.target.value);
                }}
              />
              <button type="submit">Connect</button>
              {phase.error && (
                <div className="error" role="alert">
                  {phase.error}
                </div>
              )}
            </form>
          </div>
        )}
      </main>
      <footer className="statusbar">
        <span data-testid="status" className={phase.kind === 'failed' ? 'error' : undefined}>
          {phase.kind === 'ready' && 'Ready'}
          {phase.kind === 'starting' && 'Starting…'}
          {phase.kind === 'connecting' && 'Connecting…'}
          {phase.kind === 'needToken' && 'Not connected'}
          {phase.kind === 'failed' && phase.error}
        </span>
        <span data-testid="hover">{hover ? `${hover.kind} ${hover.topoId}` : ''}</span>
      </footer>
    </div>
  );
}
