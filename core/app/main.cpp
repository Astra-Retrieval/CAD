// astracad-core: one binary, several roles (ARCHITECTURE.md 4.1).
//
//   astracad-core sidecar [--origin <origin>]...
//       Desktop core. Reads the 64-hex-character session token from the first
//       line of stdin, binds 127.0.0.1 on an OS-chosen port, prints
//       {"port":N} on stdout, and exits when stdin closes.
//
//   astracad-core server --token-file <file> [--bind <ip>] [--port <n>]
//                        [--static-dir <dir>] [--tls-cert <pem> --tls-key <pem>]
//                        [--origin <origin>]...
//       Self-hosted core for the browser client.
//
//   astracad-core version
#include <google/protobuf/stubs/common.h>

#include <charconv>
#include <csignal>
#include <cstdio>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#include <io.h>
#endif

#include "base/log.h"
#include "base/secret.h"
#include "broker/server.h"
#include "engine/engine_host.h"
#include "geom/ops.h"

namespace {

using astra::broker::Config;
using astra::broker::Mode;

int usage() {
  (void)std::fputs(
      "usage:\n"
      "  astracad-core sidecar [--origin <origin>]...\n"
      "  astracad-core server --token-file <file> [--bind <ip>] [--port <n>] [--static-dir <dir>]\n"
      "                       [--tls-cert <pem> --tls-key <pem>] [--origin <origin>]...\n"
      "  astracad-core version\n",
      stderr);
  return 2;
}

int fail(const std::string& message) {
  (void)std::fprintf(stderr, "astracad-core: %s\n", message.c_str());
  return 1;
}

// Standard input is read with raw descriptor reads, never through stdio or
// iostreams: a thread blocked in a buffered read holds the stream lock, and
// process exit would then deadlock trying to flush that stream.
long readStdin(char* buffer, unsigned size) {
#if defined(__unix__) || defined(__APPLE__)
  return static_cast<long>(::read(0, buffer, size));
#else
  return static_cast<long>(::_read(0, buffer, size));
#endif
}

// Reads one line of at most `limit` characters, one byte at a time so nothing
// beyond the newline is consumed.
bool readStdinLine(std::string& out, std::size_t limit) {
  out.clear();
  char c = 0;
  while (readStdin(&c, 1) == 1) {
    if (c == '\n') return true;
    if (out.size() >= limit) return false;
    out.push_back(c);
  }
  return !out.empty();
}

std::string trim(std::string s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
  return s;
}

// Core dumps would contain decrypted model data and keys (SECURITY.md D-I2).
void disableCoreDumps() {
#if defined(__unix__) || defined(__APPLE__)
  const rlimit none{0, 0};
  setrlimit(RLIMIT_CORE, &none);
#endif
}

bool tokenFileIsPrivate(const std::string& path) {
#if defined(__unix__) || defined(__APPLE__)
  struct stat st {};
  if (stat(path.c_str(), &st) != 0) return false;
  return (st.st_mode & (S_IRWXG | S_IRWXO)) == 0;
#else
  (void)path;
  return true;
#endif
}

bool parseArgs(const std::vector<std::string_view>& args, Config& cfg, std::string& tokenFile, std::string& error) {
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string_view a = args[i];
    auto value = [&](std::string_view& out) {
      if (i + 1 >= args.size()) { error = "missing value for " + std::string(a); return false; }
      out = args[++i];
      return true;
    };
    std::string_view v;
    if (a == "--origin") { if (!value(v)) return false; cfg.allowedOrigins.emplace_back(v); }
    else if (cfg.mode == Mode::Server && a == "--bind") { if (!value(v)) return false; cfg.bindAddress = v; }
    else if (cfg.mode == Mode::Server && a == "--port") {
      if (!value(v)) return false;
      unsigned port = 0;
      const auto r = std::from_chars(v.data(), v.data() + v.size(), port);
      if (r.ec != std::errc() || r.ptr != v.data() + v.size() || port > 65535) { error = "invalid port"; return false; }
      cfg.port = static_cast<std::uint16_t>(port);
    }
    else if (cfg.mode == Mode::Server && a == "--token-file") { if (!value(v)) return false; tokenFile = v; }
    else if (cfg.mode == Mode::Server && a == "--static-dir") { if (!value(v)) return false; cfg.staticDir = v; }
    else if (cfg.mode == Mode::Server && a == "--tls-cert") { if (!value(v)) return false; cfg.tlsCert = v; }
    else if (cfg.mode == Mode::Server && a == "--tls-key") { if (!value(v)) return false; cfg.tlsKey = v; }
    else { error = "unknown option " + std::string(a); return false; }
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  GOOGLE_PROTOBUF_VERIFY_VERSION;
  if (argc < 2) return usage();
  const std::string_view role = argv[1];
  if (role == "version") {
    std::printf("astracad-core %s (kernel: OCCT %s)\n", astra::broker::kCoreVersion, astra::geom::kernelVersion());
    return 0;
  }
  if (role != "sidecar" && role != "server") return usage();

  disableCoreDumps();
  if (!astra::cryptoInit()) return fail("the cryptography library could not be initialized");

  Config cfg;
  cfg.mode = role == "sidecar" ? Mode::Sidecar : Mode::Server;
  std::string tokenFile;
  std::string error;
  if (!parseArgs({argv + 2, argv + argc}, cfg, tokenFile, error)) return fail(error);

  std::string tokenHex;
  if (cfg.mode == Mode::Sidecar) {
    if (cfg.allowedOrigins.empty()) {
      cfg.allowedOrigins = {"tauri://localhost", "http://tauri.localhost", "https://tauri.localhost"};
    }
    // The token arrives on stdin so it never appears in the process list.
    if (!readStdinLine(tokenHex, 128)) return fail("no session token was provided on standard input");
  } else {
    if (tokenFile.empty()) return fail("server mode requires --token-file");
    if (!tokenFileIsPrivate(tokenFile)) {
      return fail("the token file must exist and be readable by its owner only (chmod 600)");
    }
    std::ifstream in(tokenFile);
    if (!std::getline(in, tokenHex)) return fail("the token file could not be read");
  }
  auto token = astra::SessionToken::fromHex(trim(std::move(tokenHex)));
  if (!token) return fail("the token must be exactly 64 hexadecimal characters");
  cfg.token = std::move(*token);

  astra::broker::Server server(std::move(cfg), astra::engine::makeInProcessEngine());
  const auto port = server.start();
  if (!port) return fail(port.error().userMessage);
  server.stopOnTerminationSignals();

  // The shell waits for this line; failing to deliver it is fatal.
  if (std::printf("{\"port\":%u}\n", static_cast<unsigned>(port.value())) < 0 || std::fflush(stdout) != 0) {
    return fail("the port could not be reported on standard output");
  }
  astra::log::info("listening", {{"port", static_cast<std::int64_t>(port.value())}});

  // The watcher thread outlives run(): it may still be blocked reading stdin
  // when the process shuts down. The gate makes sure it never touches the
  // server after main has started tearing it down.
  struct Gate {
    std::mutex mutex;
    astra::broker::Server* server = nullptr;
  };
  const auto gate = std::make_shared<Gate>();
  gate->server = &server;
  if (role == "sidecar") {
    // When the desktop shell exits, stdin closes and the core must not linger
    // with keys in memory.
    std::thread([gate] {
      char sink[64];
      while (readStdin(sink, sizeof sink) > 0) {}
      const std::lock_guard<std::mutex> lock(gate->mutex);
      if (gate->server != nullptr) gate->server->stop();
    }).detach();
  }

  server.run(std::max(2U, std::thread::hardware_concurrency()));
  {
    const std::lock_guard<std::mutex> lock(gate->mutex);
    gate->server = nullptr;
  }
  return 0;
}
