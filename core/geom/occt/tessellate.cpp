#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>

#include "base/tolerance.h"
#include "geom/occt/guard.h"
#include "geom/occt/shape_impl.h"
#include "geom/ops.h"

namespace astra::geom {
using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
namespace {

void push(std::vector<float>& v, const gp_Pnt& p) {
  v.push_back(static_cast<float>(p.X()));
  v.push_back(static_cast<float>(p.Y()));
  v.push_back(static_cast<float>(p.Z()));
}

// Outward unit normal of `face` at (u, v); falls back to the triangle normal
// supplied by the caller at singular points (cone apex, sphere pole).
gp_Dir normalAt(const BRepAdaptor_Surface& surf, bool reversed, double u, double v, const gp_Dir& fallback) {
  BRepLProp_SLProps props(surf, u, v, 1, tol::kKernelLinear);
  if (!props.IsNormalDefined()) return fallback;
  gp_Dir n = props.Normal();
  if (reversed) n.Reverse();
  return n;
}

void tessellateFace(const TopoDS_Face& face, std::uint32_t faceIndex, TessellatedBody& out) {
  TopLoc_Location loc;
  const Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
  if (tri.IsNull() || tri->NbTriangles() == 0) return;
  const gp_Trsf trsf = loc.Transformation();
  const bool reversed = face.Orientation() == TopAbs_REVERSED;
  const BRepAdaptor_Surface surf(face, false);

  const auto base = static_cast<std::uint32_t>(out.positions.size() / 3);
  const auto firstIndex = static_cast<std::uint32_t>(out.indices.size());
  const int nodes = tri->NbNodes();
  std::vector<gp_Pnt> world(static_cast<std::size_t>(nodes));
  for (int i = 1; i <= nodes; ++i) world[static_cast<std::size_t>(i - 1)] = tri->Node(i).Transformed(trsf);

  // Per-node fallback normals from the first triangle that uses the node.
  std::vector<gp_Dir> fallback(static_cast<std::size_t>(nodes), gp_Dir(0, 0, 1));
  for (int t = 1; t <= tri->NbTriangles(); ++t) {
    int a, b, c;
    tri->Triangle(t).Get(a, b, c);
    if (reversed) std::swap(b, c);
    const gp_Vec e1(world[static_cast<std::size_t>(a - 1)], world[static_cast<std::size_t>(b - 1)]);
    const gp_Vec e2(world[static_cast<std::size_t>(a - 1)], world[static_cast<std::size_t>(c - 1)]);
    const gp_Vec n = e1.Crossed(e2);
    if (n.SquareMagnitude() > 0) {
      const gp_Dir d(n);
      for (const int k : {a, b, c}) fallback[static_cast<std::size_t>(k - 1)] = d;
    }
    out.indices.push_back(base + static_cast<std::uint32_t>(a - 1));
    out.indices.push_back(base + static_cast<std::uint32_t>(b - 1));
    out.indices.push_back(base + static_cast<std::uint32_t>(c - 1));
  }

  for (int i = 1; i <= nodes; ++i) {
    const auto k = static_cast<std::size_t>(i - 1);
    push(out.positions, world[k]);
    gp_Dir n = fallback[k];
    if (tri->HasUVNodes()) {
      const gp_Pnt2d uv = tri->UVNode(i);
      n = normalAt(surf, reversed, uv.X(), uv.Y(), fallback[k]);
    }
    out.normals.push_back(static_cast<float>(n.X()));
    out.normals.push_back(static_cast<float>(n.Y()));
    out.normals.push_back(static_cast<float>(n.Z()));
  }
  out.faces.push_back({SubShape{ShapeKind::Face, faceIndex}, firstIndex,
                       static_cast<std::uint32_t>(out.indices.size()) - firstIndex});
}

void tessellateEdge(const TopoDS_Edge& edge, std::uint32_t edgeIndex, double linear, double angular,
                    TessellatedBody& out) {
  if (BRep_Tool::Degenerated(edge)) return;
  const BRepAdaptor_Curve curve(edge);
  const GCPnts_TangentialDeflection pts(curve, angular, linear, 2);
  const int n = pts.NbPoints();
  if (n < 2) return;
  const auto first = static_cast<std::uint32_t>(out.edgePositions.size() / 3);
  for (int i = 1; i <= n; ++i) push(out.edgePositions, pts.Value(i));
  out.edges.push_back({SubShape{ShapeKind::Edge, edgeIndex}, first, static_cast<std::uint32_t>(n)});
}

}  // namespace

Result<TessellatedBody> tessellate(const Shape& shape, const MeshParams& params) {
  if (shape.isNull()) return Error{ErrorCode::InvalidInput, "Nothing to display.", "tessellate: null shape"};
  if (!(params.linearDeflection > 0) || !(params.angularDeflection > 0) ||
      !std::isfinite(params.linearDeflection) || !std::isfinite(params.angularDeflection)) {
    return Error{ErrorCode::InvalidInput, "Display quality settings are invalid.", "tessellate: params"};
  }
  return guarded("Preparing geometry for display", [&]() -> Result<TessellatedBody> {
    // Meshing stores triangulations inside the shape. Work on a private copy so
    // shapes shared between threads stay read-only (ARCHITECTURE.md 17).
    const TopoDS_Shape copy = BRepBuilderAPI_Copy(unwrap(shape), true, false).Shape();

    Bnd_Box box;
    BRepBndLib::AddOptimal(copy, box, false, false);
    if (box.IsVoid()) return Error{ErrorCode::OperationFailed, "The shape has no extent.", "void box"};
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    const double diag = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0) + (z1 - z0) * (z1 - z0));
    const double linear = std::max(params.relative ? params.linearDeflection * diag : params.linearDeflection,
                                   tol::kModelLinear);

    const BRepMesh_IncrementalMesh mesher(copy, linear, false, params.angularDeflection, false);
    if (!mesher.IsDone()) {
      return Error{ErrorCode::OperationFailed, "Preparing geometry for display failed.", "BRepMesh not done"};
    }

    TessellatedBody out;
    out.bounds = Box3{{x0, y0, z0}, {x1, y1, z1}};
    ShapeMap faces, edges, vertices;
    TopExp::MapShapes(copy, TopAbs_FACE, faces);
    TopExp::MapShapes(copy, TopAbs_EDGE, edges);
    TopExp::MapShapes(copy, TopAbs_VERTEX, vertices);
    for (int i = 1; i <= faces.Extent(); ++i) {
      tessellateFace(TopoDS::Face(faces(i)), static_cast<std::uint32_t>(i), out);
    }
    for (int i = 1; i <= edges.Extent(); ++i) {
      tessellateEdge(TopoDS::Edge(edges(i)), static_cast<std::uint32_t>(i), linear, params.angularDeflection, out);
    }
    for (int i = 1; i <= vertices.Extent(); ++i) {
      const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(vertices(i)));
      out.vertices.push_back({SubShape{ShapeKind::Vertex, static_cast<std::uint32_t>(i)}, {p.X(), p.Y(), p.Z()}});
    }
    if (out.indices.empty()) {
      return Error{ErrorCode::OperationFailed, "The shape could not be displayed.", "empty triangulation"};
    }
    return out;
  });
}

}  // namespace astra::geom
