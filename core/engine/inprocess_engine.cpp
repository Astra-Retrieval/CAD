#include <map>
#include <mutex>
#include <numbers>
#include <string>
#include <tuple>

#include "engine/engine_host.h"
#include "engine/mesh_codec.h"
#include "geom/ops.h"

namespace astra::engine {
namespace {

namespace pb = ::astra::cad::v1;

class InProcessEngine final : public EngineHost {
 public:
  Result<pb::MeshUpdate> scene(std::string_view name, std::uint32_t lod, pb::BufferCodec codec) override {
    if (name != "builtin:cube") return Error{ErrorCode::NotFound, "Unknown scene.", "scene name"};
    if (lod > kMaxLod) return Error{ErrorCode::InvalidInput, "Unknown level of detail.", "lod"};

    const std::lock_guard<std::mutex> lock(mutex_);
    const auto key = std::make_tuple(lod, static_cast<int>(codec));
    if (const auto it = cache_.find(key); it != cache_.end()) return it->second;

    auto cube = geom::makeBox(40.0, 40.0, 40.0);
    if (!cube) return cube.error();
    const LodParams p = lodParams(lod);
    auto mesh = geom::tessellate(cube.value(), geom::MeshParams{p.relativeLinear, p.angularRadians, true});
    if (!mesh) return mesh.error();
    auto body = encodeBody(mesh.value(), 1, cube.value().contentHash(), lod, codec);
    if (!body) return body.error();

    pb::MeshUpdate update;
    update.set_document_id("builtin:cube");
    update.set_revision(1);
    *update.add_upserted() = std::move(body.value());
    update.set_final(true);
    cache_.emplace(key, update);
    return update;
  }

 private:
  std::mutex mutex_;
  std::map<std::tuple<std::uint32_t, int>, pb::MeshUpdate> cache_;
};

}  // namespace

LodParams lodParams(std::uint32_t lod) {
  constexpr double deg = std::numbers::pi / 180.0;
  switch (lod) {
    case 0: return {0.005, 28.0 * deg};
    case 1: return {0.001, 12.0 * deg};
    default: return {0.0002, 6.0 * deg};
  }
}

std::unique_ptr<EngineHost> makeInProcessEngine() { return std::make_unique<InProcessEngine>(); }

}  // namespace astra::engine
