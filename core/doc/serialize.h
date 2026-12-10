// The model as canonical JSON: the content of `document.json` in the native
// file (ARCHITECTURE.md 15.3). Canonical means sorted keys, no insignificant
// whitespace, UTF-8, and one fixed number format, so the same model always
// gives the same bytes.
#pragma once
#include <string>
#include <string_view>

#include "base/result.h"
#include "doc/document.h"

namespace astra::doc {

// Version of the document.json layout written by modelToJson.
inline constexpr int kModelSchemaVersion = 2;

std::string modelToJson(const Model& model);

// Reads the current layout only (older ones are migrated first, by
// core/format). Every value is validated against `registry`; properties a
// type has gained since the file was written get their defaults; anything
// unknown is refused. Cross-object rules are checked by Document::restore.
Result<Model> modelFromJson(std::string_view text, const TypeRegistry& registry);

}  // namespace astra::doc
