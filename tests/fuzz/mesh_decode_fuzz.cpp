// Fuzzes the mesh decoder with arbitrary BodyMesh messages. The decoder is the
// reference for the TypeScript one and will read meshes from files later, so
// it must reject every inconsistent buffer without reading out of bounds.
#include <cstdint>

#include "engine/mesh_codec.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  ::astra::cad::v1::BodyMesh mesh;
  if (!mesh.ParseFromArray(data, static_cast<int>(size))) return 0;
  const auto decoded = astra::engine::decodeBody(mesh);
  (void)decoded;
  return 0;
}
