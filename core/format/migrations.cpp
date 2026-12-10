// Schema migrations of document.json (ARCHITECTURE.md 15.4). One pure
// function per step. A released step is never edited; a new step is added.
#include <array>

#include "doc/json_util.h"
#include "format/native_file.h"

namespace astra::format::detail {

namespace {

using doc::detail::Json;

Error bad(std::string detail) {
  return Error{ErrorCode::InvalidInput, "The document data is not valid.", std::move(detail)};
}

// Schema 1 -> 2. Schema 1 called an object's name "label" and had no
// "suppressed" flag (nothing could be suppressed).
Result<Json> migrate1to2(Json j) {
  if (!j.is_object() || !j.contains("objects") || !j["objects"].is_array()) return bad("schema 1 layout");
  for (Json& o : j["objects"]) {
    if (!o.is_object() || !o.contains("label") || o.contains("name") || o.contains("suppressed")) {
      return bad("schema 1 object");
    }
    o["name"] = std::move(o["label"]);
    o.erase("label");
    o["suppressed"] = false;
  }
  j["schema_version"] = 2;
  return j;
}

using Step = Result<Json> (*)(Json);
// kSteps[i] migrates schema i + 1 to schema i + 2.
constexpr std::array<Step, 1> kSteps{migrate1to2};
static_assert(kSteps.size() + 1 == static_cast<std::size_t>(kSchemaVersion), "one migration per schema step");

}  // namespace

Result<std::string> migrateDocumentJson(std::string_view text, int from) {
  if (from > kSchemaVersion) {
    return Error{ErrorCode::Unsupported,
                 "This file was written by a newer version of Astra CAD. Update the application to open it.",
                 "schema newer than this build"};
  }
  if (from < 1) return bad("schema version");
  if (from == kSchemaVersion) return std::string(text);
  auto parsed = doc::detail::parseStrict(text);
  if (!parsed) return parsed.error();
  Json j = std::move(parsed).value();
  for (int v = from; v < kSchemaVersion; ++v) {
    auto next = kSteps.at(static_cast<std::size_t>(v - 1))(std::move(j));
    if (!next) return next.error();
    j = std::move(next).value();
  }
  return j.dump();
}

}  // namespace astra::format::detail
