// Fuzzes static-file path resolution and the Origin check. Property: whatever
// the request target is, the resolved file stays inside the served directory.
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include "broker/http.h"

namespace {
namespace fs = std::filesystem;

struct Tree {
  fs::path root, outside;
  Tree() {
    const fs::path base = fs::temp_directory_path() / "astra_http_fuzz";
    fs::remove_all(base);
    root = base / "www";
    outside = base / "secret.txt";
    fs::create_directories(root / "assets");
    std::ofstream(root / "index.html") << "<!doctype html>";
    std::ofstream(root / "assets" / "app.js") << "0";
    std::ofstream(outside) << "secret";
    std::error_code ignored;
    fs::create_symlink(outside, root / "link.txt", ignored);
    root = fs::canonical(root);
  }
};

const Tree& tree() {
  static Tree t;
  return t;
}
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const Tree& t = tree();
  const std::string_view input(reinterpret_cast<const char*>(data), size);

  if (const auto file = astra::broker::resolveStatic(t.root, input)) {
    std::error_code ec;
    const fs::path real = fs::canonical(*file, ec);
    if (ec) std::abort();
    const auto rel = real.lexically_relative(t.root);
    if (rel.empty() || *rel.begin() == "..") std::abort();  // escaped the served directory
  }

  // Split the input into an Origin and a Host for the origin check.
  const std::size_t cut = input.find('\n');
  astra::broker::Config sidecar;
  sidecar.allowedOrigins = {"tauri://localhost"};
  const std::string_view origin = input.substr(0, cut);
  const std::string_view host = cut == std::string_view::npos ? std::string_view{} : input.substr(cut + 1);
  if (astra::broker::originAllowed(sidecar, origin, host, false) && origin != "tauri://localhost") std::abort();
  astra::broker::Config server;
  server.mode = astra::broker::Mode::Server;
  (void)astra::broker::originAllowed(server, origin, host, true);
  return 0;
}
