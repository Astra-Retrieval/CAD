#pragma once
#include <cstdint>
#include <memory>

#include "base/result.h"
#include "broker/config.h"
#include "engine/engine_host.h"

namespace astra::broker {

class Server {
 public:
  Server(Config config, std::unique_ptr<engine::EngineHost> engine);
  ~Server();
  // Validates the configuration, binds, and starts listening. Returns the port.
  Result<std::uint16_t> start();
  // Blocks, serving connections on `threads` threads, until stop() is called.
  void run(unsigned threads);
  void stop();  // thread-safe; not for use inside a signal handler
  // Stops the server on SIGINT or SIGTERM. Call after start(), before run().
  void stopOnTerminationSignals();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace astra::broker
