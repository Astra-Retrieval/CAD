import { describe, expect, it } from 'vitest';

import { cameraPosition, clampPolar, fitDistance, orbitCamera, standardView, zoomCamera } from '../src/render/camera';
import type { CameraState } from '../src/render/Renderer';

const base: CameraState = { target: [1, 2, 3], distance: 10, azimuth: 0, polar: Math.PI / 2 };

describe('orbit camera', () => {
  it('places the camera on a sphere around the target (Z up)', () => {
    expect(cameraPosition(base)).toEqual([11, 2, expect.closeTo(3, 12)]);
    const top = cameraPosition({ ...base, polar: 0 });
    expect(top[2]).toBeCloseTo(13, 12);
  });

  it('orbits proportionally to the drag and keeps the distance', () => {
    const c = orbitCamera(base, 100, 0, 400);
    expect(c.azimuth).toBeCloseTo(-Math.PI / 4, 12);
    expect(c.distance).toBe(10);
    const [x, y, z] = cameraPosition(c);
    expect(Math.hypot(x - 1, y - 2, z - 3)).toBeCloseTo(10, 9);
  });

  it('never flips over the poles', () => {
    expect(orbitCamera(base, 0, 1e6, 400).polar).toBeGreaterThan(0);
    expect(orbitCamera(base, 0, -1e6, 400).polar).toBeLessThan(Math.PI);
    expect(clampPolar(-5)).toBeGreaterThan(0);
  });

  it('zooms within limits and ignores invalid factors', () => {
    expect(zoomCamera(base, 0.5).distance).toBe(5);
    expect(zoomCamera(base, 0)).toBe(base);
    expect(zoomCamera(base, Number.NaN)).toBe(base);
    expect(zoomCamera(base, 1e30).distance).toBe(1e7);
  });

  it('fits a sphere in both landscape and portrait viewports', () => {
    const fov = (35 * Math.PI) / 180;
    const wide = fitDistance(10, fov, 2);
    const tall = fitDistance(10, fov, 0.5);
    expect(wide).toBeGreaterThan(10 / Math.sin(fov / 2));
    expect(tall).toBeGreaterThan(wide);
  });

  it('defines every standard view', () => {
    for (const v of ['iso', 'front', 'back', 'top', 'bottom', 'left', 'right'] as const) {
      const s = standardView(v);
      expect(Number.isFinite(s.azimuth) && s.polar > 0 && s.polar < Math.PI).toBe(true);
    }
  });
});
