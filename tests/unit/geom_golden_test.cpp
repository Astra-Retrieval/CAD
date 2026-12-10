// Golden-model test for the M0 kernel slice: a 10 x 20 x 30 mm box.
#include <gtest/gtest.h>

#include <cmath>
#include <limits>

#include "base/tolerance.h"
#include "geom/ops.h"

namespace {

using namespace astra;
using geom::ShapeKind;

TEST(GoldenBox, TopologyCounts) {
  const auto box = geom::makeBox(10, 20, 30);
  ASSERT_TRUE(box.ok());
  EXPECT_EQ(box.value().kind(), ShapeKind::Solid);
  EXPECT_EQ(box.value().count(ShapeKind::Face), 6U);
  EXPECT_EQ(box.value().count(ShapeKind::Edge), 12U);
  EXPECT_EQ(box.value().count(ShapeKind::Vertex), 8U);
  EXPECT_EQ(box.value().count(ShapeKind::Solid), 1U);
}

TEST(GoldenBox, MassProperties) {
  const auto box = geom::makeBox(10, 20, 30);
  ASSERT_TRUE(box.ok());
  const auto m = geom::massProperties(box.value());
  ASSERT_TRUE(m.ok());
  EXPECT_NEAR(m.value().volume, 6000.0, 6000.0 * tol::kGoldenRelative);
  EXPECT_NEAR(m.value().area, 2200.0, 2200.0 * tol::kGoldenRelative);
  EXPECT_NEAR(m.value().centroid.x, 5.0, tol::kModelLinear);
  EXPECT_NEAR(m.value().centroid.y, 10.0, tol::kModelLinear);
  EXPECT_NEAR(m.value().centroid.z, 15.0, tol::kModelLinear);
  // Solid cuboid about its centroid, unit density: Ixx = V (b^2 + c^2) / 12.
  const double v = 6000.0;
  const auto& i = m.value().inertiaAboutCentroid;
  EXPECT_NEAR(i[0], v * (400.0 + 900.0) / 12.0, 1e-6 * v * 1300.0);
  EXPECT_NEAR(i[4], v * (100.0 + 900.0) / 12.0, 1e-6 * v * 1000.0);
  EXPECT_NEAR(i[8], v * (100.0 + 400.0) / 12.0, 1e-6 * v * 500.0);
  EXPECT_NEAR(i[1], 0.0, 1e-6 * v * 1300.0);
}

TEST(GoldenBox, ExactBoundingBox) {
  const auto box = geom::makeBox(10, 20, 30);
  ASSERT_TRUE(box.ok());
  const auto b = geom::boundingBox(box.value());
  ASSERT_TRUE(b.ok());
  EXPECT_NEAR(b.value().min.x, 0.0, tol::kModelLinear);
  EXPECT_NEAR(b.value().min.y, 0.0, tol::kModelLinear);
  EXPECT_NEAR(b.value().min.z, 0.0, tol::kModelLinear);
  EXPECT_NEAR(b.value().max.x, 10.0, tol::kModelLinear);
  EXPECT_NEAR(b.value().max.y, 20.0, tol::kModelLinear);
  EXPECT_NEAR(b.value().max.z, 30.0, tol::kModelLinear);
}

TEST(GoldenBox, PassesKernelCheck) {
  const auto box = geom::makeBox(10, 20, 30);
  ASSERT_TRUE(box.ok());
  const auto c = geom::check(box.value());
  ASSERT_TRUE(c.ok());
  EXPECT_TRUE(c.value().valid);
}

TEST(GoldenBox, ContentHashIsDeterministicAndDiscriminates) {
  const auto a = geom::makeBox(10, 20, 30);
  const auto b = geom::makeBox(10, 20, 30);
  const auto c = geom::makeBox(10, 20, 31);
  ASSERT_TRUE(a.ok() && b.ok() && c.ok());
  EXPECT_NE(a.value().contentHash(), 0U);
  EXPECT_EQ(a.value().contentHash(), b.value().contentHash());
  EXPECT_NE(a.value().contentHash(), c.value().contentHash());
}

TEST(Kernel, RejectsInvalidInputWithoutCrashing) {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  for (const double bad : {0.0, -1.0, nan, inf, 1e-9}) {
    const auto r = geom::makeBox(bad, 1, 1);
    ASSERT_FALSE(r.ok()) << bad;
    EXPECT_EQ(r.error().code, ErrorCode::InvalidInput);
    EXPECT_FALSE(r.error().userMessage.empty());
  }
  const geom::Shape null;
  EXPECT_TRUE(null.isNull());
  EXPECT_EQ(null.count(ShapeKind::Face), 0U);
  EXPECT_FALSE(geom::massProperties(null).ok());
  EXPECT_FALSE(geom::boundingBox(null).ok());
  EXPECT_FALSE(geom::check(null).ok());
  EXPECT_FALSE(geom::tessellate(null, {}).ok());
  const auto box = geom::makeBox(1, 1, 1);
  ASSERT_TRUE(box.ok());
  EXPECT_FALSE(geom::tessellate(box.value(), geom::MeshParams{-1.0, 0.3, false}).ok());
  EXPECT_FALSE(geom::tessellate(box.value(), geom::MeshParams{0.1, nan, false}).ok());
}

TEST(Tessellation, BoxIsGroupedByTopology) {
  const auto box = geom::makeBox(10, 20, 30);
  ASSERT_TRUE(box.ok());
  const auto t = geom::tessellate(box.value(), geom::MeshParams{0.001, 0.2, true});
  ASSERT_TRUE(t.ok());
  const auto& m = t.value();
  EXPECT_EQ(m.faces.size(), 6U);
  EXPECT_EQ(m.edges.size(), 12U);
  EXPECT_EQ(m.vertices.size(), 8U);
  EXPECT_EQ(m.indices.size(), 36U);       // 6 faces x 2 triangles
  EXPECT_EQ(m.positions.size(), 24U * 3); // 4 unshared vertices per face
  EXPECT_EQ(m.normals.size(), m.positions.size());

  // Face ranges partition the index buffer exactly: every triangle belongs to
  // exactly one face.
  std::uint32_t next = 0;
  for (const auto& f : m.faces) {
    EXPECT_EQ(f.firstIndex, next);
    EXPECT_EQ(f.indexCount % 3, 0U);
    next += f.indexCount;
  }
  EXPECT_EQ(next, m.indices.size());

  // Triangles wind counter-clockwise seen from outside, normals point outward
  // (away from the box centre), and the mesh area equals the exact area.
  const double cx = 5, cy = 10, cz = 15;
  double area = 0;
  for (std::size_t i = 0; i < m.indices.size(); i += 3) {
    const auto p = [&](std::size_t k) { return &m.positions[m.indices[i + k] * 3]; };
    const double e1[3] = {p(1)[0] - p(0)[0], p(1)[1] - p(0)[1], p(1)[2] - p(0)[2]};
    const double e2[3] = {p(2)[0] - p(0)[0], p(2)[1] - p(0)[1], p(2)[2] - p(0)[2]};
    const double n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
    area += 0.5 * std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    const double out[3] = {p(0)[0] - cx, p(0)[1] - cy, p(0)[2] - cz};
    EXPECT_GT(n[0] * out[0] + n[1] * out[1] + n[2] * out[2], 0.0);
    const float* vn = &m.normals[m.indices[i] * 3];
    EXPECT_GT(vn[0] * n[0] + vn[1] * n[1] + vn[2] * n[2], 0.0);
    EXPECT_NEAR(std::sqrt(vn[0] * vn[0] + vn[1] * vn[1] + vn[2] * vn[2]), 1.0, 1e-5);
  }
  EXPECT_NEAR(area, 2200.0, 2200.0 * 1e-5);

  // Edge polylines: 12 straight edges with total length 4 * (10 + 20 + 30).
  double length = 0;
  for (const auto& e : m.edges) {
    ASSERT_GE(e.pointCount, 2U);
    for (std::uint32_t k = 1; k < e.pointCount; ++k) {
      const float* a = &m.edgePositions[(e.firstPoint + k - 1) * 3];
      const float* b = &m.edgePositions[(e.firstPoint + k) * 3];
      length += std::sqrt(std::pow(b[0] - a[0], 2) + std::pow(b[1] - a[1], 2) + std::pow(b[2] - a[2], 2));
    }
  }
  EXPECT_NEAR(length, 240.0, 1e-3);
}

}  // namespace

// --- M1 stand-in primitives ------------------------------------------------
namespace {

using namespace astra;

TEST(GoldenCylinder, TopologyAndMassProperties) {
  const auto cyl = geom::makeCylinder(5, 40);
  ASSERT_TRUE(cyl.ok());
  EXPECT_EQ(cyl.value().kind(), geom::ShapeKind::Solid);
  EXPECT_EQ(cyl.value().count(geom::ShapeKind::Face), 3U);
  EXPECT_TRUE(geom::check(cyl.value()).value().valid);
  const auto m = geom::massProperties(cyl.value());
  ASSERT_TRUE(m.ok());
  const double pi = 3.14159265358979323846;
  const double volume = pi * 25.0 * 40.0;
  const double area = 2.0 * pi * 25.0 + 2.0 * pi * 5.0 * 40.0;
  EXPECT_NEAR(m.value().volume, volume, volume * tol::kGoldenRelative);
  EXPECT_NEAR(m.value().area, area, area * tol::kGoldenRelative);
  EXPECT_NEAR(m.value().centroid.x, 0.0, tol::kModelLinear);
  EXPECT_NEAR(m.value().centroid.y, 0.0, tol::kModelLinear);
  EXPECT_NEAR(m.value().centroid.z, 20.0, tol::kModelLinear);
}

TEST(GoldenCylinder, RejectsBadDimensions) {
  for (const double bad : {0.0, -1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
    EXPECT_EQ(geom::makeCylinder(bad, 1).error().code, ErrorCode::InvalidInput);
    EXPECT_EQ(geom::makeCylinder(1, bad).error().code, ErrorCode::InvalidInput);
  }
}

TEST(GoldenPlacement, MovesWithoutChangingTheBody) {
  const auto box = geom::makeBox(10, 20, 30);
  ASSERT_TRUE(box.ok());
  const double h = std::sqrt(0.5);
  const auto moved = geom::placed(box.value(), {100, 0, 0}, {0, 0, h, h});  // 90 degrees about Z
  ASSERT_TRUE(moved.ok());
  EXPECT_TRUE(geom::check(moved.value()).value().valid);
  const auto m = geom::massProperties(moved.value()).value();
  EXPECT_NEAR(m.volume, 6000.0, 6000.0 * tol::kGoldenRelative);
  EXPECT_NEAR(m.centroid.x, 90.0, tol::kModelLinear);
  EXPECT_NEAR(m.centroid.y, 5.0, tol::kModelLinear);
  EXPECT_NEAR(m.centroid.z, 15.0, tol::kModelLinear);
  const auto bounds = geom::boundingBox(moved.value()).value();
  EXPECT_NEAR(bounds.min.x, 80.0, tol::kModelLinear);
  EXPECT_NEAR(bounds.max.x, 100.0, tol::kModelLinear);
  EXPECT_NEAR(bounds.max.y, 10.0, tol::kModelLinear);
  // The input is untouched.
  EXPECT_NEAR(geom::massProperties(box.value()).value().centroid.x, 5.0, tol::kModelLinear);
}

TEST(GoldenPlacement, RejectsInvalidPlacements) {
  const auto box = geom::makeBox(1, 1, 1);
  ASSERT_TRUE(box.ok());
  EXPECT_EQ(geom::placed(box.value(), {0, 0, 0}, {0, 0, 0, 2}).error().code, ErrorCode::InvalidInput);
  EXPECT_EQ(geom::placed(box.value(), {0, 0, 0}, {0, 0, 0, 0}).error().code, ErrorCode::InvalidInput);
  EXPECT_EQ(geom::placed(box.value(), {std::numeric_limits<double>::quiet_NaN(), 0, 0}, {0, 0, 0, 1}).error().code,
            ErrorCode::InvalidInput);
  EXPECT_FALSE(geom::placed(geom::Shape{}, {0, 0, 0}, {0, 0, 0, 1}).ok());
}

}  // namespace
