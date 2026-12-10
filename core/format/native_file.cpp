#include "format/native_file.h"

#include <algorithm>
#include <array>

#include "base/fs.h"
#include "doc/serialize.h"

namespace astra::format {

namespace {

static_assert(kSchemaVersion == doc::kModelSchemaVersion, "the file schema and the model layout move together");

// Required entries that have no content yet. They are written now so that the
// set of required entries is stable from the first schema onward.
//  naming.json        topological names (M3)
//  requirements.json  requirement sets (M9)
//  security.json      marking and access list, signed by the policy key (M1-13)
constexpr std::array<std::string_view, 3> kPlaceholders{"naming.json", "requirements.json", "security.json"};

Bytes bytes(std::string_view s) { return Bytes(s.begin(), s.end()); }
std::string_view text(const Bytes& b) {
  return {reinterpret_cast<const char*>(b.data()), b.size()};  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

Error tampered(std::string detail) {
  return Error{ErrorCode::Tampered, "This file is damaged or has been modified and cannot be opened.",
               std::move(detail)};
}

}  // namespace

std::vector<Entry> requiredEntries(const doc::Model& model) {
  std::vector<Entry> entries;
  entries.push_back({"document.json", bytes(doc::modelToJson(model))});
  for (const std::string_view name : kPlaceholders) entries.push_back({std::string(name), bytes("{}")});
  return entries;
}

Result<Bytes> serialize(const doc::Model& model, const Protect& protect, const std::vector<Entry>& extra) {
  std::vector<Entry> entries = requiredEntries(model);
  for (const Entry& e : extra) {
    const bool reserved = std::any_of(entries.begin(), entries.end(), [&](const Entry& r) { return r.name == e.name; });
    if (reserved) return Error{ErrorCode::InvalidInput, "The file content is not valid.", "extra entry shadows a required one"};
    entries.push_back(e);
  }
  return writeContainer(entries, kSchemaVersion, protect);
}

Result<Loaded> deserialize(ByteView file, const Unlock& unlock, const doc::TypeRegistry& registry) {
  // Refuse a newer schema before asking for any key.
  auto info = inspect(file);
  if (!info) return info.error();
  if (info.value().schemaVersion > kSchemaVersion) {
    return Error{ErrorCode::Unsupported,
                 "This file was written by a newer version of Astra CAD. Update the application to open it.",
                 "schema newer than this build"};
  }
  auto opened = readContainer(file, unlock);
  if (!opened) return opened.error();
  Loaded out;
  out.info = opened.value().info;
  const Bytes* document = nullptr;
  std::size_t placeholders = 0;
  for (Entry& e : opened.value().entries) {
    if (e.name == "document.json") {
      document = &e.data;
    } else if (std::find(kPlaceholders.begin(), kPlaceholders.end(), e.name) != kPlaceholders.end()) {
      ++placeholders;
    } else {
      out.extra.push_back(std::move(e));
    }
  }
  // The content was authentic, so a missing required entry is a writer bug or
  // a deliberately crafted file; either way it is not opened.
  if (document == nullptr || placeholders != kPlaceholders.size()) return tampered("required entry missing");
  auto current = detail::migrateDocumentJson(text(*document), out.info.schemaVersion);
  if (!current) return current.error();
  auto model = doc::modelFromJson(current.value(), registry);
  if (!model) return model.error();
  out.model = std::move(model).value();
  return out;
}

Result<void> saveFile(const std::filesystem::path& path, const doc::Model& model, const Protect& protect) {
  auto file = serialize(model, protect);
  if (!file) return file.error();
  return fs::replaceFileAtomic(path, file.value(), true);
}

Result<Loaded> openFile(const std::filesystem::path& path, const Unlock& unlock, const doc::TypeRegistry& registry) {
  auto file = fs::readFile(path, kMaxFileBytes);
  if (!file) return file.error();
  return deserialize(file.value(), unlock, registry);
}

}  // namespace astra::format
