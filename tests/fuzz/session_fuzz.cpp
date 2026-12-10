// Fuzzes the API session state machine with arbitrary client frames.
//
// The first input byte chooses whether the session starts authenticated, so
// the fuzzer reaches the post-handshake handlers without having to guess a
// 32-byte token. The rest is split into frames by a 2-byte length prefix.
// Properties: no crash, no sanitizer report, and an unauthenticated session
// never returns scene data.
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <span>
#include <string>

#include "base/secret.h"
#include "broker/session.h"
#include "astra/cad/v1/envelope.pb.h"

namespace {
namespace api = ::astra::cad::v1;
using namespace astra;

const char* const kTokenHex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";

struct World {
  broker::Config config;
  std::unique_ptr<engine::EngineHost> engine;
  World() {
    if (!cryptoInit()) std::abort();
    config.token = std::move(*SessionToken::fromHex(kTokenHex));
    engine = engine::makeInProcessEngine();
  }
};

World& world() {
  static World w;
  return w;
}
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  if (size == 0) return 0;
  World& w = world();
  broker::Session session(w.config, *w.engine);

  const bool preAuthenticate = (data[0] & 1U) != 0;
  ++data;
  --size;
  if (preAuthenticate) {
    api::ClientMessage hello;
    hello.set_request_id(1);
    hello.mutable_hello()->set_protocol_major(broker::kProtocolMajor);
    std::string raw;
    for (int i = 0; i < 32; ++i) raw.push_back(static_cast<char>(i));
    hello.mutable_hello()->set_token(raw);
    const std::string bytes = hello.SerializeAsString();
    const broker::Reply r = session.onMessage({reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()});
    if (r.close || !session.authenticated()) std::abort();  // the harness itself is broken
  }

  while (size >= 2) {
    std::size_t length = static_cast<std::size_t>(data[0]) | (static_cast<std::size_t>(data[1]) << 8U);
    data += 2;
    size -= 2;
    if (length > size) length = size;
    const bool wasAuthenticated = session.authenticated();
    const broker::Reply reply = session.onMessage(std::span<const std::uint8_t>(data, length));
    data += length;
    size -= length;

    if (!reply.bytes.empty()) {
      api::ServerMessage out;
      if (!out.ParseFromString(reply.bytes)) std::abort();  // the core must never emit garbage
      // The security invariant: no model data before authentication.
      if (!wasAuthenticated && out.has_mesh_update()) std::abort();
    }
    if (reply.close) break;
  }
  return 0;
}
