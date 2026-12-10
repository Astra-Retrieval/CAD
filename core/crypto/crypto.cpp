#include "crypto/crypto.h"

#include <sodium.h>

#include <cstring>

namespace astra::crypto {

namespace {

static_assert(kNonceBytes == crypto_aead_xchacha20poly1305_ietf_NPUBBYTES);
static_assert(kTagBytes == crypto_aead_xchacha20poly1305_ietf_ABYTES);
static_assert(kSaltBytes == crypto_pwhash_argon2id_SALTBYTES);
static_assert(kStreamHeaderBytes == crypto_secretstream_xchacha20poly1305_HEADERBYTES);
static_assert(kStreamOverhead == crypto_secretstream_xchacha20poly1305_ABYTES);
static_assert(kSealOverhead == crypto_box_SEALBYTES);
static_assert(sizeof(crypto_secretstream_xchacha20poly1305_state) == 52);
static_assert(crypto_sign_SECRETKEYBYTES == 64 && crypto_sign_BYTES == 64);

Error tampered(std::string detail) {
  return Error{ErrorCode::Tampered, "The data is damaged or has been modified.", std::move(detail)};
}

void ensureInit() {
  // Idempotent and thread-safe. A failure here means no cryptography at all.
  if (sodium_init() < 0) std::abort();
}

crypto_secretstream_xchacha20poly1305_state* stateOf(std::array<std::uint8_t, 52>& raw) {
  return reinterpret_cast<crypto_secretstream_xchacha20poly1305_state*>(raw.data());  // NOLINT
}

}  // namespace

std::string toHex(ByteView data) {
  std::string out(data.size() * 2 + 1, '\0');
  sodium_bin2hex(out.data(), out.size(), data.data(), data.size());
  out.pop_back();
  return out;
}

Result<Bytes> fromHex(std::string_view hex, std::size_t maxBytes) {
  if (hex.size() % 2 != 0 || hex.size() / 2 > maxBytes) {
    return Error{ErrorCode::InvalidInput, "The data is not valid.", "hex length"};
  }
  if (hex.empty()) return Bytes{};  // libsodium requires non-null buffers
  Bytes out(hex.size() / 2);
  std::size_t written = 0;
  const char* end = nullptr;
  if (sodium_hex2bin(out.data(), out.size(), hex.data(), hex.size(), nullptr, &written, &end) != 0 ||
      written != out.size() || end != hex.data() + hex.size()) {
    return Error{ErrorCode::InvalidInput, "The data is not valid.", "hex digits"};
  }
  return out;
}

void randomBytes(std::span<std::uint8_t> out) {
  ensureInit();
  randombytes_buf(out.data(), out.size());
}

Hash hash(ByteView data) {
  Hash out{};
  crypto_generichash(out.data(), out.size(), data.data(), data.size(), nullptr, 0);
  return out;
}

std::string keyId(const Key& key) {
  static constexpr std::string_view kLabel = "astra-key-id-v1";
  std::array<std::uint8_t, 16> out{};
  crypto_generichash(out.data(), out.size(), bytesOf(kLabel).data(), kLabel.size(), key.reveal().data(), Key::size());
  return toHex(out);
}

namespace detail {

Bytes aeadSealWithNonce(const Key& key, std::span<const std::uint8_t, kNonceBytes> nonce, ByteView plaintext,
                        ByteView ad) {
  Bytes out(kNonceBytes + plaintext.size() + kTagBytes);
  std::memcpy(out.data(), nonce.data(), kNonceBytes);
  unsigned long long written = 0;  // NOLINT(google-runtime-int): libsodium's type
  crypto_aead_xchacha20poly1305_ietf_encrypt(out.data() + kNonceBytes, &written, plaintext.data(), plaintext.size(),
                                             ad.data(), ad.size(), nullptr, nonce.data(), key.reveal().data());
  out.resize(kNonceBytes + written);
  return out;
}

bool argon2id(std::span<std::uint8_t> out, std::string_view passphrase, const Salt& salt, std::uint64_t opslimit,
              std::uint64_t memlimit) {
  ensureInit();
  return crypto_pwhash(out.data(), out.size(), passphrase.data(), passphrase.size(), salt.data(), opslimit,
                       static_cast<std::size_t>(memlimit), crypto_pwhash_ALG_ARGON2ID13) == 0;
}

}  // namespace detail

Bytes aeadSeal(const Key& key, ByteView plaintext, ByteView ad) {
  std::array<std::uint8_t, kNonceBytes> nonce{};
  randomBytes(nonce);
  return detail::aeadSealWithNonce(key, nonce, plaintext, ad);
}

Result<Bytes> aeadOpen(const Key& key, ByteView sealed, ByteView ad) {
  if (sealed.size() < kNonceBytes + kTagBytes) return tampered("aead too short");
  Bytes out(sealed.size() - kNonceBytes - kTagBytes);
  unsigned long long written = 0;  // NOLINT(google-runtime-int)
  if (crypto_aead_xchacha20poly1305_ietf_decrypt(out.data(), &written, nullptr, sealed.data() + kNonceBytes,
                                                 sealed.size() - kNonceBytes, ad.data(), ad.size(), sealed.data(),
                                                 key.reveal().data()) != 0) {
    return tampered("aead authentication");
  }
  out.resize(written);
  return out;
}

Bytes wrapKey(const Key& wrappingKey, const Key& key, ByteView ad) {
  return aeadSeal(wrappingKey, key.reveal(), ad);
}

Result<Key> unwrapKey(const Key& wrappingKey, ByteView wrapped, ByteView ad) {
  if (wrapped.size() != kNonceBytes + Key::size() + kTagBytes) return tampered("wrapped key size");
  Key out;
  unsigned long long written = 0;  // NOLINT(google-runtime-int)
  if (crypto_aead_xchacha20poly1305_ietf_decrypt(out.writable().data(), &written, nullptr,
                                                 wrapped.data() + kNonceBytes, wrapped.size() - kNonceBytes,
                                                 ad.data(), ad.size(), wrapped.data(),
                                                 wrappingKey.reveal().data()) != 0 ||
      written != Key::size()) {
    return tampered("wrapped key authentication");
  }
  return out;
}

Result<void> KdfParams::validate() const {
  const KdfParams floor = interactive();
  if (opslimit < floor.opslimit || memlimit < floor.memlimit) {
    return Error{ErrorCode::InvalidInput, "The passphrase protection settings are too weak.", "kdf below minimum"};
  }
  if (opslimit > 10 || memlimit > (1024ULL << 20U)) {
    return Error{ErrorCode::ResourceLimit, "The passphrase protection settings are too costly to use.",
                 "kdf above maximum"};
  }
  return {};
}

Result<Key> deriveKey(std::string_view passphrase, const Salt& salt, const KdfParams& params) {
  if (auto ok = params.validate(); !ok) return ok.error();
  if (passphrase.empty()) return Error{ErrorCode::InvalidInput, "A passphrase is required.", "empty passphrase"};
  Key out;
  if (!detail::argon2id(out.writable(), passphrase, salt, params.opslimit, params.memlimit)) {
    return Error{ErrorCode::ResourceLimit, "There is not enough memory to process the passphrase.", "argon2id"};
  }
  return out;
}

BoxKeyPair BoxKeyPair::generate() {
  ensureInit();
  BoxKeyPair pair;
  crypto_box_keypair(pair.publicKey.data(), pair.secretKey.writable().data());
  return pair;
}

Bytes sealKeyTo(const PublicKey& recipient, const Key& key) {
  ensureInit();
  Bytes out(kSealOverhead + Key::size());
  crypto_box_seal(out.data(), key.reveal().data(), Key::size(), recipient.data());
  return out;
}

Result<Key> openSealedKey(const BoxKeyPair& recipient, ByteView sealed) {
  if (sealed.size() != kSealOverhead + Key::size()) return tampered("sealed key size");
  Key out;
  if (crypto_box_seal_open(out.writable().data(), sealed.data(), sealed.size(), recipient.publicKey.data(),
                           recipient.secretKey.reveal().data()) != 0) {
    return tampered("sealed key authentication");
  }
  return out;
}

SignKeyPair SignKeyPair::generate() {
  ensureInit();
  SignKeyPair pair;
  crypto_sign_keypair(pair.publicKey.data(), pair.secretKey.writable().data());
  return pair;
}

SignKeyPair SignKeyPair::fromSeed(const Secret<32>& seed) {
  ensureInit();
  SignKeyPair pair;
  crypto_sign_seed_keypair(pair.publicKey.data(), pair.secretKey.writable().data(), seed.reveal().data());
  return pair;
}

Signature sign(const SignKeyPair& keys, ByteView message) {
  Signature out{};
  crypto_sign_detached(out.data(), nullptr, message.data(), message.size(), keys.secretKey.reveal().data());
  return out;
}

bool verify(const PublicKey& publicKey, ByteView message, const Signature& signature) {
  return crypto_sign_verify_detached(signature.data(), message.data(), message.size(), publicKey.data()) == 0;
}

StreamEncryptor::StreamEncryptor(const Key& key) {
  ensureInit();
  crypto_secretstream_xchacha20poly1305_init_push(stateOf(state_), header_.data(), key.reveal().data());
}

Bytes StreamEncryptor::push(ByteView chunk, ByteView ad, bool last) {
  Bytes out(chunk.size() + kStreamOverhead);
  crypto_secretstream_xchacha20poly1305_push(
      stateOf(state_), out.data(), nullptr, chunk.data(), chunk.size(), ad.data(), ad.size(),
      last ? crypto_secretstream_xchacha20poly1305_TAG_FINAL : crypto_secretstream_xchacha20poly1305_TAG_MESSAGE);
  if (last) sodium_memzero(state_.data(), state_.size());
  return out;
}

Result<StreamDecryptor> StreamDecryptor::create(const Key& key, std::span<const std::uint8_t, kStreamHeaderBytes> header) {
  ensureInit();
  StreamDecryptor d;
  if (crypto_secretstream_xchacha20poly1305_init_pull(stateOf(d.state_), header.data(), key.reveal().data()) != 0) {
    return tampered("stream header");
  }
  return d;
}

Result<Bytes> StreamDecryptor::pull(ByteView chunk, ByteView ad, bool& last) {
  if (chunk.size() < kStreamOverhead) return tampered("stream chunk too short");
  Bytes out(chunk.size() - kStreamOverhead);
  unsigned char tag = 0;
  if (crypto_secretstream_xchacha20poly1305_pull(stateOf(state_), out.data(), nullptr, &tag, chunk.data(),
                                                 chunk.size(), ad.data(), ad.size()) != 0) {
    return tampered("stream chunk authentication");
  }
  if (tag != crypto_secretstream_xchacha20poly1305_TAG_FINAL && tag != crypto_secretstream_xchacha20poly1305_TAG_MESSAGE) {
    return tampered("stream chunk tag");
  }
  last = tag == crypto_secretstream_xchacha20poly1305_TAG_FINAL;
  return out;
}

}  // namespace astra::crypto
