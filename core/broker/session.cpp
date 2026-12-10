#include "broker/session.h"

#include <sodium.h>

#include <algorithm>

#include "astra/cad/v1/envelope.pb.h"
#include "base/log.h"
#include "geom/ops.h"

namespace astra::broker {
namespace {

namespace pb = ::astra::cad::v1;

Reply fail(std::uint64_t requestId, pb::Error::Code code, const char* message, bool close) {
  pb::ServerMessage m;
  m.set_request_id(requestId);
  m.mutable_error()->set_code(code);
  m.mutable_error()->set_message(message);
  return Reply{m.SerializeAsString(), close};
}

std::string newSessionId() {
  unsigned char raw[16];
  randombytes_buf(raw, sizeof raw);
  char hex[sizeof raw * 2 + 1];
  sodium_bin2hex(hex, sizeof hex, raw, sizeof raw);
  return hex;
}

pb::Error::Code toWire(ErrorCode c) {
  switch (c) {
    case ErrorCode::InvalidInput: return pb::Error::CODE_INVALID_MESSAGE;
    case ErrorCode::NotFound: return pb::Error::CODE_NOT_FOUND;
    case ErrorCode::Denied: return pb::Error::CODE_DENIED_BY_POLICY;
    case ErrorCode::Cancelled: return pb::Error::CODE_CANCELLED;
    default: return pb::Error::CODE_FAILED;
  }
}

}  // namespace

Session::Session(const Config& config, engine::EngineHost& engine) : config_(config), engine_(engine) {}

Reply Session::onMessage(std::span<const std::uint8_t> frame) {
  if (frame.empty() || frame.size() > config_.maxMessageBytes) {
    return fail(0, pb::Error::CODE_INVALID_MESSAGE, "The message could not be read.", true);
  }
  pb::ClientMessage in;
  if (!in.ParseFromArray(frame.data(), static_cast<int>(frame.size()))) {
    return fail(0, pb::Error::CODE_INVALID_MESSAGE, "The message could not be read.", true);
  }
  const std::uint64_t id = in.request_id();

  if (!authenticated_) {
    // The first message must be a valid Hello. Every failure looks the same to
    // the client and closes the connection.
    if (in.body_case() != pb::ClientMessage::kHello) {
      log::warn("auth_failed", {{"reason", std::string_view("no_hello")}});
      return fail(id, pb::Error::CODE_UNAUTHENTICATED, "Not authenticated.", true);
    }
    const pb::Hello& hello = in.hello();
    if (hello.protocol_major() != kProtocolMajor) {
      return fail(id, pb::Error::CODE_UNSUPPORTED_VERSION,
                  "This client version is not compatible with the CAD core.", true);
    }
    const std::string& token = hello.token();
    const std::span<const std::uint8_t> tokenBytes(reinterpret_cast<const std::uint8_t*>(token.data()),
                                                   token.size());
    if (!config_.token.equals(tokenBytes)) {
      log::warn("auth_failed", {{"reason", std::string_view("token")}});
      return fail(id, pb::Error::CODE_UNAUTHENTICATED, "Not authenticated.", true);
    }
    if (hello.codecs_size() > 8) {
      return fail(id, pb::Error::CODE_INVALID_MESSAGE, "The message could not be read.", true);
    }
    authenticated_ = true;
    // Loopback transfer is a memory copy, so the sidecar never compresses.
    const bool clientZstd =
        std::find(hello.codecs().begin(), hello.codecs().end(), pb::MESH_CODEC_ZSTD) != hello.codecs().end();
    const bool useZstd = config_.mode == Mode::Server && clientZstd;
    codec_ = useZstd ? pb::BUFFER_CODEC_ZSTD : pb::BUFFER_CODEC_RAW;

    pb::ServerMessage out;
    out.set_request_id(id);
    auto* ack = out.mutable_hello_ack();
    ack->set_protocol_major(kProtocolMajor);
    ack->set_protocol_minor(kProtocolMinor);
    ack->set_session_id(newSessionId());
    ack->set_codec(useZstd ? pb::MESH_CODEC_ZSTD : pb::MESH_CODEC_RAW);
    ack->set_core_version(kCoreVersion);
    ack->set_kernel_version(geom::kernelVersion());
    ack->set_mode(config_.mode == Mode::Server ? pb::CORE_MODE_SERVER : pb::CORE_MODE_SIDECAR);
    log::info("session_open", {{"mode", std::string_view(config_.mode == Mode::Server ? "server" : "sidecar")}});
    return Reply{out.SerializeAsString(), false};
  }

  switch (in.body_case()) {
    case pb::ClientMessage::kPing: {
      pb::ServerMessage out;
      out.set_request_id(id);
      out.mutable_pong()->set_nonce(in.ping().nonce());
      return Reply{out.SerializeAsString(), false};
    }
    case pb::ClientMessage::kRequestScene: {
      const pb::RequestScene& rq = in.request_scene();
      if (rq.scene().size() > 64 || rq.lod() > engine::kMaxLod) {
        return fail(id, pb::Error::CODE_INVALID_MESSAGE, "The request is not valid.", false);
      }
      auto scene = engine_.scene(rq.scene(), rq.lod(), codec_);
      if (!scene) return fail(id, toWire(scene.error().code), scene.error().userMessage.c_str(), false);
      pb::ServerMessage out;
      out.set_request_id(id);
      *out.mutable_mesh_update() = std::move(scene.value());
      return Reply{out.SerializeAsString(), false};
    }
    case pb::ClientMessage::kHello:
    case pb::ClientMessage::BODY_NOT_SET:
      return fail(id, pb::Error::CODE_INVALID_MESSAGE, "The request is not valid.", true);
  }
  return fail(id, pb::Error::CODE_INVALID_MESSAGE, "The request is not valid.", true);
}

}  // namespace astra::broker
