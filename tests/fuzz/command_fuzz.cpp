// Fuzzes the command pipeline: each line of the input is one command of a
// session. Invariants: no crash, exactly one recorded event per command, every
// event round-trips, and the recording replays to the identical model.
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

#include "doc/command.h"

namespace {

struct Session {
  astra::doc::Document doc{astra::doc::TypeRegistry::builtin()};
  std::string log;
  std::size_t events = 0;
  astra::doc::CommandPipeline pipeline{doc, options()};
  astra::doc::PipelineOptions options() {
    astra::doc::PipelineOptions o;
    o.record = [this](std::string_view line) {
      log.append(line).push_back('\n');
      ++events;
      const auto e = astra::doc::Event::fromJson(line);
      if (!e.ok() || e.value().toJson() != line) std::abort();
    };
    o.recompute.threads = 1;
    return o;
  }
};

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  std::string_view rest(reinterpret_cast<const char*>(data), size);  // NOLINT
  Session first;
  std::size_t commands = 0;
  while (!rest.empty() && commands < 64) {
    const std::size_t end = rest.find('\n');
    const std::string_view line = rest.substr(0, end);
    rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
    (void)first.pipeline.execute(line, astra::doc::Actor{"fuzz"});
    ++commands;
  }
  if (first.events != commands) std::abort();
  Session second;
  const auto report = astra::doc::replay(first.log, second.pipeline);
  if (!report.ok() || report.value().commands != commands) std::abort();
  if (!astra::doc::sameModel(first.doc.snapshot()->model, second.doc.snapshot()->model)) std::abort();
  return 0;
}
