import { create, fromBinary, toBinary } from '@bufbuild/protobuf';
import { describe, expect, it } from 'vitest';

import type { SocketLike } from '../src/api/connection';
import { Connection, CoreError, parseTokenHex } from '../src/api/connection';
import { ClientMessageSchema, Error_Code, ServerMessageSchema } from '../src/api/gen/astra/cad/v1/envelope_pb';
import type { ClientMessage } from '../src/api/gen/astra/cad/v1/envelope_pb';
import { MeshCodec } from '../src/api/gen/astra/cad/v1/session_pb';

class FakeSocket implements SocketLike {
  binaryType = '';
  onopen: (() => void) | null = null;
  onmessage: ((ev: { data: unknown }) => void) | null = null;
  onclose: (() => void) | null = null;
  onerror: (() => void) | null = null;
  sent: ClientMessage[] = [];
  closed = false;
  send(data: Uint8Array): void {
    this.sent.push(fromBinary(ClientMessageSchema, data));
  }
  close(): void {
    if (this.closed) return;
    this.closed = true;
    this.onclose?.();
  }
  reply(init: Parameters<typeof create<typeof ServerMessageSchema>>[1]): void {
    const bytes = toBinary(ServerMessageSchema, create(ServerMessageSchema, init));
    this.onmessage?.({ data: bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength) });
  }
}

const token = new Uint8Array(32).fill(7);
const info = { url: 'ws://127.0.0.1:1/ws', token, clientKind: 'desktop' as const };

function setup(): { socket: FakeSocket; connection: Connection; states: string[] } {
  const socket = new FakeSocket();
  const connection = new Connection(() => socket);
  const states: string[] = [];
  connection.onStateChange((s) => states.push(s));
  return { socket, connection, states };
}

describe('Connection', () => {
  it('sends Hello first and becomes ready on HelloAck', async () => {
    const { socket, connection, states } = setup();
    const done = connection.connect(info);
    expect(socket.binaryType).toBe('arraybuffer');
    socket.onopen?.();
    const hello = socket.sent[0];
    expect(hello?.body.case).toBe('hello');
    if (hello?.body.case !== 'hello') throw new Error('unreachable');
    expect(hello.body.value.token).toEqual(token);
    expect(hello.body.value.protocolMajor).toBe(1);
    expect(hello.body.value.codecs).toEqual([MeshCodec.ZSTD, MeshCodec.RAW]);
    socket.reply({ requestId: hello.requestId, body: { case: 'helloAck', value: { protocolMajor: 1, sessionId: 'abc' } } });
    const ack = await done;
    expect(ack.sessionId).toBe('abc');
    expect(connection.state).toBe('ready');
    expect(states).toEqual(['connecting', 'authenticating', 'ready']);
  });

  it('rejects with the core message when authentication fails', async () => {
    const { socket, connection } = setup();
    const done = connection.connect(info);
    socket.onopen?.();
    socket.reply({
      requestId: socket.sent[0]?.requestId ?? 0n,
      body: { case: 'error', value: { code: Error_Code.UNAUTHENTICATED, message: 'Not authenticated.' } },
    });
    await expect(done).rejects.toThrow('Not authenticated.');
    await expect(done).rejects.toBeInstanceOf(CoreError);
    expect(connection.state).not.toBe('ready');
  });

  it('correlates replies by request id and rejects pending requests on close', async () => {
    const { socket, connection } = setup();
    const done = connection.connect(info);
    socket.onopen?.();
    socket.reply({ requestId: socket.sent[0]?.requestId ?? 0n, body: { case: 'helloAck', value: {} } });
    await done;
    const a = connection.ping(1n);
    const b = connection.ping(2n);
    const [ma, mb] = [socket.sent[1], socket.sent[2]];
    socket.reply({ requestId: mb?.requestId ?? 0n, body: { case: 'pong', value: { nonce: 2n } } });
    socket.reply({ requestId: ma?.requestId ?? 0n, body: { case: 'pong', value: { nonce: 1n } } });
    expect(await a).toBe(1n);
    expect(await b).toBe(2n);
    const c = connection.requestScene('builtin:cube', 0);
    socket.close();
    await expect(c).rejects.toThrow('closed');
    expect(connection.state).toBe('closed');
    await expect(connection.ping(3n)).rejects.toThrow('Not connected');
  });

  it('closes on text frames and undecodable frames', async () => {
    for (const data of ['text', new Uint8Array([0xff, 0xff, 0xff, 0xff]).buffer]) {
      const { socket, connection } = setup();
      const done = connection.connect(info);
      socket.onopen?.();
      socket.onmessage?.({ data });
      await expect(done).rejects.toThrow();
      expect(socket.closed).toBe(true);
    }
  });

  it('refuses malformed tokens and reuse', async () => {
    const { connection } = setup();
    await expect(connection.connect({ ...info, token: new Uint8Array(5) })).rejects.toThrow('token');
    const second = setup();
    void second.connection.connect(info).catch(() => undefined);
    await expect(second.connection.connect(info)).rejects.toThrow('already');
  });
});

describe('parseTokenHex', () => {
  it('accepts exactly 64 hex characters', () => {
    expect(parseTokenHex('ab'.repeat(32))).toEqual(new Uint8Array(32).fill(0xab));
    expect(parseTokenHex(`  ${'AB'.repeat(32)}\n`)).toEqual(new Uint8Array(32).fill(0xab));
    for (const bad of ['', 'ab'.repeat(31), 'ab'.repeat(33), 'zz'.repeat(32), `${'ab'.repeat(31)}a `]) {
      expect(parseTokenHex(bad)).toBeNull();
    }
  });
});
