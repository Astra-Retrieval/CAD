// WebGL2 implementation of the Renderer interface, built on three.js.
import * as THREE from 'three';

import type { DecodedBodyMesh, TopoRange } from '../api/meshDecode';
import { faceAtTriangle } from '../api/meshDecode';
import { cameraPosition, fitDistance, orbitCamera, standardView, zoomCamera } from './camera';
import type {
  CameraState,
  DisplayMode,
  PickFilter,
  PickHit,
  Renderer,
  RendererStats,
  StandardView,
  TopoKey,
} from './Renderer';

const FOV_DEGREES = 35;
const PICK_TOLERANCE_PX = 6;
const PRE_COLOR = 0xffb347;
const SELECT_COLOR = 0x4da3ff;

interface Body {
  readonly mesh: DecodedBodyMesh;
  readonly surface: THREE.Mesh<THREE.BufferGeometry, THREE.MeshStandardMaterial>;
  readonly lines: THREE.LineSegments<THREE.BufferGeometry, THREE.LineBasicMaterial>;
  // For each line segment, the index into mesh.edges of the edge it belongs to.
  readonly segmentEdge: Uint32Array;
}

export class ThreeWebGL2Renderer implements Renderer {
  private gl: THREE.WebGLRenderer | null = null;
  private canvas: HTMLCanvasElement | null = null;
  private readonly scene = new THREE.Scene();
  private readonly camera = new THREE.PerspectiveCamera(FOV_DEGREES, 1, 0.1, 1000);
  private readonly headlight = new THREE.DirectionalLight(0xffffff, 2.2);
  private readonly highlights = new THREE.Group();
  private readonly bodies = new Map<bigint, Body>();
  private readonly raycaster = new THREE.Raycaster();
  private cam: CameraState = { target: [0, 0, 0], distance: 100, ...standardView('iso') };
  private mode: DisplayMode = 'shadedEdges';
  private width = 1;
  private height = 1;
  private frame = 0;
  private frames = 0;
  private disposed = false;

  constructor() {
    this.scene.background = new THREE.Color(0x15181d);
    this.camera.up.set(0, 0, 1);
    this.scene.add(new THREE.HemisphereLight(0xffffff, 0x30353d, 1.1));
    this.scene.add(this.camera);
    this.camera.add(this.headlight);
    this.headlight.position.set(0.4, 0.6, 1);
    this.scene.add(this.highlights);
  }

  attach(canvas: HTMLCanvasElement): void {
    this.canvas = canvas;
    this.gl = new THREE.WebGLRenderer({ canvas, antialias: true, powerPreference: 'high-performance' });
    this.requestRender();
  }

  resize(width: number, height: number, pixelRatio: number): void {
    this.width = Math.max(1, Math.floor(width));
    this.height = Math.max(1, Math.floor(height));
    this.gl?.setPixelRatio(Math.min(pixelRatio, 2));
    this.gl?.setSize(this.width, this.height, false);
    this.camera.aspect = this.width / this.height;
    this.camera.updateProjectionMatrix();
    this.requestRender();
  }

  upsertBody(mesh: DecodedBodyMesh): void {
    this.removeBody(mesh.bodyId);
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute('position', new THREE.BufferAttribute(mesh.positions, 3));
    geometry.setAttribute('normal', new THREE.BufferAttribute(mesh.normals, 3));
    geometry.setIndex(new THREE.BufferAttribute(mesh.indices, 1));
    geometry.computeBoundingSphere();
    const material = new THREE.MeshStandardMaterial({
      color: mesh.colorRgba >>> 8,
      metalness: 0.1,
      roughness: 0.62,
      polygonOffset: true, // keep edges and highlights from z-fighting with faces
      polygonOffsetFactor: 1,
      polygonOffsetUnits: 1,
    });
    const surface = new THREE.Mesh(geometry, material);

    // Edge polylines become one line-segment buffer per body (one draw call).
    let segments = 0;
    for (const e of mesh.edges) segments += Math.max(0, e.count - 1);
    const linePositions = new Float32Array(segments * 6);
    const segmentEdge = new Uint32Array(segments);
    let s = 0;
    mesh.edges.forEach((e, edgeIndex) => {
      for (let k = 0; k + 1 < e.count; k++) {
        const a = (e.first + k) * 3;
        linePositions.set(mesh.edgePositions.subarray(a, a + 6), s * 6);
        segmentEdge[s++] = edgeIndex;
      }
    });
    const lineGeometry = new THREE.BufferGeometry();
    lineGeometry.setAttribute('position', new THREE.BufferAttribute(linePositions, 3));
    const lines = new THREE.LineSegments(lineGeometry, new THREE.LineBasicMaterial({ color: 0x0b0d10 }));

    this.bodies.set(mesh.bodyId, { mesh, surface, lines, segmentEdge });
    this.scene.add(surface, lines);
    this.applyMode();
    this.requestRender();
  }

  removeBody(bodyId: bigint): void {
    const body = this.bodies.get(bodyId);
    if (!body) return;
    this.scene.remove(body.surface, body.lines);
    body.surface.geometry.dispose();
    body.surface.material.dispose();
    body.lines.geometry.dispose();
    body.lines.material.dispose();
    this.bodies.delete(bodyId);
    this.requestRender();
  }

  fitView(): void {
    const box = new THREE.Box3();
    for (const b of this.bodies.values()) {
      box.expandByPoint(new THREE.Vector3(...b.mesh.min));
      box.expandByPoint(new THREE.Vector3(...b.mesh.max));
    }
    if (box.isEmpty()) return;
    const sphere = box.getBoundingSphere(new THREE.Sphere());
    this.cam = {
      ...this.cam,
      target: [sphere.center.x, sphere.center.y, sphere.center.z],
      distance: fitDistance(Math.max(sphere.radius, 1e-6), THREE.MathUtils.degToRad(FOV_DEGREES), this.camera.aspect),
    };
    this.requestRender();
  }

  setStandardView(view: StandardView): void {
    this.cam = { ...this.cam, ...standardView(view) };
    this.requestRender();
  }

  getCamera(): CameraState {
    return this.cam;
  }

  orbit(dxPixels: number, dyPixels: number): void {
    this.cam = orbitCamera(this.cam, dxPixels, dyPixels, this.height);
    this.requestRender();
  }

  pan(dxPixels: number, dyPixels: number): void {
    this.syncCamera();
    const worldPerPixel = (2 * this.cam.distance * Math.tan(THREE.MathUtils.degToRad(FOV_DEGREES) / 2)) / this.height;
    const right = new THREE.Vector3().setFromMatrixColumn(this.camera.matrixWorld, 0);
    const up = new THREE.Vector3().setFromMatrixColumn(this.camera.matrixWorld, 1);
    const t = new THREE.Vector3(...this.cam.target)
      .addScaledVector(right, -dxPixels * worldPerPixel)
      .addScaledVector(up, dyPixels * worldPerPixel);
    this.cam = { ...this.cam, target: [t.x, t.y, t.z] };
    this.requestRender();
  }

  zoom(factor: number): void {
    this.cam = zoomCamera(this.cam, factor);
    this.requestRender();
  }

  setDisplayMode(mode: DisplayMode): void {
    this.mode = mode;
    this.applyMode();
    this.requestRender();
  }

  setHighlight(pre: TopoKey | null, selected: readonly TopoKey[]): void {
    for (const child of [...this.highlights.children]) {
      this.highlights.remove(child);
      const o = child as THREE.Mesh | THREE.LineSegments | THREE.Points;
      // Face highlights share the body's vertex buffers; only edge and vertex
      // highlights own their geometry.
      if (!(o instanceof THREE.Mesh)) o.geometry.dispose();
      (o.material as THREE.Material).dispose();
    }
    for (const key of selected) this.addHighlight(key, SELECT_COLOR);
    if (pre) this.addHighlight(pre, PRE_COLOR);
    this.requestRender();
  }

  pick(x: number, y: number, filter: PickFilter): PickHit[] {
    this.syncCamera();
    const ndc = new THREE.Vector2((x / this.width) * 2 - 1, -(y / this.height) * 2 + 1);
    this.raycaster.setFromCamera(ndc, this.camera);
    const worldPerPixel = (2 * this.cam.distance * Math.tan(THREE.MathUtils.degToRad(FOV_DEGREES) / 2)) / this.height;
    const tolerance = PICK_TOLERANCE_PX * worldPerPixel;

    const faceHits: PickHit[] = [];
    const sharpHits: (PickHit & { rank: number })[] = [];
    for (const [bodyId, body] of this.bodies) {
      // Faces are always ray-cast: they also decide what is hidden.
      for (const hit of this.raycaster.intersectObject(body.surface, false)) {
        if (hit.faceIndex == null) continue;
        const face = faceAtTriangle(body.mesh.faces, hit.faceIndex);
        if (face) faceHits.push(this.hit(bodyId, 'face', face.topoId, hit.point, hit.distance));
      }
      if (filter.edges) {
        this.raycaster.params.Line = { threshold: tolerance };
        for (const hit of this.raycaster.intersectObject(body.lines, false)) {
          if (hit.index == null) continue;
          const edge = body.mesh.edges[body.segmentEdge[hit.index / 2] ?? -1];
          if (edge) sharpHits.push({ ...this.hit(bodyId, 'edge', edge.topoId, hit.point, hit.distance), rank: 1 });
        }
      }
      if (filter.vertices) {
        for (const v of body.mesh.vertices) {
          const p = new THREE.Vector3(...v.position);
          const distance = this.raycaster.ray.distanceToPoint(p);
          if (distance <= tolerance) {
            sharpHits.push({
              ...this.hit(bodyId, 'vertex', v.topoId, p, this.raycaster.ray.origin.distanceTo(p)),
              rank: 0,
            });
          }
        }
      }
    }
    faceHits.sort((a, b) => a.distance - b.distance);
    // Edges and vertices behind the nearest face are hidden and not pickable.
    const nearest = faceHits[0]?.distance ?? Infinity;
    const visible = sharpHits.filter((h) => h.distance <= nearest + tolerance);
    visible.sort((a, b) => a.rank - b.rank || a.distance - b.distance);
    const out: PickHit[] = visible.map((h) => this.hit(h.bodyId, h.kind, h.topoId, new THREE.Vector3(...h.point), h.distance));
    if (filter.faces) out.push(...faceHits);
    // One entry per element, nearest occurrence first.
    const seen = new Set<string>();
    return out.filter((h) => {
      const k = `${h.bodyId}:${h.kind}:${h.topoId}`;
      if (seen.has(k)) return false;
      seen.add(k);
      return true;
    });
  }

  requestRender(): void {
    if (this.disposed || this.frame !== 0) return;
    this.frame = requestAnimationFrame(() => {
      this.frame = 0;
      this.renderOnce();
    });
  }

  renderOnce(): void {
    if (!this.gl || this.disposed) return;
    this.syncCamera();
    this.gl.render(this.scene, this.camera);
    this.frames++;
    if (this.canvas) this.canvas.dataset.frames = String(this.frames);
  }

  stats(): RendererStats {
    let triangles = 0;
    for (const b of this.bodies.values()) triangles += b.mesh.indices.length / 3;
    return { triangles, bodies: this.bodies.size, frames: this.frames };
  }

  dispose(): void {
    this.disposed = true;
    if (this.frame !== 0) cancelAnimationFrame(this.frame);
    this.setHighlight(null, []);
    for (const id of [...this.bodies.keys()]) this.removeBody(id);
    this.gl?.dispose();
    this.gl = null;
  }

  private hit(bodyId: bigint, kind: PickHit['kind'], topoId: bigint, p: THREE.Vector3, distance: number): PickHit {
    return { bodyId, kind, topoId, point: [p.x, p.y, p.z], distance };
  }

  private syncCamera(): void {
    const [x, y, z] = cameraPosition(this.cam);
    this.camera.position.set(x, y, z);
    this.camera.lookAt(...this.cam.target);
    this.camera.near = Math.max(this.cam.distance / 1000, 1e-4);
    this.camera.far = this.cam.distance * 100;
    this.camera.updateProjectionMatrix();
    this.camera.updateMatrixWorld(true);
  }

  private applyMode(): void {
    for (const b of this.bodies.values()) {
      b.surface.visible = this.mode !== 'wireframe';
      b.lines.visible = this.mode !== 'shaded';
      b.lines.material.color.set(this.mode === 'wireframe' ? 0xdde3ea : 0x0b0d10);
    }
  }

  private addHighlight(key: TopoKey, color: number): void {
    const body = this.bodies.get(key.bodyId);
    if (!body) return;
    const find = (ranges: readonly TopoRange[]): TopoRange | undefined => ranges.find((r) => r.topoId === key.topoId);
    if (key.kind === 'face') {
      const face = find(body.mesh.faces);
      if (!face) return;
      // Draw just this face's index range, reusing the body's buffers.
      const g = new THREE.BufferGeometry();
      g.setAttribute('position', body.surface.geometry.getAttribute('position'));
      g.setIndex(body.surface.geometry.getIndex());
      g.setDrawRange(face.first, face.count);
      const m = new THREE.MeshBasicMaterial({ color, transparent: true, opacity: 0.55, depthWrite: false });
      this.highlights.add(new THREE.Mesh(g, m));
    } else if (key.kind === 'edge') {
      const edge = find(body.mesh.edges);
      if (!edge || edge.count < 2) return;
      const pts = new Float32Array((edge.count - 1) * 6);
      for (let k = 0; k + 1 < edge.count; k++) {
        pts.set(body.mesh.edgePositions.subarray((edge.first + k) * 3, (edge.first + k) * 3 + 6), k * 6);
      }
      const g = new THREE.BufferGeometry();
      g.setAttribute('position', new THREE.BufferAttribute(pts, 3));
      this.highlights.add(new THREE.LineSegments(g, new THREE.LineBasicMaterial({ color, depthTest: false })));
    } else {
      const v = body.mesh.vertices.find((p) => p.topoId === key.topoId);
      if (!v) return;
      const g = new THREE.BufferGeometry();
      g.setAttribute('position', new THREE.BufferAttribute(new Float32Array(v.position), 3));
      const m = new THREE.PointsMaterial({ color, size: 9, sizeAttenuation: false, depthTest: false });
      this.highlights.add(new THREE.Points(g, m));
    }
  }
}
