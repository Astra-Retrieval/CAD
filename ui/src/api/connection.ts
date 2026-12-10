// The single channel between a thin client and the CAD core: protobuf messages
// in binary WebSocket frames. Used identically by the desktop app and browsers.
import type { MessageInitShape } from '@bufbuild/protobuf';
import { create, fromBinary, toBinary } from '@bufbuild/protobuf';

import type { ServerMessage } from './gen/astra/cad/v1/envelope_pb';
import { ClientMessageSchema, Error_Code, ServerMessageSchema } from './gen/astra/cad/v1/envelope_pb';
import type { MeshUpdate } from './gen/astra/cad/v1/geometry_pb';
import type { HelloAck } from './gen/astra/cad/v1/session_pb';
import { ClientKind, MeshCodec } from './gen/astra/cad/v1/session_pb';

export const PROTOCOL_MAJOR = 1;
export const PROTOCOL_MINOR = 0;

export type ConnectionState = 'idle' | 'connecting' | 'authenticating' | 'ready' | 'closed';

export interface ConnectionInfo {
  readonly url: string; // ws://127.0.0.1:<port>/ws (desktop) or wss://<host>/ws (browser)
  readonly token: Uint8Array; // 32 bytes
  readonly clientKind: 'desktop' | 'browser';
}

// The subset of WebSocket the connection needs; lets tests supply a fake.
export interface SocketLike {
  binaryType: string;
  onopen: (() => void) | null;
  onmessage: ((ev: { data: unknown }) => void) | null;
  onclose: (() => void) | null;
  onerror: (() => void) | null;
  send(data: Uint8Array): void;
  close(): void;
}
export type SocketFactory = (url: string) => SocketLike;

export class CoreError extends Error {
  constructor(
    readonly code: Error_Code,
    message: string,
  ) {
    super(message);
  }
}

interface Pending {
  resolve: (m: ServerMessage) => void;
  reject: (e: Error) => void;
}

type ClientBody = NonNullable<MessageInitShape<typeof ClientMessageSchema>['body']>;

export class Connection {
  private socket: SocketLike | null = null;
  private stateValue: ConnectionState = 'idle';
  private nextId = 1n;
  private readonly pending = new Map<bigint, Pending>();
  private ackValue: HelloAck | null = null;
  private readonly listeners = new Set<(s: ConnectionState) => void>();

  constructor(private readonly factory: SocketFactory = (url) => new WebSocket(url) as unknown as SocketLike) {}

  get state(): ConnectionState {
    return this.stateValue;
  }
  get ack(): HelloAck | null {
    return this.ackValue;
  }

  onStateChange(listener: (s: ConnectionState) => void): () => void {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  // Opens the socket and performs the Hello handshake. Rejects with a
  // user-presentable message if the core refuses the connection.
  connect(info: ConnectionInfo): Promise<HelloAck> {
    if (this.stateValue !== 'idle') return Promise.reject(new Error('The connection is already in use.'));
    if (info.token.byteLength !== 32) return Promise.reject(new Error('The access token is not valid.'));
    this.setState('connecting');
    return new Promise<HelloAck>((resolve, reject) => {
      let settled = false;
      const failOnce = (e: Error): void => {
        if (!settled) {
          settled = true;
          reject(e);
        }
      };
      const socket = this.factory(info.url);
      this.socket = socket;
      socket.binaryType = 'arraybuffer';
      socket.onopen = () => {
        this.setState('authenticating');
        this.request({
          case: 'hello',
          value: {
            protocolMajor: PROTOCOL_MAJOR,
            protocolMinor: PROTOCOL_MINOR,
            clientKind: info.clientKind === 'desktop' ? ClientKind.DESKTOP : ClientKind.BROWSER,
            token: info.token,
            codecs: [MeshCodec.ZSTD, MeshCodec.RAW],
          },
        }).then((reply) => {
          if (reply.body.case !== 'helloAck') {
            failOnce(new Error('The CAD core sent an unexpected reply.'));
            this.close();
            return;
          }
          this.ackValue = reply.body.value;
          this.setState('ready');
          settled = true;
          resolve(reply.body.value);
        }, failOnce);
      };
      socket.onmessage = (ev) => {
        this.onFrame(ev.data);
      };
      socket.onerror = () => {
        failOnce(new Error('Could not reach the CAD core.'));
      };
      socket.onclose = () => {
        this.socket = null;
        this.setState('closed');
        const error = new Error('The connection to the CAD core was closed.');
        for (const p of this.pending.values()) p.reject(error);
        this.pending.clear();
        failOnce(error);
      };
    });
  }

  async requestScene(scene: string, lod: number): Promise<MeshUpdate> {
    const reply = await this.request({ case: 'requestScene', value: { scene, lod } });
    if (reply.body.case !== 'meshUpdate') throw new Error('The CAD core sent an unexpected reply.');
    return reply.body.value;
  }

  async ping(nonce: bigint): Promise<bigint> {
    const reply = await this.request({ case: 'ping', value: { nonce } });
    if (reply.body.case !== 'pong') throw new Error('The CAD core sent an unexpected reply.');
    return reply.body.value.nonce;
  }

  close(): void {
    this.socket?.close();
  }

  private request(body: ClientBody): Promise<ServerMessage> {
    const socket = this.socket;
    if (!socket || (this.stateValue !== 'ready' && this.stateValue !== 'authenticating')) {
      return Promise.reject(new Error('Not connected to the CAD core.'));
    }
    const requestId = this.nextId++;
    const message = create(ClientMessageSchema, { requestId, body });
    return new Promise<ServerMessage>((resolve, reject) => {
      this.pending.set(requestId, { resolve, reject });
      socket.send(toBinary(ClientMessageSchema, message));
    });
  }

  private onFrame(data: unknown): void {
    if (!(data instanceof ArrayBuffer)) {
      this.close(); // the protocol is binary only
      return;
    }
    let message: ServerMessage;
    try {
      message = fromBinary(ServerMessageSchema, new Uint8Array(data));
    } catch {
      this.close();
      return;
    }
    const waiter = this.pending.get(message.requestId);
    if (!waiter) return; // unsolicited pushes are handled from M1 on
    this.pending.delete(message.requestId);
    if (message.body.case === 'error') {
      waiter.reject(new CoreError(message.body.value.code, message.body.value.message || 'The request failed.'));
    } else {
      waiter.resolve(message);
    }
  }

  private setState(s: ConnectionState): void {
    if (this.stateValue === s) return;
    this.stateValue = s;
    for (const l of this.listeners) l(s);
  }
}

// Parses a 64-character hexadecimal token. Returns null if it is malformed.
export function parseTokenHex(hex: string): Uint8Array | null {
  const t = hex.trim();
  if (!/^[0-9a-fA-F]{64}$/.test(t)) return null;
  const out = new Uint8Array(32);
  for (let i = 0; i < 32; i++) out[i] = parseInt(t.slice(i * 2, i * 2 + 2), 16);
  return out;
}
