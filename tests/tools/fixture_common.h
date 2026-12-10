// Builds the cross-language mesh fixture: a 10 x 20 x 30 mm box, tessellated
// at level of detail 1, zstd-compressed, wrapped in a ServerMessage exactly as
// it travels on the wire. The TypeScript decoder is tested against these bytes
// (ui/tests/meshDecode.test.ts), so both sides provably agree on the format.
#pragma once
#include <string>

#include "astra/cad/v1/envelope.pb.h"
#include "base/result.h"
#include "engine/engine_host.h"
#include "engine/mesh_codec.h"
#include "geom/ops.h"

namespace astra::fixtures {

inline constexpr const char* kCubeFixtureName = "cube_10x20x30_lod1_zstd.bin";

inline Result<std::string> cubeFixtureBytes() {
  namespace api = ::astra::cad::v1;
  auto box = geom::makeBox(10.0, 20.0, 30.0);
  if (!box) return box.error();
  const engine::LodParams p = engine::lodParams(1);
  auto mesh = geom::tessellate(box.value(), geom::MeshParams{p.relativeLinear, p.angularRadians, true});
  if (!mesh) return mesh.error();
  // A fixed content hash keeps the file independent of kernel serialization details.
  auto body = engine::encodeBody(mesh.value(), 7, 0x0123456789abcdefULL, 1, api::BUFFER_CODEC_ZSTD);
  if (!body) return body.error();

  api::ServerMessage message;
  message.set_request_id(42);
  api::MeshUpdate* update = message.mutable_mesh_update();
  update->set_document_id("fixture:box");
  update->set_revision(1);
  *update->add_upserted() = std::move(body.value());
  update->set_final(true);
  std::string out;
  // Deterministic serialization: the file is compared byte for byte.
  google::protobuf::io::StringOutputStream stream(&out);
  google::protobuf::io::CodedOutputStream coded(&stream);
  coded.SetSerializationDeterministic(true);
  if (!message.SerializeToCodedStream(&coded)) {
    return Error{ErrorCode::OperationFailed, "The fixture could not be serialized.", "serialize"};
  }
  coded.Trim();
  return out;
}

}  // namespace astra::fixtures
