#include "doc/value.h"

#include <bit>
#include <charconv>
#include <cmath>
#include <set>

#include "base/tolerance.h"
#include "doc/json_util.h"

namespace astra::doc {

namespace {

constexpr std::array<std::string_view, 14> kTypeNames{
    "Bool", "Int", "Float", "String", "Enum", "Quantity", "Vec3", "Placement",
    "ObjectRef", "ObjectRefList", "TopoRef", "TopoRefList", "Table", "Json"};
constexpr std::array<std::string_view, 7> kDimensionNames{"None", "Length", "Angle", "Mass", "Area", "Volume", "Density"};
constexpr std::int64_t kMaxSafeInteger = 9007199254740992LL;  // 2^53

using detail::invalid;

Error badValue(std::string detail) { return invalid("The value is not valid.", std::move(detail)); }

bool finite(const geom::Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

Result<void> validText(std::string_view s, std::string_view what) {
  if (s.size() > kMaxStringBytes) return badValue(std::string(what) + " is too long");
  if (!isValidUtf8(s)) return badValue(std::string(what) + " is not valid UTF-8");
  return {};
}

struct Validator {
  Result<void> operator()(bool) const { return {}; }
  Result<void> operator()(std::int64_t) const { return {}; }
  Result<void> operator()(double v) const {
    if (!std::isfinite(v)) return invalid("A number must be finite.", "non-finite Float");
    return {};
  }
  Result<void> operator()(const std::string& v) const { return validText(v, "String"); }
  Result<void> operator()(const EnumValue& v) const {
    if (v.value.empty()) return badValue("empty Enum");
    return validateName(v.value);
  }
  Result<void> operator()(const Quantity& v) const {
    if (!std::isfinite(v.value)) return invalid("A number must be finite.", "non-finite Quantity");
    if (v.displayUnit.size() > kMaxNameBytes || !isValidUtf8(v.displayUnit)) return badValue("Quantity unit");
    return validText(v.expression, "Quantity expression");
  }
  Result<void> operator()(const geom::Vec3& v) const {
    if (!finite(v)) return invalid("A number must be finite.", "non-finite Vec3");
    return {};
  }
  Result<void> operator()(const Placement& v) const {
    const auto& q = v.rotation;
    const double norm2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    if (!finite(v.position) || !std::isfinite(norm2)) {
      return invalid("A number must be finite.", "non-finite Placement");
    }
    if (std::abs(norm2 - 1.0) > tol::kModelAngular) {
      return invalid("The rotation of a placement must be a unit quaternion.", "Placement rotation norm");
    }
    return {};
  }
  Result<void> operator()(const ObjectRef&) const { return {}; }
  Result<void> operator()(const ObjectRefList& v) const {
    if (v.ids.size() > kMaxListItems) return badValue("ObjectRefList too long");
    for (const ObjectId id : v.ids) {
      if (id == 0) return badValue("ObjectRefList contains the null id");
    }
    return {};
  }
  Result<void> operator()(const TopoRef& v) const {
    if (v.object == 0) return v.name.empty() ? Result<void>{} : Result<void>{badValue("TopoRef name without object")};
    return validText(v.name, "TopoRef name");
  }
  Result<void> operator()(const TopoRefList& v) const {
    if (v.refs.size() > kMaxListItems) return badValue("TopoRefList too long");
    for (const TopoRef& r : v.refs) {
      if (r.object == 0) return badValue("TopoRefList contains the null id");
      if (auto ok = validText(r.name, "TopoRef name"); !ok) return ok;
    }
    return {};
  }
  Result<void> operator()(const Table& v) const {
    if (v.columns.size() > kMaxListItems || v.rows.size() > kMaxListItems) return badValue("Table too large");
    std::size_t bytes = 0;
    for (const auto& c : v.columns) {
      if (auto ok = validText(c, "Table column"); !ok) return ok;
      bytes += c.size();
    }
    for (const auto& row : v.rows) {
      if (row.size() != v.columns.size()) return invalid("Every table row needs one cell per column.", "ragged Table");
      for (const auto& cell : row) {
        if (auto ok = validText(cell, "Table cell"); !ok) return ok;
        bytes += cell.size();
      }
    }
    if (bytes > 16 * kMaxStringBytes) return badValue("Table too large");
    return {};
  }
  Result<void> operator()(const JsonValue& v) const {
    if (v.text.size() > kMaxStringBytes) return badValue("Json too long");
    auto canon = canonicalJson(v.text);
    if (!canon) return canon.error();
    if (canon.value() != v.text) return badValue("Json text is not canonical");
    return {};
  }
};

std::uint64_t bits(double v) { return std::bit_cast<std::uint64_t>(v); }
bool same(double a, double b) { return bits(a) == bits(b); }
bool same(const geom::Vec3& a, const geom::Vec3& b) { return same(a.x, b.x) && same(a.y, b.y) && same(a.z, b.z); }

struct Identical {
  template <class T>
  bool operator()(const T& a, const T& b) const { return a == b; }
  bool operator()(double a, double b) const { return same(a, b); }
  bool operator()(const Quantity& a, const Quantity& b) const {
    return same(a.value, b.value) && a.dimension == b.dimension && a.displayUnit == b.displayUnit &&
           a.expression == b.expression;
  }
  bool operator()(const geom::Vec3& a, const geom::Vec3& b) const { return same(a, b); }
  bool operator()(const Placement& a, const Placement& b) const {
    return same(a.position, b.position) && same(a.rotation[0], b.rotation[0]) && same(a.rotation[1], b.rotation[1]) &&
           same(a.rotation[2], b.rotation[2]) && same(a.rotation[3], b.rotation[3]);
  }
  template <class T, class U>
  bool operator()(const T&, const U&) const { return false; }
};

// FNV-1a.
struct Hasher {
  std::uint64_t h;
  void bytes(std::string_view s) {
    for (const char c : s) {
      h ^= static_cast<unsigned char>(c);
      h *= 1099511628211ULL;
    }
  }
  void u64(std::uint64_t v) {
    for (unsigned i = 0; i < 8; ++i) {
      h ^= (v >> (8U * i)) & 0xFFU;
      h *= 1099511628211ULL;
    }
  }
  void str(std::string_view s) { u64(s.size()); bytes(s); }
  void operator()(bool v) { u64(v ? 1 : 0); }
  void operator()(std::int64_t v) { u64(static_cast<std::uint64_t>(v)); }
  void operator()(double v) { u64(bits(v)); }
  void operator()(const std::string& v) { str(v); }
  void operator()(const EnumValue& v) { str(v.value); }
  void operator()(const Quantity& v) {
    u64(bits(v.value)); u64(static_cast<std::uint64_t>(v.dimension)); str(v.displayUnit); str(v.expression);
  }
  void operator()(const geom::Vec3& v) { u64(bits(v.x)); u64(bits(v.y)); u64(bits(v.z)); }
  void operator()(const Placement& v) {
    (*this)(v.position);
    for (const double q : v.rotation) u64(bits(q));
  }
  void operator()(const ObjectRef& v) { u64(v.id); }
  void operator()(const ObjectRefList& v) {
    u64(v.ids.size());
    for (const ObjectId id : v.ids) u64(id);
  }
  void operator()(const TopoRef& v) { u64(v.object); str(v.name); }
  void operator()(const TopoRefList& v) {
    u64(v.refs.size());
    for (const TopoRef& r : v.refs) (*this)(r);
  }
  void operator()(const Table& v) {
    u64(v.columns.size());
    for (const auto& c : v.columns) str(c);
    u64(v.rows.size());
    for (const auto& row : v.rows) {
      for (const auto& cell : row) str(cell);
    }
  }
  void operator()(const JsonValue& v) { str(v.text); }
};

}  // namespace

std::string_view typeName(PropertyType type) { return kTypeNames.at(static_cast<std::size_t>(type)); }
std::string_view dimensionName(Dimension d) { return kDimensionNames.at(static_cast<std::size_t>(d)); }

Result<void> validate(const Value& value) { return std::visit(Validator{}, value); }

bool identical(const Value& a, const Value& b) { return std::visit(Identical{}, a, b); }

bool isValidUtf8(std::string_view s) {
  std::size_t i = 0;
  const auto cont = [&](std::size_t k) {
    return k < s.size() && (static_cast<unsigned char>(s[k]) & 0xC0U) == 0x80U;
  };
  while (i < s.size()) {
    const auto c = static_cast<unsigned char>(s[i]);
    if (c < 0x80U) { ++i; continue; }
    if (c >= 0xC2U && c <= 0xDFU) {
      if (!cont(i + 1)) return false;
      i += 2;
    } else if (c >= 0xE0U && c <= 0xEFU) {
      if (!cont(i + 1) || !cont(i + 2)) return false;
      const auto c1 = static_cast<unsigned char>(s[i + 1]);
      if (c == 0xE0U && c1 < 0xA0U) return false;   // overlong
      if (c == 0xEDU && c1 >= 0xA0U) return false;  // surrogate
      i += 3;
    } else if (c >= 0xF0U && c <= 0xF4U) {
      if (!cont(i + 1) || !cont(i + 2) || !cont(i + 3)) return false;
      const auto c1 = static_cast<unsigned char>(s[i + 1]);
      if (c == 0xF0U && c1 < 0x90U) return false;   // overlong
      if (c == 0xF4U && c1 >= 0x90U) return false;  // beyond U+10FFFF
      i += 4;
    } else {
      return false;
    }
  }
  return true;
}

Result<void> validateName(std::string_view name) {
  if (name.empty() || name.size() > kMaxNameBytes) {
    return invalid("A name must have between 1 and 256 bytes.", "name length");
  }
  if (!isValidUtf8(name)) return invalid("A name must be valid text.", "name is not UTF-8");
  for (const char c : name) {
    const auto u = static_cast<unsigned char>(c);
    if (u < 0x20U || u == 0x7FU) return invalid("A name must not contain control characters.", "name control char");
  }
  return {};
}

std::uint64_t hashValue(const Value& value, std::uint64_t seed) {
  Hasher h{seed};
  h.u64(value.index());
  std::visit(h, value);
  return h.h;
}

std::uint64_t hashBytes(std::string_view bytes, std::uint64_t seed) {
  Hasher h{seed};
  h.str(bytes);
  return h.h;
}

// --- JSON ------------------------------------------------------------------
namespace detail {

Result<Json> parseStrict(std::string_view text) {
  bool duplicate = false;
  bool tooDeep = false;
  std::vector<std::set<std::string, std::less<>>> keys;
  const Json::parser_callback_t cb = [&](int depth, Json::parse_event_t event, Json& parsed) {
    switch (event) {
      case Json::parse_event_t::object_start:
        keys.emplace_back();
        [[fallthrough]];
      case Json::parse_event_t::array_start:
        if (depth >= kMaxJsonDepth) tooDeep = true;
        break;
      case Json::parse_event_t::object_end:
        if (!keys.empty()) keys.pop_back();
        break;
      case Json::parse_event_t::key:
        if (!keys.empty() && !keys.back().insert(parsed.get<std::string>()).second) duplicate = true;
        break;
      default:
        break;
    }
    return !tooDeep;
  };
  Json j = Json::parse(text.begin(), text.end(), cb, false);
  if (tooDeep) return invalid("The data is nested too deeply.", "JSON depth limit");
  if (duplicate) return invalid("The data contains a repeated key.", "JSON duplicate key");
  if (j.is_discarded()) return invalid("The data is not valid JSON.", "JSON parse error");
  return j;
}

std::string idToString(ObjectId id) { return std::to_string(id); }

Result<ObjectId> idFromJson(const Json& j) {
  if (!j.is_string()) return invalid("An object id must be a decimal string.", "id not a string");
  const auto& s = j.get_ref<const std::string&>();
  ObjectId id = 0;
  const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), id);
  if (ec != std::errc{} || end != s.data() + s.size() || s.empty() || (s.size() > 1 && s[0] == '0')) {
    return invalid("An object id must be a decimal string.", "id not canonical decimal");
  }
  return id;
}

namespace {

Json vec3Json(const geom::Vec3& v) { return Json::array({v.x, v.y, v.z}); }
Json topoJson(const TopoRef& r) { return Json{{"object", idToString(r.object)}, {"name", r.name}}; }

struct ToJson {
  Json operator()(bool v) const { return v; }
  Json operator()(std::int64_t v) const {
    if (v > kMaxSafeInteger || v < -kMaxSafeInteger) return std::to_string(v);
    return v;
  }
  Json operator()(double v) const { return v; }
  Json operator()(const std::string& v) const { return v; }
  Json operator()(const EnumValue& v) const { return v.value; }
  Json operator()(const Quantity& v) const {
    return Json{{"value", v.value}, {"dimension", dimensionName(v.dimension)}, {"unit", v.displayUnit},
                {"expression", v.expression}};
  }
  Json operator()(const geom::Vec3& v) const { return vec3Json(v); }
  Json operator()(const Placement& v) const {
    return Json{{"position", vec3Json(v.position)},
                {"rotation", Json::array({v.rotation[0], v.rotation[1], v.rotation[2], v.rotation[3]})}};
  }
  Json operator()(const ObjectRef& v) const { return idToString(v.id); }
  Json operator()(const ObjectRefList& v) const {
    Json a = Json::array();
    for (const ObjectId id : v.ids) a.push_back(idToString(id));
    return a;
  }
  Json operator()(const TopoRef& v) const { return topoJson(v); }
  Json operator()(const TopoRefList& v) const {
    Json a = Json::array();
    for (const TopoRef& r : v.refs) a.push_back(topoJson(r));
    return a;
  }
  Json operator()(const Table& v) const { return Json{{"columns", v.columns}, {"rows", v.rows}}; }
  // The text was validated as canonical JSON; parse cannot fail here.
  Json operator()(const JsonValue& v) const { return Json::parse(v.text, nullptr, false); }
};

bool hasExactlyKeys(const Json& j, std::initializer_list<std::string_view> keys) {
  if (!j.is_object() || j.size() != keys.size()) return false;
  for (const std::string_view k : keys) {
    if (!j.contains(k)) return false;
  }
  return true;
}

Result<double> numberFrom(const Json& j) {
  if (!j.is_number()) return badValue("expected a number");
  return j.get<double>();
}

Result<std::array<double, 4>> numbersFrom(const Json& j, std::size_t n) {
  if (!j.is_array() || j.size() != n) return badValue("expected a number array");
  std::array<double, 4> out{};
  for (std::size_t i = 0; i < n; ++i) {
    auto d = numberFrom(j[i]);
    if (!d) return d.error();
    out.at(i) = d.value();
  }
  return out;
}

Result<std::string> stringFrom(const Json& j) {
  if (!j.is_string()) return badValue("expected a string");
  return j.get<std::string>();
}

Result<std::vector<std::string>> stringsFrom(const Json& j) {
  if (!j.is_array()) return badValue("expected a string array");
  std::vector<std::string> out;
  out.reserve(j.size());
  for (const Json& e : j) {
    auto s = stringFrom(e);
    if (!s) return s.error();
    out.push_back(std::move(s).value());
  }
  return out;
}

Result<TopoRef> topoFrom(const Json& j) {
  if (!hasExactlyKeys(j, {"object", "name"})) return badValue("TopoRef shape");
  auto id = idFromJson(j["object"]);
  if (!id) return id.error();
  auto name = stringFrom(j["name"]);
  if (!name) return name.error();
  return TopoRef{id.value(), std::move(name).value()};
}

Result<Dimension> dimensionFrom(const Json& j) {
  if (!j.is_string()) return badValue("dimension not a string");
  const auto& s = j.get_ref<const std::string&>();
  for (std::size_t i = 0; i < kDimensionNames.size(); ++i) {
    if (kDimensionNames.at(i) == s) return static_cast<Dimension>(i);
  }
  return badValue("unknown dimension");
}

Result<Value> decode(PropertyType type, const Json& v) {
  switch (type) {
    case PropertyType::Bool:
      if (!v.is_boolean()) return badValue("Bool");
      return Value{v.get<bool>()};
    case PropertyType::Int: {
      if (v.is_number_unsigned()) {
        const auto u = v.get<std::uint64_t>();
        if (u > static_cast<std::uint64_t>(kMaxSafeInteger)) return badValue("large Int must be a string");
        return Value{static_cast<std::int64_t>(u)};
      }
      if (v.is_number_integer()) {
        const auto i = v.get<std::int64_t>();
        if (i < -kMaxSafeInteger) return badValue("large Int must be a string");
        return Value{i};
      }
      if (!v.is_string()) return badValue("Int");
      const auto& s = v.get_ref<const std::string&>();
      std::int64_t i = 0;
      const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), i);
      if (ec != std::errc{} || end != s.data() + s.size() || std::to_string(i) != s) return badValue("Int string");
      return Value{i};
    }
    case PropertyType::Float: {
      auto d = numberFrom(v);
      if (!d) return d.error();
      return Value{d.value()};
    }
    case PropertyType::String: {
      auto s = stringFrom(v);
      if (!s) return s.error();
      return Value{std::move(s).value()};
    }
    case PropertyType::Enum: {
      auto s = stringFrom(v);
      if (!s) return s.error();
      return Value{EnumValue{std::move(s).value()}};
    }
    case PropertyType::Quantity: {
      if (!hasExactlyKeys(v, {"value", "dimension", "unit", "expression"})) return badValue("Quantity shape");
      auto value = numberFrom(v["value"]);
      auto dim = dimensionFrom(v["dimension"]);
      auto unit = stringFrom(v["unit"]);
      auto expr = stringFrom(v["expression"]);
      if (!value) return value.error();
      if (!dim) return dim.error();
      if (!unit) return unit.error();
      if (!expr) return expr.error();
      return Value{Quantity{value.value(), dim.value(), std::move(unit).value(), std::move(expr).value()}};
    }
    case PropertyType::Vec3: {
      auto a = numbersFrom(v, 3);
      if (!a) return a.error();
      return Value{geom::Vec3{a.value()[0], a.value()[1], a.value()[2]}};
    }
    case PropertyType::Placement: {
      if (!hasExactlyKeys(v, {"position", "rotation"})) return badValue("Placement shape");
      auto p = numbersFrom(v["position"], 3);
      auto q = numbersFrom(v["rotation"], 4);
      if (!p) return p.error();
      if (!q) return q.error();
      return Value{Placement{geom::Vec3{p.value()[0], p.value()[1], p.value()[2]}, q.value()}};
    }
    case PropertyType::ObjectRef: {
      auto id = idFromJson(v);
      if (!id) return id.error();
      return Value{ObjectRef{id.value()}};
    }
    case PropertyType::ObjectRefList: {
      if (!v.is_array()) return badValue("ObjectRefList");
      ObjectRefList list;
      for (const Json& e : v) {
        auto id = idFromJson(e);
        if (!id) return id.error();
        list.ids.push_back(id.value());
      }
      return Value{std::move(list)};
    }
    case PropertyType::TopoRef: {
      auto r = topoFrom(v);
      if (!r) return r.error();
      return Value{std::move(r).value()};
    }
    case PropertyType::TopoRefList: {
      if (!v.is_array()) return badValue("TopoRefList");
      TopoRefList list;
      for (const Json& e : v) {
        auto r = topoFrom(e);
        if (!r) return r.error();
        list.refs.push_back(std::move(r).value());
      }
      return Value{std::move(list)};
    }
    case PropertyType::Table: {
      if (!hasExactlyKeys(v, {"columns", "rows"}) || !v["rows"].is_array()) return badValue("Table shape");
      Table t;
      auto cols = stringsFrom(v["columns"]);
      if (!cols) return cols.error();
      t.columns = std::move(cols).value();
      for (const Json& row : v["rows"]) {
        auto cells = stringsFrom(row);
        if (!cells) return cells.error();
        t.rows.push_back(std::move(cells).value());
      }
      return Value{std::move(t)};
    }
    case PropertyType::Json:
      return Value{JsonValue{v.dump()}};
  }
  return badValue("unknown type");
}

}  // namespace

Json valueToJson(const Value& value) {
  return Json{{"type", typeName(typeOf(value))}, {"value", std::visit(ToJson{}, value)}};
}

Result<Value> valueFromJson(const Json& j) {
  if (!hasExactlyKeys(j, {"type", "value"}) || !j["type"].is_string()) {
    return badValue("a value needs exactly the keys type and value");
  }
  const auto& name = j["type"].get_ref<const std::string&>();
  for (std::size_t i = 0; i < kTypeNames.size(); ++i) {
    if (kTypeNames.at(i) != name) continue;
    auto v = decode(static_cast<PropertyType>(i), j["value"]);
    if (!v) return v;
    if (auto ok = validate(v.value()); !ok) return ok.error();
    return v;
  }
  return badValue("unknown value type");
}

}  // namespace detail

std::string toJson(const Value& value) { return detail::valueToJson(value).dump(); }

Result<Value> fromJson(std::string_view text) {
  if (text.size() > 32 * kMaxStringBytes) return badValue("JSON text too long");
  auto j = detail::parseStrict(text);
  if (!j) return j.error();
  return detail::valueFromJson(j.value());
}

Result<std::string> canonicalJson(std::string_view text) {
  if (text.size() > 32 * kMaxStringBytes) return badValue("JSON text too long");
  auto j = detail::parseStrict(text);
  if (!j) return j.error();
  return j.value().dump();
}

}  // namespace astra::doc
