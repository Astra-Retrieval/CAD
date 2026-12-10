// Renderer abstraction (ARCHITECTURE.md 24). Nothing outside src/render may
// import three.js; a WebGPU renderer can implement this interface later.
import type { DecodedBodyMesh } from '../api/meshDecode';

export type TopoKind = 'face' | 'edge' | 'vertex';

export interface TopoKey {
  readonly bodyId: bigint;
  readonly kind: TopoKind;
  readonly topoId: bigint;
}

export interface PickHit extends TopoKey {
  readonly point: readonly [number, number, number];
  readonly distance: number;
}

export interface PickFilter {
  readonly faces: boolean;
  readonly edges: boolean;
  readonly vertices: boolean;
}

export type DisplayMode = 'shaded' | 'shadedEdges' | 'wireframe';
export type StandardView = 'iso' | 'front' | 'back' | 'top' | 'bottom' | 'left' | 'right';

export interface CameraState {
  readonly target: readonly [number, number, number];
  readonly distance: number;
  readonly azimuth: number; // radians about +Z, from +X
  readonly polar: number; // radians from +Z
}

export interface RendererStats {
  readonly triangles: number;
  readonly bodies: number;
  readonly frames: number;
}

export interface Renderer {
  attach(canvas: HTMLCanvasElement): void;
  resize(width: number, height: number, pixelRatio: number): void;
  upsertBody(mesh: DecodedBodyMesh): void;
  removeBody(bodyId: bigint): void;
  fitView(): void;
  setStandardView(view: StandardView): void;
  getCamera(): CameraState;
  orbit(dxPixels: number, dyPixels: number): void;
  pan(dxPixels: number, dyPixels: number): void;
  zoom(factor: number): void;
  setDisplayMode(mode: DisplayMode): void;
  setHighlight(pre: TopoKey | null, selected: readonly TopoKey[]): void;
  // Canvas-relative CSS pixels. Hits are sorted nearest first.
  pick(x: number, y: number, filter: PickFilter): PickHit[];
  // Rendering is on demand: nothing is drawn unless something changed.
  requestRender(): void;
  renderOnce(): void;
  stats(): RendererStats;
  dispose(): void;
}
