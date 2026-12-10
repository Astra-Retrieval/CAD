// Decodes the wire mesh format of ARCHITECTURE.md section 12 into typed arrays.
import { decompress } from 'fzstd';

import type { BodyMesh } from './gen/astra/cad/v1/geometry_pb';
import { BufferCodec, IndexFormat, PositionFormat } from './gen/astra/cad/v1/geometry_pb';

export interface TopoRange {
  readonly topoId: bigint;
  readonly first: number;
  readonly count: number;
}

export interface DecodedBodyMesh {
  readonly bodyId: bigint;
  readonly contentHash: bigint;
  readonly lod: number;
  readonly colorRgba: number;
  readonly min: readonly [number, number, number];
  readonly max: readonly [number, number, number];
  readonly positions: Float32Array; // xyz per vertex
  readonly normals: Float32Array; // unit xyz per vertex
  readonly indices: Uint32Array; // triangles, contiguous per face
  readonly faces: readonly TopoRange[]; // ranges into `indices`, ascending
  readonly edgePositions: Float32Array; // xyz per point
  readonly edges: readonly TopoRange[]; // ranges of points
  readonly vertices: readonly { topoId: bigint; position: readonly [number, number, number] }[];
}

export class MeshDecodeError extends Error {}

const MAX_VERTICES = 50_000_000;

function unpack(data: Uint8Array, codec: BufferCodec, expected: number, what: string): Uint8Array {
  let out: Uint8Array;
  if (codec === BufferCodec.RAW) out = data;
  else if (codec === BufferCodec.ZSTD) out = decompress(data, new Uint8Array(expected));
  else throw new MeshDecodeError(`unsupported codec for ${what}`);
  if (out.byteLength !== expected) throw new MeshDecodeError(`${what}: expected ${expected} bytes, got ${out.byteLength}`);
  return out;
}

function view(bytes: Uint8Array): DataView {
  return new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
}

export function octDecode(u: number, v: number, out: Float32Array, at: number): void {
  let x = u / 127;
  let y = v / 127;
  const z = 1 - Math.abs(x) - Math.abs(y);
  if (z < 0) {
    const ox = (1 - Math.abs(y)) * (x >= 0 ? 1 : -1);
    const oy = (1 - Math.abs(x)) * (y >= 0 ? 1 : -1);
    x = ox;
    y = oy;
  }
  const len = Math.hypot(x, y, z);
  out[at] = x / len;
  out[at + 1] = y / len;
  out[at + 2] = z / len;
}

export function decodeBodyMesh(m: BodyMesh): DecodedBodyMesh {
  const vc = m.vertexCount;
  if (vc > MAX_VERTICES || m.indexCount > MAX_VERTICES * 3 || m.edgePointCount > MAX_VERTICES) {
    throw new MeshDecodeError('mesh exceeds size limits');
  }
  const b = m.bounds;
  if (!b?.min || !b.max) throw new MeshDecodeError('mesh has no bounds');
  const min: [number, number, number] = [b.min.x, b.min.y, b.min.z];
  const max: [number, number, number] = [b.max.x, b.max.y, b.max.z];

  const positions = new Float32Array(vc * 3);
  if (m.positionFormat === PositionFormat.QUANTIZED_U16) {
    const dv = view(unpack(m.positions, m.codec, vc * 6, 'positions'));
    for (let i = 0; i < vc * 3; i++) {
      const axis = i % 3;
      const lo = min[axis] ?? 0;
      const hi = max[axis] ?? 0;
      positions[i] = lo + (dv.getUint16(i * 2, true) / 65535) * (hi - lo);
    }
  } else if (m.positionFormat === PositionFormat.FLOAT32) {
    const dv = view(unpack(m.positions, m.codec, vc * 12, 'positions'));
    for (let i = 0; i < vc * 3; i++) positions[i] = dv.getFloat32(i * 4, true);
  } else {
    throw new MeshDecodeError('unsupported position format');
  }

  const normals = new Float32Array(vc * 3);
  const nv = view(unpack(m.normals, m.codec, vc * 2, 'normals'));
  for (let i = 0; i < vc; i++) octDecode(nv.getInt8(i * 2), nv.getInt8(i * 2 + 1), normals, i * 3);

  const indices = new Uint32Array(m.indexCount);
  if (m.indexFormat === IndexFormat.U16) {
    const dv = view(unpack(m.indices, m.codec, m.indexCount * 2, 'indices'));
    for (let i = 0; i < m.indexCount; i++) indices[i] = dv.getUint16(i * 2, true);
  } else if (m.indexFormat === IndexFormat.U32) {
    const dv = view(unpack(m.indices, m.codec, m.indexCount * 4, 'indices'));
    for (let i = 0; i < m.indexCount; i++) indices[i] = dv.getUint32(i * 4, true);
  } else {
    throw new MeshDecodeError('unsupported index format');
  }
  for (const idx of indices) if (idx >= vc) throw new MeshDecodeError('index out of range');

  const edgePositions = new Float32Array(m.edgePointCount * 3);
  const ev = view(unpack(m.edgePositions, m.codec, m.edgePointCount * 12, 'edge positions'));
  for (let i = 0; i < m.edgePointCount * 3; i++) edgePositions[i] = ev.getFloat32(i * 4, true);

  let next = 0;
  const faces = m.faces.map((f) => {
    if (f.firstIndex !== next || f.indexCount % 3 !== 0) throw new MeshDecodeError('face ranges are not contiguous');
    next += f.indexCount;
    return { topoId: f.topoId, first: f.firstIndex, count: f.indexCount };
  });
  if (next !== m.indexCount) throw new MeshDecodeError('face ranges do not cover the index buffer');
  const edges = m.edges.map((e) => {
    if (e.firstPoint + e.pointCount > m.edgePointCount) throw new MeshDecodeError('edge range out of bounds');
    return { topoId: e.topoId, first: e.firstPoint, count: e.pointCount };
  });
  const vertices = m.vertices.map((v) => ({
    topoId: v.topoId,
    position: [v.position?.x ?? 0, v.position?.y ?? 0, v.position?.z ?? 0] as const,
  }));

  return {
    bodyId: m.bodyId,
    contentHash: m.contentHash,
    lod: m.lod,
    colorRgba: m.appearance?.colorRgba ?? 0x8fa3b8ff,
    min,
    max,
    positions,
    normals,
    indices,
    faces,
    edgePositions,
    edges,
    vertices,
  };
}

// Maps a triangle index (as returned by a ray cast) to the face that owns it.
export function faceAtTriangle(faces: readonly TopoRange[], triangle: number): TopoRange | undefined {
  const index = triangle * 3;
  let lo = 0;
  let hi = faces.length - 1;
  while (lo <= hi) {
    const mid = (lo + hi) >> 1;
    const f = faces[mid];
    if (!f) return undefined;
    if (index < f.first) hi = mid - 1;
    else if (index >= f.first + f.count) lo = mid + 1;
    else return f;
  }
  return undefined;
}
