#include "base/log.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>

namespace astra::log {
namespace {
std::atomic<Level> gLevel{Level::Info};
std::mutex gMutex;
const char* name(Level l) {
  switch (l) {
    case Level::Debug: return "debug";
    case Level::Info: return "info";
    case Level::Warn: return "warn";
    case Level::Error: return "error";
  }
  return "info";
}
}  // namespace

void setLevel(Level level) { gLevel.store(level); }

std::string jsonEscape(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 2);
  for (const char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    if (c == '"' || c == '\\') { out.push_back('\\'); out.push_back(ch); }
    else if (c < 0x20 || c == 0x7f) {
      char buf[8];
      (void)std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
      out += buf;
    } else out.push_back(ch);
  }
  return out;
}

void write(Level level, std::string_view event, std::initializer_list<Field> fields) {
  if (level < gLevel.load()) return;
  const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
  std::string line = "{\"t\":" + std::to_string(now) + ",\"level\":\"" + name(level) +
                     "\",\"event\":\"" + jsonEscape(event) + "\"";
  for (const Field& f : fields) {
    line += ",\"" + jsonEscape(f.key) + "\":";
    if (const auto* i = std::get_if<std::int64_t>(&f.value)) line += std::to_string(*i);
    else if (const auto* b = std::get_if<bool>(&f.value)) line += *b ? "true" : "false";
    else line += "\"" + jsonEscape(std::get<std::string_view>(f.value)) + "\"";
  }
  line += "}\n";
  const std::lock_guard<std::mutex> lock(gMutex);
  (void)std::fwrite(line.data(), 1, line.size(), stderr);
}

}  // namespace astra::log
