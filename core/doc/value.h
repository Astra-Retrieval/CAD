// Property values of document objects (ARCHITECTURE.md 6). The set of types
// is closed. A Value is plain data: it is validated at every boundary (JSON,
// protobuf, transaction) and never trusted before that.
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "base/result.h"
#include "geom/types.h"

namespace astra::cad::v1 {
class PropertyValue;
}

namespace astra::doc {

// Identifier of an object inside one document. Never reused. 0 is "none".
using ObjectId = std::uint64_t;

enum class Dimension : std::uint8_t { None, Length, Angle, Mass, Area, Volume, Density };

struct EnumValue {
  std::string value;
  bool operator==(const EnumValue&) const = default;
};

// A number with a physical dimension, stored in internal units (mm, rad, kg).
// `expression` is kept as text only; expression-driven dependencies arrive
// with the parameter engine (DECISIONS D-034).
struct Quantity {
  double value = 0;
  Dimension dimension = Dimension::None;
  std::string displayUnit;
  std::string expression;
  bool operator==(const Quantity&) const = default;
};

struct Placement {
  geom::Vec3 position;
  std::array<double, 4> rotation{0, 0, 0, 1};  // unit quaternion x, y, z, w
};

struct ObjectRef {
  ObjectId id = 0;  // 0: no object referenced
  bool operator==(const ObjectRef&) const = default;
};

struct ObjectRefList {
  std::vector<ObjectId> ids;
  bool operator==(const ObjectRefList&) const = default;
};

// Reference to a sub-shape of another object by persistent name. The name is
// opaque until topological naming lands in M3.
struct TopoRef {
  ObjectId object = 0;
  std::string name;
  bool operator==(const TopoRef&) const = default;
};

struct TopoRefList {
  std::vector<TopoRef> refs;
  bool operator==(const TopoRefList&) const = default;
};

struct Table {
  std::vector<std::string> columns;
  std::vector<std::vector<std::string>> rows;
  bool operator==(const Table&) const = default;
};

// Free-form JSON, always held as canonical text (sorted keys, no whitespace).
struct JsonValue {
  std::string text = "null";
  bool operator==(const JsonValue&) const = default;
};

// The order here is the order of the alternatives in Value.
enum class PropertyType : std::uint8_t {
  Bool, Int, Float, String, Enum, Quantity, Vec3, Placement,
  ObjectRef, ObjectRefList, TopoRef, TopoRefList, Table, Json,
};

using Value = std::variant<bool, std::int64_t, double, std::string, EnumValue, Quantity, geom::Vec3,
                           Placement, ObjectRef, ObjectRefList, TopoRef, TopoRefList, Table, JsonValue>;

using PropertyMap = std::map<std::string, Value, std::less<>>;

inline PropertyType typeOf(const Value& v) { return static_cast<PropertyType>(v.index()); }
std::string_view typeName(PropertyType type);
std::string_view dimensionName(Dimension dimension);

// Limits applied by validation. They bound memory use for hostile input.
inline constexpr std::size_t kMaxStringBytes = 1U << 20U;
inline constexpr std::size_t kMaxListItems = 1U << 16U;
inline constexpr std::size_t kMaxNameBytes = 256;
inline constexpr int kMaxJsonDepth = 64;

// Structural validity: finite numbers, unit quaternion, valid UTF-8, sizes
// within limits, rectangular tables, canonical JSON text.
Result<void> validate(const Value& value);

// Identity for change detection: bitwise on numbers, so -0.0 differs from 0.0
// and a value always equals itself. Not a geometric comparison.
bool identical(const Value& a, const Value& b);

// True when `text` is well-formed UTF-8 without surrogates or overlong forms.
bool isValidUtf8(std::string_view text);

// Names of objects and properties: valid UTF-8, 1..kMaxNameBytes bytes, no
// control characters.
Result<void> validateName(std::string_view name);

// Order-sensitive 64-bit hash of a value (FNV-1a over a canonical encoding).
// Used for early cut-off, never for security.
std::uint64_t hashValue(const Value& value, std::uint64_t seed);
std::uint64_t hashBytes(std::string_view bytes, std::uint64_t seed);
inline constexpr std::uint64_t kHashSeed = 1469598103934665603ULL;

// --- JSON ------------------------------------------------------------------
// A value is written as {"type": "<name>", "value": ...}. Integers beyond
// 2^53 and all object ids are written as decimal strings so that no JSON
// reader loses precision (DECISIONS D-033).
std::string toJson(const Value& value);
Result<Value> fromJson(std::string_view text);

// Parses and re-serializes free JSON into canonical text. Rejects duplicate
// keys, nesting deeper than kMaxJsonDepth, and invalid UTF-8.
Result<std::string> canonicalJson(std::string_view text);

// --- Protobuf --------------------------------------------------------------
void toProto(const Value& value, cad::v1::PropertyValue& out);
Result<Value> fromProto(const cad::v1::PropertyValue& in);

}  // namespace astra::doc
