// Secret-safe logging. The API accepts only a fixed message plus allow-listed
// field types (integers, booleans, and short identifier strings supplied by our
// own code). It has no overload for Secret<N>, buffers, or model data.
#pragma once
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <variant>

namespace astra::log {

enum class Level { Debug, Info, Warn, Error };

struct Field {
  std::string_view key;
  std::variant<std::int64_t, bool, std::string_view> value;
};

void setLevel(Level level);
// Writes one JSON line to stderr. Never writes to stdout, which the desktop
// shell reads for the sidecar's port announcement.
void write(Level level, std::string_view event, std::initializer_list<Field> fields = {});

inline void info(std::string_view e, std::initializer_list<Field> f = {}) { write(Level::Info, e, f); }
inline void warn(std::string_view e, std::initializer_list<Field> f = {}) { write(Level::Warn, e, f); }
inline void error(std::string_view e, std::initializer_list<Field> f = {}) { write(Level::Error, e, f); }

// Escapes a string for inclusion in JSON. Exposed for tests.
std::string jsonEscape(std::string_view s);

}  // namespace astra::log
