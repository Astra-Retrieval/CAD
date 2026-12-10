// Kernel operations. Every function validates its result with the kernel's
// checker before returning it; failures come back as errors, never exceptions.
#pragma once
#include "base/result.h"
#include "geom/shape.h"
#include "geom/types.h"

namespace astra::geom {

// Axis-aligned box with one corner at the origin. Sizes in mm, all > 0.
Result<Shape> makeBox(double dx, double dy, double dz);

Result<CheckReport> check(const Shape& shape);
Result<Box3> boundingBox(const Shape& shape);
Result<MassProps> massProperties(const Shape& shape);
Result<TessellatedBody> tessellate(const Shape& shape, const MeshParams& params);

// Version string of the kernel library actually loaded at run time.
const char* kernelVersion();

}  // namespace astra::geom
