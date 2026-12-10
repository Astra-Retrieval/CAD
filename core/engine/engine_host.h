// EngineHost: the boundary between the broker and the document engine
// (ARCHITECTURE.md 4.1). M0 ships the in-process host; the sandboxed
// out-of-process host arrives in M1 behind this same interface.
#pragma once
#include <cstdint>
#include <memory>
#include <string_view>

#include "astra/cad/v1/geometry.pb.h"
#include "base/result.h"

namespace astra::engine {

class EngineHost {
 public:
  virtual ~EngineHost() = default;
  // Returns display data for a built-in scene. Thread-safe.
  virtual Result<::astra::cad::v1::MeshUpdate> scene(std::string_view name, std::uint32_t lod,
                                                    ::astra::cad::v1::BufferCodec codec) = 0;
};

std::unique_ptr<EngineHost> makeInProcessEngine();

// Level-of-detail table (ARCHITECTURE.md 12.4). Exposed for tests.
struct LodParams { double relativeLinear; double angularRadians; };
inline constexpr std::uint32_t kMaxLod = 2;
LodParams lodParams(std::uint32_t lod);

}  // namespace astra::engine
