// Protocol state machine for one client connection, independent of transport
// so it can be unit-tested and fuzzed directly.
#pragma once
#include <cstdint>
#include <span>
#include <string>

#include "broker/config.h"
#include "engine/engine_host.h"

namespace astra::broker {

struct Reply {
  std::string bytes;   // serialized ServerMessage; empty = nothing to send
  bool close = false;  // close the connection after sending
};

class Session {
 public:
  Session(const Config& config, engine::EngineHost& engine);
  // Handles one inbound binary frame. Never throws on malformed input.
  Reply onMessage(std::span<const std::uint8_t> frame);
  bool authenticated() const { return authenticated_; }

 private:
  const Config& config_;
  engine::EngineHost& engine_;
  bool authenticated_ = false;
  ::astra::cad::v1::BufferCodec codec_ = ::astra::cad::v1::BUFFER_CODEC_RAW;
};

}  // namespace astra::broker
