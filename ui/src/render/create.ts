import type { Renderer } from './Renderer';
import { ThreeWebGL2Renderer } from './ThreeWebGL2Renderer';

// The one place that chooses a renderer implementation.
export function createRenderer(): Renderer {
  return new ThreeWebGL2Renderer();
}
