// The native file: a document model inside the encrypted container
// (ARCHITECTURE.md 15). Saving and opening are done only by the core, by this
// code, in every deployment mode.
#pragma once
#include <filesystem>

#include "doc/document.h"
#include "format/container.h"

namespace astra::format {

// Schema of the payload written by this build. Older files are migrated on
// open; newer files are refused.
inline constexpr int kSchemaVersion = 2;

struct Loaded {
  FileInfo info;      // info.schemaVersion is the version found in the file
  doc::Model model;   // already migrated to the current schema
  std::vector<Entry> extra;  // entries this version does not interpret
};

// The required entries of the payload for `model`, in canonical form. Two
// saves of the same model give byte-identical entries, whatever the mode.
std::vector<Entry> requiredEntries(const doc::Model& model);

Result<Bytes> serialize(const doc::Model& model, const Protect& protect, const std::vector<Entry>& extra = {});
Result<Loaded> deserialize(ByteView file, const Unlock& unlock, const doc::TypeRegistry& registry);

// Atomic save; the previous version is kept as "<path>.bak".
Result<void> saveFile(const std::filesystem::path& path, const doc::Model& model, const Protect& protect);
Result<Loaded> openFile(const std::filesystem::path& path, const Unlock& unlock, const doc::TypeRegistry& registry);

namespace detail {
// Applies the migration chain to the text of document.json written at
// schema `from`, returning text in the current schema.
Result<std::string> migrateDocumentJson(std::string_view text, int from);
}  // namespace detail

}  // namespace astra::format
