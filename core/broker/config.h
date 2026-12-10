#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "base/secret.h"

namespace astra::broker {

enum class Mode { Sidecar, Server };

struct Config {
  Mode mode = Mode::Sidecar;
  std::string bindAddress = "127.0.0.1";
  std::uint16_t port = 0;                  // 0 = chosen by the OS
  SessionToken token;                      // sidecar per-session token, or server access token (M0)
  std::vector<std::string> allowedOrigins; // exact Origin values allowed to open the WebSocket
  std::filesystem::path staticDir;         // server mode: UI bundle; empty = no static files
  std::filesystem::path tlsCert, tlsKey;   // server mode: PEM files
  std::size_t maxMessageBytes = 1U << 20;  // inbound API message cap
  std::size_t maxConnections = 64;
};

constexpr std::uint32_t kProtocolMajor = 1;
constexpr std::uint32_t kProtocolMinor = 0;
inline constexpr const char* kCoreVersion = "0.1.0";

}  // namespace astra::broker
