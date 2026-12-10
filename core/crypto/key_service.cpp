#include "crypto/key_service.h"

#include <cstring>

#include "base/fs.h"

namespace astra::crypto {

namespace {

constexpr std::string_view kMagic = "ASTRAKEK1";
constexpr std::size_t kWrappedBytes = kNonceBytes + Key::size() + kTagBytes;
constexpr std::size_t kFileBytes = kMagic.size() + 8 + 8 + kSaltBytes + kWrappedBytes;

void putU64(Bytes& out, std::uint64_t v) {
  for (unsigned i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>((v >> (8U * i)) & 0xFFU));
}
std::uint64_t getU64(const std::uint8_t* p) {
  std::uint64_t v = 0;
  for (unsigned i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(p[i]) << (8U * i);
  return v;
}

Error badKeyFile(std::string detail) {
  return Error{ErrorCode::InvalidInput, "The key file is not valid.", std::move(detail)};
}

}  // namespace

MemoryKeyService::MemoryKeyService(Key kek) : kek_(std::move(kek)), id_(crypto::keyId(kek_)) {}

std::unique_ptr<MemoryKeyService> MemoryKeyService::random() {
  return std::make_unique<MemoryKeyService>(Key::random());
}

std::string MemoryKeyService::keyId() const { return id_; }

Result<Bytes> MemoryKeyService::wrap(const Key& key, ByteView ad) const { return wrapKey(kek_, key, ad); }

Result<Key> MemoryKeyService::unwrap(ByteView wrapped, ByteView ad) const { return unwrapKey(kek_, wrapped, ad); }

Result<std::unique_ptr<KeyService>> createSealedKeyFile(const std::filesystem::path& path, std::string_view passphrase,
                                                        const KdfParams& params) {
  Salt salt{};
  randomBytes(salt);
  auto sealingKey = deriveKey(passphrase, salt, params);
  if (!sealingKey) return sealingKey.error();
  Key kek = Key::random();
  Bytes file(kMagic.begin(), kMagic.end());
  putU64(file, params.opslimit);
  putU64(file, params.memlimit);
  file.insert(file.end(), salt.begin(), salt.end());
  // Everything before the wrapped key is authenticated with it.
  const Bytes header = file;
  const Bytes wrapped = wrapKey(sealingKey.value(), kek, header);
  file.insert(file.end(), wrapped.begin(), wrapped.end());
  if (auto ok = fs::writeNewPrivateFile(path, file); !ok) return ok.error();
  return std::unique_ptr<KeyService>(std::make_unique<MemoryKeyService>(std::move(kek)));
}

Result<std::unique_ptr<KeyService>> openSealedKeyFile(const std::filesystem::path& path, std::string_view passphrase) {
  if (!fs::isPrivateFile(path)) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return Error{ErrorCode::NotFound, "The key file does not exist.", "key file missing"};
    return Error{ErrorCode::Denied, "The key file must be readable by its owner only.", "key file permissions"};
  }
  auto file = fs::readFile(path, kFileBytes);
  if (!file) return file.error();
  const Bytes& f = file.value();
  if (f.size() != kFileBytes || std::memcmp(f.data(), kMagic.data(), kMagic.size()) != 0) return badKeyFile("layout");
  const std::size_t headerBytes = kFileBytes - kWrappedBytes;
  const KdfParams params{getU64(f.data() + kMagic.size()), getU64(f.data() + kMagic.size() + 8)};
  Salt salt{};
  std::memcpy(salt.data(), f.data() + kMagic.size() + 16, kSaltBytes);
  auto sealingKey = deriveKey(passphrase, salt, params);
  if (!sealingKey) return sealingKey.error();
  auto kek = unwrapKey(sealingKey.value(), ByteView(f).subspan(headerBytes), ByteView(f).first(headerBytes));
  if (!kek) {
    return Error{ErrorCode::Denied, "The passphrase is not correct, or the key file has been modified.",
                 "key file unwrap"};
  }
  return std::unique_ptr<KeyService>(std::make_unique<MemoryKeyService>(std::move(kek).value()));
}

Result<std::unique_ptr<KeyService>> openPlatformKeystore() {
  return Error{ErrorCode::Unsupported,
               "No system keystore is available in this version. Choose a passphrase to protect your files.",
               "platform keystore not implemented"};
}

}  // namespace astra::crypto
