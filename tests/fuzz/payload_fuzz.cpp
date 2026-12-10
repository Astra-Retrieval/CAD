// Fuzzes the parsers that run on decrypted file content: the entry archive,
// the document JSON loader, and the schema migration. A valid key does not
// make a file trustworthy, so these must be as strict as the outer reader.
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "doc/serialize.h"
#include "format/native_file.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  using namespace astra;
  if (size == 0) return 0;
  const std::uint8_t mode = data[0];
  const format::ByteView rest(data + 1, size - 1);
  const std::string_view text(reinterpret_cast<const char*>(rest.data()), rest.size());  // NOLINT
  const auto& registry = *doc::TypeRegistry::builtin();
  if (mode % 3 == 0) {
    (void)format::detail::unpackArchive(rest, crypto::Hash{}, format::kSchemaVersion);
  } else if (mode % 3 == 1) {
    if (auto model = doc::modelFromJson(text, registry); model.ok()) {
      // Whatever loads must serialize canonically and load again identically.
      const std::string canonical = doc::modelToJson(model.value());
      const auto again = doc::modelFromJson(canonical, registry);
      if (!again.ok() || !doc::sameModel(again.value(), model.value())) std::abort();
      doc::Document d{doc::TypeRegistry::builtin()};
      (void)d.restore(std::move(model).value());
    }
  } else {
    if (const auto migrated = format::detail::migrateDocumentJson(text, 1); migrated.ok()) {
      (void)doc::modelFromJson(migrated.value(), registry);
    }
  }
  return 0;
}
