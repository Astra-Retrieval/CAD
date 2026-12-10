// Render benchmark (docs/PLAN_M0_M3.md M0-17, RISKS.md R-06). Not part of the
// product bundle: built separately by `npm run bench:build` into dist-bench.
//
// Builds a synthetic body of about one million triangles (a bumpy sphere split
// into 64 faces, like a moderately complex part), then measures how long each
// frame takes while orbiting. Results go into #result as JSON.
import type { DecodedBodyMesh, TopoRange } from '../src/api/meshDecode';
import { createRenderer } from '../src/render/create';

function syntheticBody(targetTriangles: number): DecodedBodyMesh {
  // A latitude/longitude grid: 2 * rows * cols triangles.
  const cols = Math.round(Math.sqrt(targetTriangles));
  const rows = Math.round(targetTriangles / (2 * cols));
  const vertexCount = (rows + 1) * (cols + 1);
  const positions = new Float32Array(vertexCount * 3);
  const normals = new Float32Array(vertexCount * 3);
  let v = 0;
  for (let r = 0; r <= rows; r++) {
    const polar = (r / rows) * Math.PI;
    for (let c = 0; c <= cols; c++) {
      const azimuth = (c / cols) * 2 * Math.PI;
      const bump = 1 + 0.04 * Math.sin(azimuth * 24) * Math.sin(polar * 18);
      const x = Math.sin(polar) * Math.cos(azimuth);
      const y = Math.sin(polar) * Math.sin(azimuth);
      const z = Math.cos(polar);
      positions.set([x * 50 * bump, y * 50 * bump, z * 50 * bump], v * 3);
      normals.set([x, y, z], v * 3);
      v++;
    }
  }
  const indices = new Uint32Array(rows * cols * 6);
  let i = 0;
  for (let r = 0; r < rows; r++) {
    for (let c = 0; c < cols; c++) {
      const a = r * (cols + 1) + c;
      const b = a + cols + 1;
      indices.set([a, b, a + 1, a + 1, b, b + 1], i);
      i += 6;
    }
  }
  // 64 faces as contiguous index ranges (whole rows each), as the core sends them.
  const faces: TopoRange[] = [];
  const rowsPerFace = Math.ceil(rows / 64);
  for (let r = 0, id = 1n; r < rows; r += rowsPerFace, id++) {
    const count = Math.min(rowsPerFace, rows - r) * cols * 6;
    faces.push({ topoId: id, first: r * cols * 6, count });
  }
  return {
    bodyId: 1n, contentHash: 1n, lod: 2, colorRgba: 0x8aa0b8ff,
    min: [-52, -52, -52], max: [52, 52, 52],
    positions, normals, indices, faces,
    edgePositions: new Float32Array(0), edges: [], vertices: [],
  };
}

function percentile(sorted: number[], p: number): number {
  return sorted[Math.min(sorted.length - 1, Math.floor(sorted.length * p))] ?? 0;
}

async function main(): Promise<void> {
  const out = document.getElementById('result');
  const canvas = document.getElementById('view');
  if (!out || !(canvas instanceof HTMLCanvasElement)) throw new Error('benchmark page is malformed');
  const params = new URLSearchParams(location.search);
  const triangles = Number(params.get('triangles') ?? '1000000');
  const frames = Number(params.get('frames') ?? '120');

  const renderer = createRenderer();
  renderer.attach(canvas);
  renderer.resize(canvas.clientWidth, canvas.clientHeight, 1);
  const t0 = performance.now();
  renderer.upsertBody(syntheticBody(triangles));
  renderer.fitView();
  renderer.renderOnce();
  const uploadMs = performance.now() - t0;

  // Draw one frame per animation frame while orbiting and record the time
  // between presented frames. Timing the draw call alone would be wrong: the
  // browser only queues GPU commands there. A value near the display refresh
  // interval (16.7 ms at 60 Hz) means the frame rate is capped by the display.
  const times: number[] = [];
  const drawTimes: number[] = [];
  let last = await new Promise<number>((resolve) => requestAnimationFrame(resolve));
  for (let f = 0; f < frames + 10; f++) {
    const start = performance.now();
    renderer.orbit(6, 2);
    renderer.renderOnce();
    const drawMs = performance.now() - start;
    const now = await new Promise<number>((resolve) => requestAnimationFrame(resolve));
    if (f >= 10) {
      times.push(now - last);
      drawTimes.push(drawMs);
    }
    last = now;
  }
  drawTimes.sort((x, y) => x - y);
  times.sort((a, b) => a - b);
  const pickStart = performance.now();
  const hits = renderer.pick(canvas.clientWidth / 2, canvas.clientHeight / 2, { faces: true, edges: false, vertices: false });
  const pickMs = performance.now() - pickStart;

  const gl = document.createElement('canvas').getContext('webgl2');
  const info = gl?.getExtension('WEBGL_debug_renderer_info');
  const gpu = gl && info ? String(gl.getParameter(info.UNMASKED_RENDERER_WEBGL)) : 'unknown';
  out.textContent = JSON.stringify({
    triangles: renderer.stats().triangles,
    frames: times.length,
    uploadMs: Math.round(uploadMs),
    medianFrameMs: Number(percentile(times, 0.5).toFixed(2)),
    p95FrameMs: Number(percentile(times, 0.95).toFixed(2)),
    fps: Number((1000 / percentile(times, 0.5)).toFixed(1)),
    medianSubmitMs: Number(percentile(drawTimes, 0.5).toFixed(2)),
    pickMs: Number(pickMs.toFixed(2)),
    pickHits: hits.length,
    gpu,
    viewport: [canvas.clientWidth, canvas.clientHeight],
  });
  out.dataset.done = 'true';
}

main().catch((e: unknown) => {
  const out = document.getElementById('result');
  if (out) {
    out.textContent = JSON.stringify({ error: e instanceof Error ? e.message : String(e) });
    out.dataset.done = 'true';
  }
});
