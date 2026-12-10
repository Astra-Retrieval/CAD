// Kernel operations. Every function validates its result with the kernel's
// checker before returning it; failures come back as errors, never exceptions.
#pragma once
#include <array>

#include "base/result.h"
#include "geom/shape.h"
#include "geom/types.h"

namespace astra::geom {

// Axis-aligned box with one corner at the origin. Sizes in mm, all > 0.
Result<Shape> makeBox(double dx, double dy, double dz);

// Cylinder along +Z with its base centre at the origin. Sizes in mm, all > 0.
Result<Shape> makeCylinder(double radius, double height);

// Rigid placement: rotation by the unit quaternion (x, y, z, w), then
// translation. Returns a new shape; the input is unchanged.
Result<Shape> placed(const Shape& shape, const Vec3& translation, const std::array<double, 4>& rotation);

Result<CheckReport> check(const Shape& shape);
Result<Box3> boundingBox(const Shape& shape);
Result<MassProps> massProperties(const Shape& shape);
Result<TessellatedBody> tessellate(const Shape& shape, const MeshParams& params);

// Version string of the kernel library actually loaded at run time.
const char* kernelVersion();

}  // namespace astra::geom
