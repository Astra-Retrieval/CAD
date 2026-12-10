#include <BRepTools.hxx>
#include <Standard_Version.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>

#include <sstream>
#include <string>

#include "geom/occt/shape_impl.h"
#include "geom/ops.h"

namespace astra::geom {
using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
namespace {

TopAbs_ShapeEnum toOcct(ShapeKind k) {
  switch (k) {
    case ShapeKind::Compound: return TopAbs_COMPOUND;
    case ShapeKind::CompSolid: return TopAbs_COMPSOLID;
    case ShapeKind::Solid: return TopAbs_SOLID;
    case ShapeKind::Shell: return TopAbs_SHELL;
    case ShapeKind::Face: return TopAbs_FACE;
    case ShapeKind::Wire: return TopAbs_WIRE;
    case ShapeKind::Edge: return TopAbs_EDGE;
    case ShapeKind::Vertex: return TopAbs_VERTEX;
  }
  return TopAbs_SHAPE;
}

ShapeKind fromOcct(TopAbs_ShapeEnum k) {
  switch (k) {
    case TopAbs_COMPSOLID: return ShapeKind::CompSolid;
    case TopAbs_SOLID: return ShapeKind::Solid;
    case TopAbs_SHELL: return ShapeKind::Shell;
    case TopAbs_FACE: return ShapeKind::Face;
    case TopAbs_WIRE: return ShapeKind::Wire;
    case TopAbs_EDGE: return ShapeKind::Edge;
    case TopAbs_VERTEX: return ShapeKind::Vertex;
    default: return ShapeKind::Compound;
  }
}

}  // namespace

Shape::Shape() = default;
Shape::Shape(std::shared_ptr<const Impl> impl) : impl_(std::move(impl)) {}

bool Shape::isNull() const { return !impl_ || impl_->shape.IsNull(); }

ShapeKind Shape::kind() const {
  return isNull() ? ShapeKind::Compound : fromOcct(impl_->shape.ShapeType());
}

std::uint32_t Shape::count(ShapeKind sub) const {
  if (isNull()) return 0;
  ShapeMap map;
  TopExp::MapShapes(impl_->shape, toOcct(sub), map);
  return static_cast<std::uint32_t>(map.Extent());
}

std::uint64_t Shape::contentHash() const {
  if (isNull()) return 0;
  // FNV-1a over the kernel's canonical text serialization (without
  // triangulation), which captures topology, geometry, and tolerances.
  std::ostringstream os;
  BRepTools::Write(impl_->shape, os, false, false, TopTools_FormatVersion_CURRENT);
  const std::string bytes = os.str();
  std::uint64_t h = 1469598103934665603ULL;
  for (const char c : bytes) {
    h ^= static_cast<unsigned char>(c);
    h *= 1099511628211ULL;
  }
  return h;
}

const char* kernelVersion() { return OCC_VERSION_COMPLETE; }

}  // namespace astra::geom
