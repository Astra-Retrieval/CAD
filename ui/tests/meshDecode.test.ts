import { existsSync, readFileSync } from 'node:fs';

import { create, fromBinary } from '@bufbuild/protobuf';
import { describe, expect, it } from 'vitest';

import { ServerMessageSchema } from '../src/api/gen/astra/cad/v1/envelope_pb';
import { BodyMeshSchema, BufferCodec, IndexFormat, PositionFormat } from '../src/api/gen/astra/cad/v1/geometry_pb';
import { decodeBodyMesh, faceAtTriangle, MeshDecodeError, octDecode } from '../src/api/meshDecode';

function u16(values: number[]): Uint8Array {
  const out = new Uint8Array(values.length * 2);
  const dv = new DataView(out.buffer);
  values.forEach((v, i) => {
    dv.setUint16(i * 2, v, true);
  });
  return out;
}
function f32(values: number[]): Uint8Array {
  const out = new Uint8Array(values.length * 4);
  const dv = new DataView(out.buffer);
  values.forEach((v, i) => {
    dv.setFloat32(i * 4, v, true);
  });
  return out;
}

// Two triangles forming a quad in the plane z = 5, as two "faces".
function quad(): ReturnType<typeof create<typeof BodyMeshSchema>> {
  return create(BodyMeshSchema, {
    bodyId: 9n,
    contentHash: 77n,
    lod: 1,
    bounds: { min: { x: -10, y: 0, z: 5 }, max: { x: 10, y: 40, z: 5 } },
    appearance: { colorRgba: 0x11223344 },
    codec: BufferCodec.RAW,
    positionFormat: PositionFormat.QUANTIZED_U16,
    vertexCount: 4,
    positions: u16([0, 0, 0, 65535, 0, 0, 65535, 65535, 0, 0, 65535, 0]),
    normals: new Uint8Array([0, 0, 0, 0, 0, 0, 0, 0]),
    indexFormat: IndexFormat.U16,
    indexCount: 6,
    indices: u16([0, 1, 2, 0, 2, 3]),
    faces: [
      { topoId: 100n, firstIndex: 0, indexCount: 3 },
      { topoId: 101n, firstIndex: 3, indexCount: 3 },
    ],
    edgePointCount: 2,
    edgePositions: f32([-10, 0, 5, 10, 0, 5]),
    edges: [{ topoId: 200n, firstPoint: 0, pointCount: 2 }],
    vertices: [{ topoId: 300n, position: { x: -10, y: 0, z: 5 } }],
  });
}

describe('decodeBodyMesh', () => {
  it('dequantizes positions into the bounding box', () => {
    const d = decodeBodyMesh(quad());
    expect(Array.from(d.positions)).toEqual([-10, 0, 5, 10, 0, 5, 10, 40, 5, -10, 40, 5]);
    expect(Array.from(d.normals.subarray(0, 3))).toEqual([0, 0, 1]);
    expect(Array.from(d.indices)).toEqual([0, 1, 2, 0, 2, 3]);
    expect(d.faces.map((f) => f.topoId)).toEqual([100n, 101n]);
    expect(Array.from(d.edgePositions)).toEqual([-10, 0, 5, 10, 0, 5]);
    expect(d.vertices[0]?.position).toEqual([-10, 0, 5]);
    expect(d.colorRgba).toBe(0x11223344);
  });

  it('maps every triangle to exactly one face', () => {
    const d = decodeBodyMesh(quad());
    expect(faceAtTriangle(d.faces, 0)?.topoId).toBe(100n);
    expect(faceAtTriangle(d.faces, 1)?.topoId).toBe(101n);
    expect(faceAtTriangle(d.faces, 2)).toBeUndefined();
    expect(faceAtTriangle([], 0)).toBeUndefined();
  });

  it('rejects malformed meshes', () => {
    const cases: ((m: ReturnType<typeof quad>) => void)[] = [
      (m) => { m.positions = m.positions.subarray(0, 10); },
      (m) => { m.vertexCount = 5; },
      (m) => { m.indices = u16([0, 1, 9, 0, 2, 3]); },
      (m) => { const f = m.faces[1]; if (f) f.firstIndex = 4; },
      (m) => { m.faces.pop(); },
      (m) => { const e = m.edges[0]; if (e) e.pointCount = 3; },
      (m) => { m.codec = BufferCodec.UNSPECIFIED; },
      (m) => { m.positionFormat = PositionFormat.UNSPECIFIED; },
      (m) => { m.indexFormat = IndexFormat.UNSPECIFIED; },
      (m) => { m.vertexCount = 4_000_000_000; },
      (m) => { delete m.bounds; },
    ];
    for (const mutate of cases) {
      const m = quad();
      mutate(m);
      expect(() => decodeBodyMesh(m)).toThrow(MeshDecodeError);
    }
  });

  it('decodes octahedral normals to unit vectors', () => {
    const out = new Float32Array(3);
    for (const [u, v, expected] of [
      [127, 0, [1, 0, 0]],
      [-127, 0, [-1, 0, 0]],
      [0, 127, [0, 1, 0]],
      [0, 0, [0, 0, 1]],
      [127, 127, [0, 0, -1]],
    ] as const) {
      octDecode(u, v, out, 0);
      expect(out[0]).toBeCloseTo(expected[0], 6);
      expect(out[1]).toBeCloseTo(expected[1], 6);
      expect(out[2]).toBeCloseTo(expected[2], 6);
    }
  });
});

// Cross-language check: bytes produced by the C++ core (zstd-compressed cube,
// 10 x 20 x 30 mm) must decode here to the same geometry.
describe('core fixture', () => {
  const path = new URL('../../tests/fixtures/cube_10x20x30_lod1_zstd.bin', import.meta.url).pathname;
  it.skipIf(!existsSync(path))('decodes the cube produced by the core', () => {
    const message = fromBinary(ServerMessageSchema, new Uint8Array(readFileSync(path)));
    if (message.body.case !== 'meshUpdate') throw new Error('fixture is not a MeshUpdate');
    const body = message.body.value.upserted[0];
    if (!body) throw new Error('fixture has no body');
    expect(body.codec).toBe(BufferCodec.ZSTD);
    const d = decodeBodyMesh(body);
    expect(d.faces).toHaveLength(6);
    expect(d.edges).toHaveLength(12);
    expect(d.vertices).toHaveLength(8);
    expect(d.indices).toHaveLength(36);
    expect(d.positions).toHaveLength(72);
    expect(d.min).toEqual([0, 0, 0]);
    expect(d.max).toEqual([10, 20, 30]);
    // Every vertex of a box lies on a corner; quantization is exact at the extremes.
    for (let i = 0; i < d.positions.length; i++) {
      const hi = d.max[i % 3] ?? 0;
      const p = d.positions[i] ?? -1;
      expect(p === 0 || p === hi).toBe(true);
    }
    // Total triangle area equals the exact surface area, 2200 mm^2.
    let area = 0;
    for (let t = 0; t < d.indices.length; t += 3) {
      const p = (k: number, c: number): number => d.positions[(d.indices[t + k] ?? 0) * 3 + c] ?? 0;
      const e1 = [p(1, 0) - p(0, 0), p(1, 1) - p(0, 1), p(1, 2) - p(0, 2)] as const;
      const e2 = [p(2, 0) - p(0, 0), p(2, 1) - p(0, 1), p(2, 2) - p(0, 2)] as const;
      area += 0.5 * Math.hypot(e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]);
    }
    expect(area).toBeCloseTo(2200, 6);
  });
});
