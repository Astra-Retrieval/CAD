// Encrypted autosave and crash recovery (SECURITY.md 6, plan task M1-18).
// An autosave is an ordinary native file with a keystore slot, written
// atomically into a private directory. It is ciphertext at all times.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include "format/native_file.h"

namespace astra::format {

struct Recoverable {
  std::filesystem::path path;
  std::string documentId;
};

struct Recovered {
  doc::Model model;
  std::string documentId;
  std::uint64_t revision = 0;  // document revision at the time of the autosave
};

class AutosaveStore {
 public:
  // The directory is created private to the owner if it does not exist.
  static Result<AutosaveStore> open(std::filesystem::path directory, const crypto::KeyService& keys);

  // Replaces the autosave of this document. `documentId` is the 32-hex id.
  Result<void> write(const std::string& documentId, const doc::Model& model, std::uint64_t revision) const;
  // Autosaves left behind by a session that did not end cleanly. Files that
  // are not readable containers are ignored, never deleted.
  std::vector<Recoverable> pending() const;
  Result<Recovered> recover(const std::filesystem::path& path, const doc::TypeRegistry& registry) const;
  // Called on a clean close or after the user has decided about recovery.
  Result<void> discard(const std::string& documentId) const;

 private:
  AutosaveStore(std::filesystem::path directory, const crypto::KeyService& keys)
      : directory_(std::move(directory)), keys_(&keys) {}
  std::filesystem::path pathFor(const std::string& documentId) const;

  std::filesystem::path directory_;
  const crypto::KeyService* keys_;
};

}  // namespace astra::format
