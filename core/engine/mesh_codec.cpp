#include "engine/mesh_codec.h"

#include <zstd.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace astra::engine {
namespace {

constexpr std::size_t kMaxDecodedBytes = std::size_t{1} << 30;  // 1 GiB guard on decode

template <class T>
void append(std::string& out, T v) {
  // The wire format is little-endian; all supported targets are little-endian
  // (asserted in CMake), so a byte copy is exact.
  char b[sizeof(T)];
  std::memcpy(b, &v, sizeof(T));
  out.append(b, sizeof(T));
}

Result<std::string> pack(std::string&& raw, pb::BufferCodec codec) {
  if (codec == pb::BUFFER_CODEC_RAW) return std::move(raw);
  std::string out(ZSTD_compressBound(raw.size()), '\0');
  const std::size_t n = ZSTD_compress(out.data(), out.size(), raw.data(), raw.size(), 3);
  if (ZSTD_isError(n) != 0U) return Error{ErrorCode::OperationFailed, "Compressing display data failed.", "zstd"};
  out.resize(n);
  return out;
}

Result<std::string> unpack(const std::string& in, pb::BufferCodec codec, std::size_t expected) {
  if (codec == pb::BUFFER_CODEC_RAW) {
    if (in.size() != expected) return Error{ErrorCode::InvalidInput, "Display data is malformed.", "raw size"};
    return in;
  }
  if (expected > kMaxDecodedBytes) return Error{ErrorCode::ResourceLimit, "Display data is too large.", "size"};
  std::string out(expected, '\0');
  const std::size_t n = ZSTD_decompress(out.data(), out.size(), in.data(), in.size());
  if (ZSTD_isError(n) != 0U || n != expected) {
    return Error{ErrorCode::InvalidInput, "Display data is malformed.", "zstd size"};
  }
  return out;
}

float signNotZero(float v) { return v >= 0.0F ? 1.0F : -1.0F; }

std::int8_t toSnorm8(float v) {
  return static_cast<std::int8_t>(std::lround(std::clamp(v, -1.0F, 1.0F) * 127.0F));
}

void setVec(pb::Vec3* v, const geom::Vec3& s) { v->set_x(s.x); v->set_y(s.y); v->set_z(s.z); }

}  // namespace

std::uint64_t provisionalTopoId(geom::SubShape s) {
  return (static_cast<std::uint64_t>(s.kind) << 32) | s.index;
}

void octEncode(float x, float y, float z, std::int8_t out[2]) {
  const float l1 = std::fabs(x) + std::fabs(y) + std::fabs(z);
  if (!(l1 > 0.0F) || !std::isfinite(l1)) { out[0] = 0; out[1] = 0; return; }
  float u = x / l1;
  float v = y / l1;
  if (z < 0.0F) {
    const float ou = (1.0F - std::fabs(v)) * signNotZero(u);
    const float ov = (1.0F - std::fabs(u)) * signNotZero(v);
    u = ou;
    v = ov;
  }
  out[0] = toSnorm8(u);
  out[1] = toSnorm8(v);
}

void octDecode(const std::int8_t in[2], float out[3]) {
  float x = static_cast<float>(in[0]) / 127.0F;
  float y = static_cast<float>(in[1]) / 127.0F;
  const float z = 1.0F - std::fabs(x) - std::fabs(y);
  if (z < 0.0F) {
    const float ox = (1.0F - std::fabs(y)) * signNotZero(x);
    const float oy = (1.0F - std::fabs(x)) * signNotZero(y);
    x = ox;
    y = oy;
  }
  const float len = std::sqrt(x * x + y * y + z * z);
  out[0] = x / len;
  out[1] = y / len;
  out[2] = z / len;
}

Result<pb::BodyMesh> encodeBody(const geom::TessellatedBody& body, std::uint64_t bodyId,
                                std::uint64_t contentHash, std::uint32_t lod, pb::BufferCodec codec) {
  if (codec != pb::BUFFER_CODEC_RAW && codec != pb::BUFFER_CODEC_ZSTD) {
    return Error{ErrorCode::InvalidInput, "Unsupported display data encoding.", "codec"};
  }
  const std::size_t vertexCount = body.positions.size() / 3;
  if (body.positions.size() % 3 != 0 || body.normals.size() != body.positions.size() ||
      body.indices.size() % 3 != 0 || body.edgePositions.size() % 3 != 0 ||
      vertexCount > std::numeric_limits<std::uint32_t>::max()) {
    return Error{ErrorCode::InvalidInput, "Display data is inconsistent.", "encodeBody sizes"};
  }

  pb::BodyMesh m;
  m.set_body_id(bodyId);
  m.set_content_hash(contentHash);
  m.set_lod(lod);
  setVec(m.mutable_bounds()->mutable_min(), body.bounds.min);
  setVec(m.mutable_bounds()->mutable_max(), body.bounds.max);
  m.mutable_appearance()->set_color_rgba(0x8FA3B8FFU);
  m.set_codec(codec);
  m.set_vertex_count(static_cast<std::uint32_t>(vertexCount));

  // Positions: quantize each axis to 16 bits within the bounding box. A
  // degenerate axis (flat body) maps to 0.
  const double lo[3] = {body.bounds.min.x, body.bounds.min.y, body.bounds.min.z};
  const double hi[3] = {body.bounds.max.x, body.bounds.max.y, body.bounds.max.z};
  std::string positions;
  positions.reserve(vertexCount * 6);
  for (std::size_t i = 0; i < body.positions.size(); ++i) {
    const std::size_t axis = i % 3;
    const double extent = hi[axis] - lo[axis];
    double q = extent > 0 ? (static_cast<double>(body.positions[i]) - lo[axis]) / extent * 65535.0 : 0.0;
    q = std::clamp(q, 0.0, 65535.0);
    append<std::uint16_t>(positions, static_cast<std::uint16_t>(std::lround(q)));
  }
  m.set_position_format(pb::POSITION_FORMAT_QUANTIZED_U16);

  std::string normals;
  normals.reserve(vertexCount * 2);
  for (std::size_t v = 0; v < vertexCount; ++v) {
    std::int8_t o[2];
    octEncode(body.normals[v * 3], body.normals[v * 3 + 1], body.normals[v * 3 + 2], o);
    append<std::int8_t>(normals, o[0]);
    append<std::int8_t>(normals, o[1]);
  }

  std::string indices;
  const bool wide = vertexCount > 65535;
  indices.reserve(body.indices.size() * (wide ? 4 : 2));
  for (const std::uint32_t idx : body.indices) {
    if (idx >= vertexCount) return Error{ErrorCode::InvalidInput, "Display data is inconsistent.", "index range"};
    if (wide) append<std::uint32_t>(indices, idx);
    else append<std::uint16_t>(indices, static_cast<std::uint16_t>(idx));
  }
  m.set_index_format(wide ? pb::INDEX_FORMAT_U32 : pb::INDEX_FORMAT_U16);
  m.set_index_count(static_cast<std::uint32_t>(body.indices.size()));

  std::string edges;
  edges.reserve(body.edgePositions.size() * 4);
  for (const float f : body.edgePositions) append<float>(edges, f);
  m.set_edge_point_count(static_cast<std::uint32_t>(body.edgePositions.size() / 3));

  auto store = [&](std::string raw, auto setter) -> Result<void> {
    auto packed = pack(std::move(raw), codec);
    if (!packed) return packed.error();
    (m.*setter)(std::move(packed.value()));
    return {};
  };
  using Setter = void (pb::BodyMesh::*)(std::string&&);
  if (auto r = store(std::move(positions), static_cast<Setter>(&pb::BodyMesh::set_positions)); !r) return r.error();
  if (auto r = store(std::move(normals), static_cast<Setter>(&pb::BodyMesh::set_normals)); !r) return r.error();
  if (auto r = store(std::move(indices), static_cast<Setter>(&pb::BodyMesh::set_indices)); !r) return r.error();
  if (auto r = store(std::move(edges), static_cast<Setter>(&pb::BodyMesh::set_edge_positions)); !r) return r.error();

  for (const auto& f : body.faces) {
    auto* o = m.add_faces();
    o->set_topo_id(provisionalTopoId(f.face));
    o->set_first_index(f.firstIndex);
    o->set_index_count(f.indexCount);
  }
  for (const auto& e : body.edges) {
    auto* o = m.add_edges();
    o->set_topo_id(provisionalTopoId(e.edge));
    o->set_first_point(e.firstPoint);
    o->set_point_count(e.pointCount);
  }
  for (const auto& v : body.vertices) {
    auto* o = m.add_vertices();
    o->set_topo_id(provisionalTopoId(v.vertex));
    setVec(o->mutable_position(), v.position);
  }
  return m;
}

Result<DecodedBody> decodeBody(const pb::BodyMesh& m) {
  const std::size_t vc = m.vertex_count();
  const std::size_t posStride = m.position_format() == pb::POSITION_FORMAT_FLOAT32 ? 12 : 6;
  const std::size_t idxStride = m.index_format() == pb::INDEX_FORMAT_U32 ? 4 : 2;
  auto pos = unpack(m.positions(), m.codec(), vc * posStride);
  auto nor = unpack(m.normals(), m.codec(), vc * 2);
  auto idx = unpack(m.indices(), m.codec(), std::size_t{m.index_count()} * idxStride);
  auto edg = unpack(m.edge_positions(), m.codec(), std::size_t{m.edge_point_count()} * 12);
  if (!pos) return pos.error();
  if (!nor) return nor.error();
  if (!idx) return idx.error();
  if (!edg) return edg.error();

  DecodedBody d;
  const double lo[3] = {m.bounds().min().x(), m.bounds().min().y(), m.bounds().min().z()};
  const double hi[3] = {m.bounds().max().x(), m.bounds().max().y(), m.bounds().max().z()};
  d.positions.resize(vc * 3);
  for (std::size_t i = 0; i < vc * 3; ++i) {
    if (posStride == 12) {
      std::memcpy(&d.positions[i], pos.value().data() + i * 4, 4);
    } else {
      std::uint16_t q = 0;
      std::memcpy(&q, pos.value().data() + i * 2, 2);
      d.positions[i] = static_cast<float>(lo[i % 3] + static_cast<double>(q) / 65535.0 * (hi[i % 3] - lo[i % 3]));
    }
  }
  d.normals.resize(vc * 3);
  for (std::size_t v = 0; v < vc; ++v) {
    std::int8_t o[2];
    std::memcpy(o, nor.value().data() + v * 2, 2);
    octDecode(o, &d.normals[v * 3]);
  }
  d.indices.resize(m.index_count());
  for (std::size_t i = 0; i < d.indices.size(); ++i) {
    if (idxStride == 4) std::memcpy(&d.indices[i], idx.value().data() + i * 4, 4);
    else { std::uint16_t s = 0; std::memcpy(&s, idx.value().data() + i * 2, 2); d.indices[i] = s; }
    if (d.indices[i] >= vc) return Error{ErrorCode::InvalidInput, "Display data is malformed.", "index range"};
  }
  d.edgePositions.resize(std::size_t{m.edge_point_count()} * 3);
  if (!d.edgePositions.empty()) std::memcpy(d.edgePositions.data(), edg.value().data(), edg.value().size());
  return d;
}

}  // namespace astra::engine
