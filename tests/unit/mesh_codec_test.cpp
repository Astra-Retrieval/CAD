#include <gtest/gtest.h>

#include <cmath>
#include <set>

#include "engine/engine_host.h"
#include "engine/mesh_codec.h"
#include "geom/ops.h"

namespace {

using namespace astra;
namespace pb = ::astra::cad::v1;

TEST(OctEncoding, RoundTripsUnitVectorsWithinTwoDegrees) {
  double worst = 1.0;
  for (int i = 0; i < 2000; ++i) {
    // Deterministic spread of directions over the sphere (Fibonacci lattice).
    const double z = 1.0 - 2.0 * (i + 0.5) / 2000.0;
    const double r = std::sqrt(1.0 - z * z);
    const double phi = i * 2.399963229728653;
    const float v[3] = {static_cast<float>(r * std::cos(phi)), static_cast<float>(r * std::sin(phi)),
                        static_cast<float>(z)};
    std::int8_t o[2];
    engine::octEncode(v[0], v[1], v[2], o);
    float d[3];
    engine::octDecode(o, d);
    worst = std::min(worst, static_cast<double>(v[0] * d[0] + v[1] * d[1] + v[2] * d[2]));
  }
  EXPECT_GT(worst, std::cos(2.0 * 3.14159265358979 / 180.0));
  // Axis directions are exact.
  for (const auto& a : {std::array<float, 3>{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}) {
    std::int8_t o[2];
    engine::octEncode(a[0], a[1], a[2], o);
    float d[3];
    engine::octDecode(o, d);
    EXPECT_NEAR(d[0], a[0], 1e-6);
    EXPECT_NEAR(d[1], a[1], 1e-6);
    EXPECT_NEAR(d[2], a[2], 1e-6);
  }
  std::int8_t o[2] = {5, 5};
  engine::octEncode(0, 0, 0, o);  // degenerate input must not produce NaN
  EXPECT_EQ(o[0], 0);
  EXPECT_EQ(o[1], 0);
}

class MeshCodec : public ::testing::TestWithParam<pb::BufferCodec> {};

TEST_P(MeshCodec, CubeRoundTripsWithinQuantizationError) {
  const auto box = geom::makeBox(10, 20, 30);
  ASSERT_TRUE(box.ok());
  const auto tess = geom::tessellate(box.value(), geom::MeshParams{0.001, 0.2, true});
  ASSERT_TRUE(tess.ok());
  const auto enc = engine::encodeBody(tess.value(), 7, box.value().contentHash(), 1, GetParam());
  ASSERT_TRUE(enc.ok());
  const pb::BodyMesh& m = enc.value();
  EXPECT_EQ(m.body_id(), 7U);
  EXPECT_EQ(m.content_hash(), box.value().contentHash());
  EXPECT_EQ(m.faces_size(), 6);
  EXPECT_EQ(m.edges_size(), 12);
  EXPECT_EQ(m.vertices_size(), 8);
  EXPECT_EQ(m.vertex_count(), 24U);
  EXPECT_EQ(m.index_count(), 36U);
  EXPECT_EQ(m.index_format(), pb::INDEX_FORMAT_U16);

  const auto dec = engine::decodeBody(m);
  ASSERT_TRUE(dec.ok());
  ASSERT_EQ(dec.value().positions.size(), tess.value().positions.size());
  const double step = 30.0 / 65535.0;  // largest axis extent / 16-bit range
  for (std::size_t i = 0; i < dec.value().positions.size(); ++i) {
    EXPECT_NEAR(dec.value().positions[i], tess.value().positions[i], step);
  }
  EXPECT_EQ(dec.value().indices, tess.value().indices);
  EXPECT_EQ(dec.value().edgePositions, tess.value().edgePositions);
  for (std::size_t i = 0; i < dec.value().normals.size(); ++i) {
    EXPECT_NEAR(dec.value().normals[i], tess.value().normals[i], 1e-6);  // axis-aligned: exact
  }

  // Every triangle maps to exactly one face id, and all ids are distinct.
  std::set<std::uint64_t> ids;
  std::uint32_t covered = 0;
  for (const auto& f : m.faces()) {
    EXPECT_EQ(f.first_index(), covered);
    covered += f.index_count();
    ids.insert(f.topo_id());
  }
  EXPECT_EQ(covered, m.index_count());
  for (const auto& e : m.edges()) ids.insert(e.topo_id());
  for (const auto& v : m.vertices()) ids.insert(v.topo_id());
  EXPECT_EQ(ids.size(), 26U);
}

INSTANTIATE_TEST_SUITE_P(Codecs, MeshCodec, ::testing::Values(pb::BUFFER_CODEC_RAW, pb::BUFFER_CODEC_ZSTD));

TEST(MeshCodecNegative, RejectsInconsistentInput) {
  geom::TessellatedBody bad;
  bad.positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
  bad.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1};
  bad.indices = {0, 1, 3};  // index out of range
  EXPECT_FALSE(engine::encodeBody(bad, 1, 1, 0, pb::BUFFER_CODEC_RAW).ok());
  bad.indices = {0, 1, 2};
  bad.normals.pop_back();
  EXPECT_FALSE(engine::encodeBody(bad, 1, 1, 0, pb::BUFFER_CODEC_RAW).ok());
  bad.normals.push_back(1);
  EXPECT_FALSE(engine::encodeBody(bad, 1, 1, 0, pb::BUFFER_CODEC_UNSPECIFIED).ok());
  EXPECT_TRUE(engine::encodeBody(bad, 1, 1, 0, pb::BUFFER_CODEC_RAW).ok());
}

TEST(MeshCodecNegative, DecodeRejectsTamperedBuffers) {
  const auto box = geom::makeBox(1, 1, 1);
  ASSERT_TRUE(box.ok());
  const auto tess = geom::tessellate(box.value(), geom::MeshParams{0.01, 0.2, true});
  ASSERT_TRUE(tess.ok());
  for (const auto codec : {pb::BUFFER_CODEC_RAW, pb::BUFFER_CODEC_ZSTD}) {
    auto enc = engine::encodeBody(tess.value(), 1, 1, 0, codec);
    ASSERT_TRUE(enc.ok());
    pb::BodyMesh truncated = enc.value();
    truncated.mutable_positions()->pop_back();
    EXPECT_FALSE(engine::decodeBody(truncated).ok());
    pb::BodyMesh lying = enc.value();
    lying.set_vertex_count(lying.vertex_count() + 1);
    EXPECT_FALSE(engine::decodeBody(lying).ok());
    pb::BodyMesh huge = enc.value();
    huge.set_index_count(0xFFFFFFFFU);
    EXPECT_FALSE(engine::decodeBody(huge).ok());
  }
}

TEST(Engine, ServesTheBuiltInCubeAtEveryLod) {
  const auto engine = engine::makeInProcessEngine();
  for (std::uint32_t lod = 0; lod <= engine::kMaxLod; ++lod) {
    const auto u = engine->scene("builtin:cube", lod, pb::BUFFER_CODEC_RAW);
    ASSERT_TRUE(u.ok());
    ASSERT_EQ(u.value().upserted_size(), 1);
    EXPECT_EQ(u.value().upserted(0).faces_size(), 6);
    EXPECT_EQ(u.value().upserted(0).lod(), lod);
    EXPECT_TRUE(u.value().final());
  }
  EXPECT_EQ(engine->scene("builtin:cube", 3, pb::BUFFER_CODEC_RAW).error().code, ErrorCode::InvalidInput);
  EXPECT_EQ(engine->scene("other", 0, pb::BUFFER_CODEC_RAW).error().code, ErrorCode::NotFound);
}

}  // namespace
