#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <gp_Mat.hxx>
#include <gp_Pnt.hxx>

#include <cmath>

#include "base/tolerance.h"
#include "geom/occt/guard.h"
#include "geom/occt/shape_impl.h"
#include "geom/ops.h"

namespace astra::geom {
namespace {

bool positiveFinite(double v) { return std::isfinite(v) && v > tol::kKernelLinear; }

Error nullShape(const char* what) {
  return Error{ErrorCode::InvalidInput, std::string(what) + ": no shape was given.", "null shape"};
}

// Every shape produced by the adapter passes through here before it is returned.
Result<Shape> validated(const TopoDS_Shape& s, const char* what) {
  if (s.IsNull()) {
    return Error{ErrorCode::OperationFailed, std::string(what) + " produced no result.", "null result"};
  }
  if (!BRepCheck_Analyzer(s).IsValid()) {
    return Error{ErrorCode::InvalidResult,
                 std::string(what) + " produced invalid geometry and was rejected.", "BRepCheck failed"};
  }
  return wrap(s);
}

}  // namespace

Result<Shape> makeBox(double dx, double dy, double dz) {
  if (!positiveFinite(dx) || !positiveFinite(dy) || !positiveFinite(dz)) {
    return Error{ErrorCode::InvalidInput, "Box dimensions must be positive numbers.", "makeBox"};
  }
  return guarded("Creating a box", [&]() -> Result<Shape> {
    BRepPrimAPI_MakeBox mk(dx, dy, dz);
    mk.Build();
    if (!mk.IsDone()) {
      return Error{ErrorCode::OperationFailed, "Creating a box failed.", "MakeBox not done"};
    }
    return validated(mk.Solid(), "Creating a box");
  });
}

Result<CheckReport> check(const Shape& shape) {
  if (shape.isNull()) return nullShape("Check");
  return guarded("Checking geometry", [&]() -> Result<CheckReport> {
    CheckReport r;
    r.valid = BRepCheck_Analyzer(unwrap(shape)).IsValid();
    if (!r.valid) r.diagnostics.push_back({Diagnostic::Level::Error, "The shape is not a valid solid model."});
    return r;
  });
}

Result<Box3> boundingBox(const Shape& shape) {
  if (shape.isNull()) return nullShape("Bounding box");
  return guarded("Computing the bounding box", [&]() -> Result<Box3> {
    Bnd_Box b;
    // AddOptimal with no triangulation and no tolerance gap gives the exact box.
    BRepBndLib::AddOptimal(unwrap(shape), b, false, false);
    if (b.IsVoid()) return Error{ErrorCode::OperationFailed, "The shape has no extent.", "void box"};
    double x0, y0, z0, x1, y1, z1;
    b.Get(x0, y0, z0, x1, y1, z1);
    return Box3{{x0, y0, z0}, {x1, y1, z1}};
  });
}

Result<MassProps> massProperties(const Shape& shape) {
  if (shape.isNull()) return nullShape("Mass properties");
  return guarded("Computing mass properties", [&]() -> Result<MassProps> {
    GProp_GProps vol, surf;
    BRepGProp::VolumeProperties(unwrap(shape), vol);
    BRepGProp::SurfaceProperties(unwrap(shape), surf);
    MassProps m;
    m.volume = vol.Mass();
    m.area = surf.Mass();
    const gp_Pnt c = vol.CentreOfMass();
    m.centroid = {c.X(), c.Y(), c.Z()};
    // GProp_GProps::MatrixOfInertia() is already expressed about the centre of
    // mass (verified by the golden cuboid test), so no parallel-axis shift.
    const gp_Mat i = vol.MatrixOfInertia();
    for (int r = 0; r < 3; ++r) {
      for (int k = 0; k < 3; ++k) {
        m.inertiaAboutCentroid[static_cast<std::size_t>(r) * 3 + static_cast<std::size_t>(k)] = i.Value(r + 1, k + 1);
      }
    }
    return m;
  });
}

}  // namespace astra::geom
