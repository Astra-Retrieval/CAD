import { useEffect, useRef } from 'react';

import type { DecodedBodyMesh } from '../api/meshDecode';
import type { Renderer, TopoKey } from '../render/Renderer';
import { createRenderer } from '../render/create';

interface Props {
  readonly bodies: readonly DecodedBodyMesh[];
  readonly onHover: (hit: TopoKey | null) => void;
}

const ALL = { faces: true, edges: true, vertices: true } as const;

// The 3D viewport. All view interaction (orbit, pan, zoom, pre-selection
// highlight) is client-side and never touches the core.
export function Viewport({ bodies, onHover }: Props): React.JSX.Element {
  const canvasRef = useRef<HTMLCanvasElement>(null);
  const rendererRef = useRef<Renderer | null>(null);
  const hoverRef = useRef(onHover);
  hoverRef.current = onHover;

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    const renderer = createRenderer();
    renderer.attach(canvas);
    rendererRef.current = renderer;

    const resize = (): void => {
      renderer.resize(canvas.clientWidth, canvas.clientHeight, window.devicePixelRatio);
    };
    const observer = new ResizeObserver(resize);
    observer.observe(canvas);
    resize();

    let drag: { id: number; x: number; y: number; pan: boolean } | null = null;
    let lastKey = '';
    const down = (e: PointerEvent): void => {
      // Left or middle drag orbits; right drag, or any drag with Ctrl, pans.
      drag = { id: e.pointerId, x: e.clientX, y: e.clientY, pan: e.button === 2 || e.ctrlKey };
      canvas.setPointerCapture(e.pointerId);
    };
    const move = (e: PointerEvent): void => {
      if (drag?.id === e.pointerId) {
        const dx = e.clientX - drag.x;
        const dy = e.clientY - drag.y;
        drag.x = e.clientX;
        drag.y = e.clientY;
        if (drag.pan) renderer.pan(dx, dy);
        else renderer.orbit(dx, dy);
        return;
      }
      const rect = canvas.getBoundingClientRect();
      const hit = renderer.pick(e.clientX - rect.left, e.clientY - rect.top, ALL)[0] ?? null;
      const key = hit ? `${hit.bodyId}:${hit.kind}:${hit.topoId}` : '';
      if (key === lastKey) return;
      lastKey = key;
      renderer.setHighlight(hit, []);
      hoverRef.current(hit);
    };
    const up = (e: PointerEvent): void => {
      if (drag?.id === e.pointerId) drag = null;
    };
    const wheel = (e: WheelEvent): void => {
      e.preventDefault();
      renderer.zoom(Math.exp(e.deltaY * 0.0015));
    };
    const menu = (e: Event): void => {
      e.preventDefault();
    };
    canvas.addEventListener('pointerdown', down);
    canvas.addEventListener('pointermove', move);
    canvas.addEventListener('pointerup', up);
    canvas.addEventListener('pointercancel', up);
    canvas.addEventListener('wheel', wheel, { passive: false });
    canvas.addEventListener('contextmenu', menu);

    return () => {
      observer.disconnect();
      canvas.removeEventListener('pointerdown', down);
      canvas.removeEventListener('pointermove', move);
      canvas.removeEventListener('pointerup', up);
      canvas.removeEventListener('pointercancel', up);
      canvas.removeEventListener('wheel', wheel);
      canvas.removeEventListener('contextmenu', menu);
      renderer.dispose();
      rendererRef.current = null;
    };
  }, []);

  useEffect(() => {
    const renderer = rendererRef.current;
    if (!renderer) return;
    for (const body of bodies) renderer.upsertBody(body);
    if (bodies.length > 0) renderer.fitView();
  }, [bodies]);

  return <canvas ref={canvasRef} data-testid="viewport" tabIndex={0} aria-label="3D viewport" />;
}
