// Thin, misuse-resistant wrappers over libsodium. No cryptographic primitive
// is implemented here (SECURITY.md 5 and 6); this file only fixes algorithms,
// sizes, and nonce handling so that callers cannot get them wrong.
#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base/result.h"
#include "base/secret.h"

namespace astra::crypto {

using Bytes = std::vector<std::uint8_t>;
using ByteView = std::span<const std::uint8_t>;
using Key = Secret<32>;

inline constexpr std::size_t kNonceBytes = 24;
inline constexpr std::size_t kTagBytes = 16;
inline constexpr std::size_t kSaltBytes = 16;
inline constexpr std::size_t kStreamHeaderBytes = 24;
inline constexpr std::size_t kStreamOverhead = 17;  // per chunk
inline constexpr std::size_t kSealOverhead = 48;    // sealed box
using Hash = std::array<std::uint8_t, 32>;
using PublicKey = std::array<std::uint8_t, 32>;
using Signature = std::array<std::uint8_t, 64>;
using Salt = std::array<std::uint8_t, kSaltBytes>;

inline ByteView bytesOf(std::string_view s) {
  return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

// --- Encoding and randomness ----------------------------------------------
std::string toHex(ByteView data);
// Lower- or upper-case hex of at most `maxBytes` bytes; anything else fails.
Result<Bytes> fromHex(std::string_view hex, std::size_t maxBytes);
void randomBytes(std::span<std::uint8_t> out);

// --- Hashing (BLAKE2b-256) -------------------------------------------------
Hash hash(ByteView data);
// Public identifier of a key: keyed BLAKE2b of a fixed label. Reveals nothing
// usable about the key.
std::string keyId(const Key& key);

// --- Authenticated encryption (XChaCha20-Poly1305, random 192-bit nonce) ---
// Output: nonce || ciphertext || tag.
Bytes aeadSeal(const Key& key, ByteView plaintext, ByteView associatedData);
Result<Bytes> aeadOpen(const Key& key, ByteView sealed, ByteView associatedData);
// The same, for a 256-bit key as the plaintext; it never leaves guarded memory.
Bytes wrapKey(const Key& wrappingKey, const Key& key, ByteView associatedData);
Result<Key> unwrapKey(const Key& wrappingKey, ByteView wrapped, ByteView associatedData);

// --- Passphrase key derivation (Argon2id) ----------------------------------
struct KdfParams {
  std::uint64_t opslimit = 3;                 // libsodium MODERATE
  std::uint64_t memlimit = 256ULL << 20U;     // bytes
  static KdfParams interactive() { return {2, 64ULL << 20U}; }
  // Bounds applied to parameters read from a file: weak settings are refused,
  // and so are settings that would exhaust memory or time.
  Result<void> validate() const;
};
Result<Key> deriveKey(std::string_view passphrase, const Salt& salt, const KdfParams& params);

// --- Public-key sealing (X25519 sealed box), for recipient key slots -------
struct BoxKeyPair {
  PublicKey publicKey{};
  Secret<32> secretKey;
  static BoxKeyPair generate();
};
Bytes sealKeyTo(const PublicKey& recipient, const Key& key);
Result<Key> openSealedKey(const BoxKeyPair& recipient, ByteView sealed);

// --- Signatures (Ed25519) --------------------------------------------------
struct SignKeyPair {
  PublicKey publicKey{};
  Secret<64> secretKey;
  static SignKeyPair generate();
  static SignKeyPair fromSeed(const Secret<32>& seed);
};
Signature sign(const SignKeyPair& keys, ByteView message);
bool verify(const PublicKey& publicKey, ByteView message, const Signature& signature);

// --- Chunked stream encryption (XChaCha20-Poly1305 secretstream) -----------
// Authenticates every chunk, their order, and the end of the stream.
class StreamEncryptor {
 public:
  explicit StreamEncryptor(const Key& key);
  const std::array<std::uint8_t, kStreamHeaderBytes>& header() const { return header_; }
  // `last` marks the end of the stream; nothing may be pushed after it.
  Bytes push(ByteView chunk, ByteView associatedData, bool last);

 private:
  std::array<std::uint8_t, 52> state_{};
  std::array<std::uint8_t, kStreamHeaderBytes> header_{};
};

class StreamDecryptor {
 public:
  static Result<StreamDecryptor> create(const Key& key, std::span<const std::uint8_t, kStreamHeaderBytes> header);
  // Fails with Tampered on any authentication failure. `last` reports whether
  // the chunk carried the end-of-stream mark.
  Result<Bytes> pull(ByteView chunk, ByteView associatedData, bool& last);

 private:
  StreamDecryptor() = default;
  std::array<std::uint8_t, 52> state_{};
};

namespace detail {
// For known-answer tests only: callers must never choose nonces themselves.
Bytes aeadSealWithNonce(const Key& key, std::span<const std::uint8_t, kNonceBytes> nonce, ByteView plaintext,
                        ByteView associatedData);
// Raw Argon2id without the parameter bounds of deriveKey.
bool argon2id(std::span<std::uint8_t> out, std::string_view passphrase, const Salt& salt, std::uint64_t opslimit,
              std::uint64_t memlimit);
}  // namespace detail

}  // namespace astra::crypto
