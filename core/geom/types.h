// Plain value types of the kernel adapter. No OCCT types appear here.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace astra::geom {

struct Vec3 { double x = 0, y = 0, z = 0; };
struct Box3 { Vec3 min, max; };
using Mat3 = std::array<double, 9>;  // row-major

enum class ShapeKind : std::uint8_t { Compound, CompSolid, Solid, Shell, Face, Wire, Edge, Vertex };

// Index of a sub-shape in the canonical indexed map of its owning shape.
struct SubShape {
  ShapeKind kind = ShapeKind::Face;
  std::uint32_t index = 0;  // 1-based
  auto operator<=>(const SubShape&) const = default;
};

struct Diagnostic {
  enum class Level { Info, Warning, Error } level = Level::Info;
  std::string message;
};

struct MassProps {
  double volume = 0;  // mm^3
  double area = 0;    // mm^2
  Vec3 centroid;      // of the volume
  Mat3 inertiaAboutCentroid{};  // unit density, mm^5
};

struct CheckReport {
  bool valid = false;
  std::vector<Diagnostic> diagnostics;
};

struct MeshParams {
  double linearDeflection = 0.1;   // mm, or fraction of size when `relative`
  double angularDeflection = 0.3;  // rad
  bool relative = false;
};

// Tessellation of one body, grouped by topology so the client can pick exactly
// (ARCHITECTURE.md 12). Vertices are not shared between faces.
struct TessellatedBody {
  struct FaceRange { SubShape face; std::uint32_t firstIndex = 0, indexCount = 0; };
  struct EdgeRange { SubShape edge; std::uint32_t firstPoint = 0, pointCount = 0; };
  struct VertexPoint { SubShape vertex; Vec3 position; };

  std::vector<float> positions;       // xyz per vertex
  std::vector<float> normals;         // unit xyz per vertex
  std::vector<std::uint32_t> indices; // triangles, contiguous per face
  std::vector<FaceRange> faces;
  std::vector<float> edgePositions;   // xyz per point, all polylines concatenated
  std::vector<EdgeRange> edges;
  std::vector<VertexPoint> vertices;
  Box3 bounds;
};

}  // namespace astra::geom
