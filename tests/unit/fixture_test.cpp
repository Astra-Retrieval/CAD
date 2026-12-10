// The committed cross-language fixture must be exactly what the core produces
// today. If this fails after an intentional format change, regenerate it with
// astra_make_fixtures and review the UI decoder at the same time.
#include <fstream>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

#include "fixture_common.h"

namespace {
using namespace astra;

std::string readFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream s;
  s << in.rdbuf();
  return s.str();
}

TEST(FixtureTest, CommittedCubeFixtureMatchesTheCore) {
  const auto bytes = fixtures::cubeFixtureBytes();
  ASSERT_TRUE(bytes.ok());
  const std::string committed = readFile(std::string(ASTRA_FIXTURE_DIR) + "/" + fixtures::kCubeFixtureName);
  ASSERT_FALSE(committed.empty()) << "fixture file is missing; run astra_make_fixtures";
  EXPECT_EQ(committed, bytes.value()) << "fixture is stale; run astra_make_fixtures and review the UI decoder";
}

TEST(FixtureTest, CubeFixtureDecodesToTheExpectedBox) {
  ::astra::cad::v1::ServerMessage message;
  ASSERT_TRUE(message.ParseFromString(readFile(std::string(ASTRA_FIXTURE_DIR) + "/" + fixtures::kCubeFixtureName)));
  ASSERT_TRUE(message.has_mesh_update());
  ASSERT_EQ(message.mesh_update().upserted_size(), 1);
  const auto& body = message.mesh_update().upserted(0);
  EXPECT_EQ(body.codec(), ::astra::cad::v1::BUFFER_CODEC_ZSTD);
  const auto decoded = engine::decodeBody(body);
  ASSERT_TRUE(decoded.ok());
  EXPECT_EQ(decoded.value().indices.size(), 36U);       // 6 faces x 2 triangles
  EXPECT_EQ(decoded.value().positions.size(), 72U);     // 24 vertices x 3
  EXPECT_EQ(body.faces_size(), 6);
  EXPECT_EQ(body.edges_size(), 12);
  EXPECT_EQ(body.vertices_size(), 8);
}
}  // namespace
