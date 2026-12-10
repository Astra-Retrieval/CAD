// The encrypted container of the native file format (ARCHITECTURE.md 15.2,
// SECURITY.md 5.2 and 6):
//
//   magic "ASTRACAD\0" | container_version u16 | header_len u32 | header JSON
//   | secretstream header (24 bytes) | encrypted 64 KiB chunks ... final chunk
//
// The plaintext header carries only what is needed to find a key: document
// id, versions, cipher, key slots. Every byte before the stream is bound into
// the first chunk as associated data, so a changed header fails decryption.
// The decrypted stream is an archive of zstd-compressed entries with a
// manifest of BLAKE2b hashes.
#pragma once
#include <optional>
#include <string>
#include <vector>

#include "crypto/crypto.h"
#include "crypto/key_service.h"

namespace astra::format {

using crypto::Bytes;
using crypto::ByteView;

inline constexpr std::uint16_t kContainerVersion = 1;
inline constexpr std::size_t kChunkBytes = 64U * 1024U;
inline constexpr std::size_t kMaxHeaderBytes = 64U * 1024U;
inline constexpr std::size_t kMaxSlots = 16;
inline constexpr std::size_t kMaxEntries = 4096;
inline constexpr std::size_t kMaxFileBytes = 1ULL << 30U;     // whole file, in memory for now
inline constexpr std::size_t kMaxPayloadBytes = 1ULL << 30U;  // decompressed total

struct Entry {
  std::string name;
  Bytes data;
};

// Which unlock methods a file gets. At least one is required.
struct Protect {
  const crypto::KeyService* keystore = nullptr;
  std::optional<std::string> passphrase;
  crypto::KdfParams kdf;
  std::vector<crypto::PublicKey> recipients;
  std::string documentId;  // empty: a new random id
};

// What the caller can offer to open a file. Slots are tried in file order.
struct Unlock {
  const crypto::KeyService* keystore = nullptr;
  std::optional<std::string> passphrase;
  const crypto::BoxKeyPair* recipient = nullptr;
};

struct FileInfo {
  std::string documentId;
  int schemaVersion = 0;
  std::string createdWith;
  std::vector<std::string> slotTypes;
};

struct Opened {
  FileInfo info;
  std::vector<Entry> entries;  // without the manifest, in file order
};

// A fresh data key is generated for every call. `entries` must not contain
// "manifest.json"; it is generated.
Result<Bytes> writeContainer(const std::vector<Entry>& entries, int schemaVersion, const Protect& protect);

// Reads the plaintext header only. Needs no key and reveals no content.
Result<FileInfo> inspect(ByteView file);

// Fails with Denied when no offered key fits a slot, and with Tampered on any
// authentication or consistency failure. Nothing is returned on failure.
Result<Opened> readContainer(ByteView file, const Unlock& unlock);

namespace detail {
// The plaintext archive, without encryption. Exposed for fuzzing the parser
// that runs after decryption.
Bytes packArchive(const std::vector<Entry>& entries, int schemaVersion, crypto::Hash& manifestHash);
Result<std::vector<Entry>> unpackArchive(ByteView archive, const crypto::Hash& manifestHash, int schemaVersion);
}  // namespace detail

}  // namespace astra::format
