// KeyService: wraps and unwraps document keys with a key-encryption key (KEK)
// that never leaves the service (SECURITY.md 5.3). An HSM-backed service has
// the same shape, which is why the KEK itself is not exposed.
#pragma once
#include <filesystem>
#include <memory>
#include <string>

#include "crypto/crypto.h"

namespace astra::crypto {

class KeyService {
 public:
  KeyService() = default;
  virtual ~KeyService() = default;
  KeyService(const KeyService&) = delete;
  KeyService& operator=(const KeyService&) = delete;

  // Public identifier of the KEK, stored in key slots to find the right key.
  virtual std::string keyId() const = 0;
  virtual Result<Bytes> wrap(const Key& key, ByteView associatedData) const = 0;
  virtual Result<Key> unwrap(ByteView wrapped, ByteView associatedData) const = 0;
};

// A KEK held in guarded memory for the life of the process. Used directly by
// tests, and as the unlocked form of the file-backed services below.
class MemoryKeyService final : public KeyService {
 public:
  explicit MemoryKeyService(Key kek);
  static std::unique_ptr<MemoryKeyService> random();
  std::string keyId() const override;
  Result<Bytes> wrap(const Key& key, ByteView associatedData) const override;
  Result<Key> unwrap(ByteView wrapped, ByteView associatedData) const override;

 private:
  Key kek_;
  std::string id_;
};

// Server key file: a random KEK sealed under Argon2id of an operator
// passphrase. The file holds no plaintext key and must be private to its
// owner. create refuses to overwrite an existing file.
Result<std::unique_ptr<KeyService>> createSealedKeyFile(const std::filesystem::path& path, std::string_view passphrase,
                                                        const KdfParams& params = {});
Result<std::unique_ptr<KeyService>> openSealedKeyFile(const std::filesystem::path& path, std::string_view passphrase);

// The operating system keystore (Keychain, DPAPI, Secret Service). Not
// implemented yet on any platform: returns Unsupported with a message that
// tells the user to choose a passphrase. It never falls back to a plaintext
// key file.
Result<std::unique_ptr<KeyService>> openPlatformKeystore();

}  // namespace astra::crypto
