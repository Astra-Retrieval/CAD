// Orbit camera math, free of any rendering library so it can be unit-tested.
import type { CameraState, StandardView } from './Renderer';

const EPS = 1e-3;

export function clampPolar(polar: number): number {
  return Math.min(Math.PI - EPS, Math.max(EPS, polar));
}

export function orbitCamera(c: CameraState, dxPixels: number, dyPixels: number, viewportHeight: number): CameraState {
  const k = Math.PI / Math.max(1, viewportHeight); // a full-height drag turns half a revolution
  return { ...c, azimuth: c.azimuth - dxPixels * k, polar: clampPolar(c.polar - dyPixels * k) };
}

export function zoomCamera(c: CameraState, factor: number): CameraState {
  if (!Number.isFinite(factor) || factor <= 0) return c;
  return { ...c, distance: Math.min(1e7, Math.max(1e-3, c.distance * factor)) };
}

// Camera position for the Z-up, right-handed model frame.
export function cameraPosition(c: CameraState): [number, number, number] {
  const s = Math.sin(c.polar);
  return [
    c.target[0] + c.distance * s * Math.cos(c.azimuth),
    c.target[1] + c.distance * s * Math.sin(c.azimuth),
    c.target[2] + c.distance * Math.cos(c.polar),
  ];
}

export function standardView(view: StandardView): { azimuth: number; polar: number } {
  const h = Math.PI / 2;
  switch (view) {
    case 'front': return { azimuth: -h, polar: h };
    case 'back': return { azimuth: h, polar: h };
    case 'right': return { azimuth: 0, polar: h };
    case 'left': return { azimuth: Math.PI, polar: h };
    case 'top': return { azimuth: -h, polar: EPS };
    case 'bottom': return { azimuth: -h, polar: Math.PI - EPS };
    case 'iso': return { azimuth: -Math.PI / 4, polar: Math.acos(1 / Math.sqrt(3)) };
  }
}

// Distance at which a sphere of `radius` fits a perspective frustum.
export function fitDistance(radius: number, verticalFovRadians: number, aspect: number): number {
  const half = verticalFovRadians / 2;
  const limiting = aspect >= 1 ? half : Math.atan(Math.tan(half) * aspect);
  return (radius / Math.sin(limiting)) * 1.15;
}
