// Internal JSON helpers. Included only by core/doc and core/format sources,
// never by a public header, so the JSON library stays an implementation detail.
#pragma once
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "base/result.h"
#include "doc/value.h"

namespace astra::doc::detail {

using Json = nlohmann::json;  // std::map based: keys are always sorted

// Strict parse: rejects malformed text, duplicate keys, invalid UTF-8, and
// nesting deeper than kMaxJsonDepth. Never throws.
Result<Json> parseStrict(std::string_view text);

Json valueToJson(const Value& value);
Result<Value> valueFromJson(const Json& j);

std::string idToString(ObjectId id);
Result<ObjectId> idFromJson(const Json& j);

inline Error invalid(std::string userMessage, std::string detail) {
  return Error{ErrorCode::InvalidInput, std::move(userMessage), std::move(detail)};
}

}  // namespace astra::doc::detail
