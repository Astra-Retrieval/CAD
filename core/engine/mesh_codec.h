// Encodes kernel tessellations into the wire format of ARCHITECTURE.md 12.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "astra/cad/v1/geometry.pb.h"
#include "base/result.h"
#include "geom/types.h"

namespace astra::engine {

namespace pb = ::astra::cad::v1;

// Provisional topology ids for M0: (kind << 32) | canonical index. Replaced by
// persistent names in M3; clients treat ids as opaque either way.
std::uint64_t provisionalTopoId(geom::SubShape s);

// Unit-vector <-> octahedral int8 pair.
void octEncode(float x, float y, float z, std::int8_t out[2]);
void octDecode(const std::int8_t in[2], float out[3]);

Result<pb::BodyMesh> encodeBody(const geom::TessellatedBody& body, std::uint64_t bodyId,
                                std::uint64_t contentHash, std::uint32_t lod, pb::BufferCodec codec);

// Inverse of the buffer encodings; used by tests and by tools.
struct DecodedBody {
  std::vector<float> positions, normals, edgePositions;
  std::vector<std::uint32_t> indices;
};
Result<DecodedBody> decodeBody(const pb::BodyMesh& mesh);

}  // namespace astra::engine
