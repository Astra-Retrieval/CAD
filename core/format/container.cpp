#include "format/container.h"

#include <zstd.h>

#include <algorithm>
#include <cstring>
#include <set>

#include "doc/json_util.h"

namespace astra::format {

namespace {

using doc::detail::Json;
using doc::detail::parseStrict;

constexpr std::string_view kMagic{"ASTRACAD\0", 9};
constexpr std::string_view kCipher = "xchacha20poly1305-secretstream";
constexpr std::string_view kWriter = "0.1.0";
constexpr std::string_view kArchiveMagic = "APAY";
constexpr std::uint32_t kArchiveVersion = 1;
constexpr std::size_t kPrefixBytes = kMagic.size() + 2 + 4;
constexpr std::size_t kWrappedBytes = crypto::kNonceBytes + crypto::Key::size() + crypto::kTagBytes;
constexpr std::size_t kSealedBytes = crypto::kSealOverhead + crypto::Key::size();

Error tampered(std::string detail) {
  return Error{ErrorCode::Tampered, "This file is damaged or has been modified and cannot be opened.",
               std::move(detail)};
}
Error notOurs(std::string detail) {
  return Error{ErrorCode::InvalidInput, "This is not an Astra CAD file.", std::move(detail)};
}

// --- Little-endian framing -------------------------------------------------
void put(Bytes& out, std::uint64_t v, unsigned bytes) {
  for (unsigned i = 0; i < bytes; ++i) out.push_back(static_cast<std::uint8_t>((v >> (8U * i)) & 0xFFU));
}
void put(Bytes& out, std::string_view s) { out.insert(out.end(), s.begin(), s.end()); }
void put(Bytes& out, ByteView s) { out.insert(out.end(), s.begin(), s.end()); }

class Reader {
 public:
  explicit Reader(ByteView data) : data_(data) {}
  std::size_t remaining() const { return data_.size() - pos_; }
  bool get(std::uint64_t& v, unsigned bytes) {
    if (remaining() < bytes) return false;
    v = 0;
    for (unsigned i = 0; i < bytes; ++i) v |= static_cast<std::uint64_t>(data_[pos_ + i]) << (8U * i);
    pos_ += bytes;
    return true;
  }
  bool take(std::size_t n, ByteView& out) {
    if (remaining() < n) return false;
    out = data_.subspan(pos_, n);
    pos_ += n;
    return true;
  }

 private:
  ByteView data_;
  std::size_t pos_ = 0;
};

std::string_view text(ByteView b) {
  return {reinterpret_cast<const char*>(b.data()), b.size()};  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

Bytes slotContext(std::string_view documentId, std::string_view type) {
  Bytes ad;
  put(ad, "astra-slot-v1|");
  put(ad, documentId);
  put(ad, "|");
  put(ad, type);
  return ad;
}

bool validEntryName(std::string_view name) {
  if (name.empty() || name.size() > 255 || name.front() == '/' || name.find("..") != std::string_view::npos) return false;
  return std::all_of(name.begin(), name.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
           c == '-' || c == '/';
  });
}

// --- Header ----------------------------------------------------------------
struct Slot {
  std::string type;
  std::string keyId;       // keystore
  Bytes blob;              // wrapped or sealed key
  crypto::Salt salt{};     // passphrase
  crypto::KdfParams kdf;   // passphrase
  crypto::PublicKey publicKey{};  // recipient
};

struct Header {
  FileInfo info;
  std::vector<Slot> slots;
  crypto::Hash manifestHash{};
  std::size_t headerEnd = 0;  // offset of the stream header in the file
};

bool exactKeys(const Json& j, std::initializer_list<std::string_view> keys) {
  if (!j.is_object() || j.size() != keys.size()) return false;
  return std::all_of(keys.begin(), keys.end(), [&](std::string_view k) { return j.contains(k) && (j[k].is_string() || j[k].is_number_unsigned() || j[k].is_array()); });
}

Result<Bytes> hexField(const Json& j, std::string_view key, std::size_t exactBytes) {
  if (!j[key].is_string()) return notOurs("header field type");
  auto bytes = crypto::fromHex(j[key].get_ref<const std::string&>(), exactBytes);
  if (!bytes || bytes.value().size() != exactBytes) return notOurs("header hex field");
  return bytes;
}

Result<Header> parseHeader(ByteView file) {
  if (file.size() < kPrefixBytes || std::memcmp(file.data(), kMagic.data(), kMagic.size()) != 0) return notOurs("magic");
  Reader r(file.subspan(kMagic.size()));
  std::uint64_t version = 0;
  std::uint64_t headerLen = 0;
  (void)r.get(version, 2);
  (void)r.get(headerLen, 4);
  if (version != kContainerVersion) {
    return Error{ErrorCode::Unsupported, "This file was written by a newer version of Astra CAD.", "container version"};
  }
  ByteView headerBytes;
  if (headerLen == 0 || headerLen > kMaxHeaderBytes || !r.take(static_cast<std::size_t>(headerLen), headerBytes)) {
    return notOurs("header length");
  }
  auto parsed = parseStrict(text(headerBytes));
  if (!parsed) return notOurs("header json");
  const Json& j = parsed.value();
  if (!exactKeys(j, {"chunk_size", "cipher", "created_with", "document_id", "key_slots", "manifest_hash",
                     "schema_version"}) ||
      !j["cipher"].is_string() || !j["created_with"].is_string() || !j["document_id"].is_string() ||
      !j["chunk_size"].is_number_unsigned() || !j["schema_version"].is_number_unsigned() || !j["key_slots"].is_array()) {
    return notOurs("header layout");
  }
  // Canonical form only: one header has exactly one byte representation.
  if (j.dump() != text(headerBytes)) return notOurs("header not canonical");
  if (j["cipher"].get_ref<const std::string&>() != kCipher || j["chunk_size"].get<std::uint64_t>() != kChunkBytes) {
    return Error{ErrorCode::Unsupported, "This file uses protection that this version does not support.", "cipher"};
  }
  Header h;
  h.headerEnd = kPrefixBytes + static_cast<std::size_t>(headerLen);
  h.info.documentId = j["document_id"].get<std::string>();
  h.info.createdWith = j["created_with"].get<std::string>();
  if (h.info.documentId.size() != 32 || !crypto::fromHex(h.info.documentId, 16) || h.info.createdWith.size() > 64) {
    return notOurs("header ids");
  }
  const auto schema = j["schema_version"].get<std::uint64_t>();
  if (schema == 0 || schema > 1000000) return notOurs("schema version");
  h.info.schemaVersion = static_cast<int>(schema);
  auto manifest = hexField(j, "manifest_hash", 32);
  if (!manifest) return manifest.error();
  std::copy(manifest.value().begin(), manifest.value().end(), h.manifestHash.begin());
  if (j["key_slots"].empty() || j["key_slots"].size() > kMaxSlots) return notOurs("slot count");
  for (const Json& s : j["key_slots"]) {
    if (!s.is_object() || !s.contains("type") || !s["type"].is_string()) return notOurs("slot layout");
    Slot slot;
    slot.type = s["type"].get<std::string>();
    if (slot.type == "keystore" && exactKeys(s, {"key_id", "type", "wrapped"}) && s["key_id"].is_string()) {
      slot.keyId = s["key_id"].get<std::string>();
      auto blob = hexField(s, "wrapped", kWrappedBytes);
      if (!blob || slot.keyId.size() != 32) return notOurs("keystore slot");
      slot.blob = std::move(blob).value();
    } else if (slot.type == "passphrase" && exactKeys(s, {"memlimit", "opslimit", "salt", "type", "wrapped"}) &&
               s["memlimit"].is_number_unsigned() && s["opslimit"].is_number_unsigned()) {
      slot.kdf = {s["opslimit"].get<std::uint64_t>(), s["memlimit"].get<std::uint64_t>()};
      auto salt = hexField(s, "salt", crypto::kSaltBytes);
      auto blob = hexField(s, "wrapped", kWrappedBytes);
      if (!salt || !blob) return notOurs("passphrase slot");
      std::copy(salt.value().begin(), salt.value().end(), slot.salt.begin());
      slot.blob = std::move(blob).value();
    } else if (slot.type == "recipient" && exactKeys(s, {"public_key", "sealed", "type"})) {
      auto key = hexField(s, "public_key", 32);
      auto blob = hexField(s, "sealed", kSealedBytes);
      if (!key || !blob) return notOurs("recipient slot");
      std::copy(key.value().begin(), key.value().end(), slot.publicKey.begin());
      slot.blob = std::move(blob).value();
    } else {
      return Error{ErrorCode::Unsupported, "This file uses a kind of key that this version does not support.",
                   "slot type"};
    }
    h.info.slotTypes.push_back(slot.type);
    h.slots.push_back(std::move(slot));
  }
  return h;
}

// Finds the data key. Distinguishes "no key offered fits" (Denied) from "a
// key fits but the slot does not authenticate" (also Denied for passphrases,
// where a wrong passphrase is the likely cause; Tampered otherwise).
Result<crypto::Key> unlockDataKey(const Header& h, const Unlock& unlock) {
  std::optional<Error> failure;
  for (const Slot& slot : h.slots) {
    const Bytes ad = slotContext(h.info.documentId, slot.type);
    if (slot.type == "keystore" && unlock.keystore != nullptr && unlock.keystore->keyId() == slot.keyId) {
      auto key = unlock.keystore->unwrap(slot.blob, ad);
      if (key) return key;
      failure = tampered("keystore slot");
    } else if (slot.type == "passphrase" && unlock.passphrase) {
      auto wrapping = crypto::deriveKey(*unlock.passphrase, slot.salt, slot.kdf);
      if (!wrapping) {
        failure = wrapping.error();
        continue;
      }
      auto key = crypto::unwrapKey(wrapping.value(), slot.blob, ad);
      if (key) return key;
      if (!failure) {
        failure = Error{ErrorCode::Denied, "The passphrase is not correct, or the file has been modified.",
                        "passphrase slot"};
      }
    } else if (slot.type == "recipient" && unlock.recipient != nullptr &&
               unlock.recipient->publicKey == slot.publicKey) {
      auto key = crypto::openSealedKey(*unlock.recipient, slot.blob);
      if (key) return key;
      failure = tampered("recipient slot");
    }
  }
  if (failure) return *failure;
  return Error{ErrorCode::Denied, "This file cannot be opened with the keys available here.", "no matching key slot"};
}

}  // namespace

// --- Archive ---------------------------------------------------------------
namespace detail {

Bytes packArchive(const std::vector<Entry>& entries, int schemaVersion, crypto::Hash& manifestHash) {
  Json list = Json::array();
  for (const Entry& e : entries) {
    list.push_back(Json{{"name", e.name}, {"size", e.data.size()}, {"blake2b", crypto::toHex(crypto::hash(e.data))}});
  }
  const std::string manifest =
      Json{{"schema_version", schemaVersion}, {"writer", kWriter}, {"entries", std::move(list)}}.dump();
  manifestHash = crypto::hash(crypto::bytesOf(manifest));

  Bytes out;
  put(out, kArchiveMagic);
  put(out, kArchiveVersion, 4);
  put(out, entries.size() + 1, 4);
  const auto add = [&](std::string_view name, ByteView data) {
    Bytes packed(ZSTD_compressBound(data.size()));
    const std::size_t n = ZSTD_compress(packed.data(), packed.size(), data.data(), data.size(), 3);
    packed.resize(ZSTD_isError(n) != 0U ? 0 : n);  // cannot fail with a bound-sized buffer
    put(out, name.size(), 2);
    put(out, name);
    put(out, data.size(), 8);
    put(out, packed.size(), 8);
    put(out, ByteView(packed));
  };
  add("manifest.json", crypto::bytesOf(manifest));
  for (const Entry& e : entries) add(e.name, e.data);
  return out;
}

Result<std::vector<Entry>> unpackArchive(ByteView archive, const crypto::Hash& manifestHash, int schemaVersion) {
  Reader r(archive);
  ByteView magic;
  std::uint64_t version = 0;
  std::uint64_t count = 0;
  if (!r.take(kArchiveMagic.size(), magic) || text(magic) != kArchiveMagic || !r.get(version, 4) ||
      version != kArchiveVersion || !r.get(count, 4) || count == 0 || count > kMaxEntries) {
    return tampered("archive prefix");
  }
  std::vector<Entry> entries;
  std::set<std::string, std::less<>> names;
  std::size_t total = 0;
  for (std::uint64_t i = 0; i < count; ++i) {
    std::uint64_t nameLen = 0;
    std::uint64_t rawLen = 0;
    std::uint64_t packedLen = 0;
    ByteView name;
    ByteView packed;
    if (!r.get(nameLen, 2) || !r.take(static_cast<std::size_t>(nameLen), name) || !r.get(rawLen, 8) ||
        !r.get(packedLen, 8) || packedLen > r.remaining() || !r.take(static_cast<std::size_t>(packedLen), packed)) {
      return tampered("archive entry framing");
    }
    if (!validEntryName(text(name)) || !names.insert(std::string(text(name))).second) return tampered("archive entry name");
    if (rawLen > kMaxPayloadBytes || total + rawLen > kMaxPayloadBytes) {
      return Error{ErrorCode::ResourceLimit, "The file is too large to open.", "payload size limit"};
    }
    // The declared size must be what the compressed frame says, before any
    // memory is committed to it.
    if (ZSTD_getFrameContentSize(packed.data(), packed.size()) != rawLen) return tampered("archive entry size");
    total += static_cast<std::size_t>(rawLen);
    Entry e{std::string(text(name)), Bytes(static_cast<std::size_t>(rawLen))};
    const std::size_t n = ZSTD_decompress(e.data.data(), e.data.size(), packed.data(), packed.size());
    if (ZSTD_isError(n) != 0U || n != e.data.size()) return tampered("archive entry data");
    entries.push_back(std::move(e));
  }
  if (r.remaining() != 0) return tampered("archive trailing bytes");
  if (entries.front().name != "manifest.json" || crypto::hash(entries.front().data) != manifestHash) {
    return tampered("manifest hash");
  }
  auto manifest = parseStrict(text(entries.front().data));
  if (!manifest || !manifest.value().is_object() || !manifest.value().contains("entries") ||
      !manifest.value()["entries"].is_array() || !manifest.value().contains("schema_version") ||
      manifest.value()["schema_version"] != schemaVersion ||
      manifest.value()["entries"].size() != entries.size() - 1) {
    return tampered("manifest layout");
  }
  std::size_t index = 1;
  for (const Json& m : manifest.value()["entries"]) {
    const Entry& e = entries[index++];
    if (!m.is_object() || m.value("name", "") != e.name || !m.contains("size") || m["size"] != e.data.size() ||
        m.value("blake2b", "") != crypto::toHex(crypto::hash(e.data))) {
      return tampered("manifest entry");
    }
  }
  entries.erase(entries.begin());
  return entries;
}

}  // namespace detail

// --- Container -------------------------------------------------------------
Result<Bytes> writeContainer(const std::vector<Entry>& entries, int schemaVersion, const Protect& protect) {
  if (protect.keystore == nullptr && !protect.passphrase && protect.recipients.empty()) {
    return Error{ErrorCode::InvalidInput, "A file needs at least one way to unlock it.", "no key slot requested"};
  }
  if (entries.size() + 1 > kMaxEntries || schemaVersion <= 0) {
    return Error{ErrorCode::InvalidInput, "The file content is not valid.", "entry count or schema"};
  }
  std::size_t total = 0;
  for (const Entry& e : entries) {
    if (!validEntryName(e.name) || e.name == "manifest.json") {
      return Error{ErrorCode::InvalidInput, "The file content is not valid.", "entry name"};
    }
    total += e.data.size();
  }
  if (total > kMaxPayloadBytes) return Error{ErrorCode::ResourceLimit, "The document is too large to save.", "payload size"};

  std::string documentId = protect.documentId;
  if (documentId.empty()) {
    std::array<std::uint8_t, 16> raw{};
    crypto::randomBytes(raw);
    documentId = crypto::toHex(raw);
  } else if (documentId.size() != 32 || !crypto::fromHex(documentId, 16)) {
    return Error{ErrorCode::InvalidInput, "The document identifier is not valid.", "document id"};
  }

  const crypto::Key dataKey = crypto::Key::random();
  Json slots = Json::array();
  if (protect.keystore != nullptr) {
    auto wrapped = protect.keystore->wrap(dataKey, slotContext(documentId, "keystore"));
    if (!wrapped) return wrapped.error();
    slots.push_back(Json{{"type", "keystore"}, {"key_id", protect.keystore->keyId()},
                         {"wrapped", crypto::toHex(wrapped.value())}});
  }
  if (protect.passphrase) {
    crypto::Salt salt{};
    crypto::randomBytes(salt);
    auto wrapping = crypto::deriveKey(*protect.passphrase, salt, protect.kdf);
    if (!wrapping) return wrapping.error();
    slots.push_back(Json{{"type", "passphrase"}, {"salt", crypto::toHex(salt)}, {"opslimit", protect.kdf.opslimit},
                         {"memlimit", protect.kdf.memlimit},
                         {"wrapped", crypto::toHex(crypto::wrapKey(wrapping.value(), dataKey,
                                                                   slotContext(documentId, "passphrase")))}});
  }
  for (const crypto::PublicKey& recipient : protect.recipients) {
    slots.push_back(Json{{"type", "recipient"}, {"public_key", crypto::toHex(recipient)},
                         {"sealed", crypto::toHex(crypto::sealKeyTo(recipient, dataKey))}});
  }
  if (slots.size() > kMaxSlots) return Error{ErrorCode::InvalidInput, "Too many ways to unlock the file.", "slot count"};

  crypto::Hash manifestHash{};
  const Bytes archive = detail::packArchive(entries, schemaVersion, manifestHash);
  const std::string header = Json{{"chunk_size", kChunkBytes},
                                  {"cipher", kCipher},
                                  {"created_with", kWriter},
                                  {"document_id", documentId},
                                  {"key_slots", std::move(slots)},
                                  {"manifest_hash", crypto::toHex(manifestHash)},
                                  {"schema_version", schemaVersion}}
                                 .dump();
  if (header.size() > kMaxHeaderBytes) return Error{ErrorCode::InvalidInput, "Too many ways to unlock the file.", "header size"};

  Bytes out;
  out.reserve(kPrefixBytes + header.size() + archive.size() + archive.size() / kChunkBytes * crypto::kStreamOverhead + 64);
  put(out, kMagic);
  put(out, kContainerVersion, 2);
  put(out, header.size(), 4);
  put(out, header);
  const Bytes bound = out;  // everything so far is authenticated with the first chunk
  crypto::StreamEncryptor stream(dataKey);
  put(out, ByteView(stream.header()));
  std::size_t offset = 0;
  bool first = true;
  do {
    const std::size_t n = std::min(kChunkBytes, archive.size() - offset);
    const bool last = offset + n == archive.size();
    put(out, ByteView(stream.push(ByteView(archive).subspan(offset, n), first ? ByteView(bound) : ByteView{}, last)));
    offset += n;
    first = false;
  } while (offset < archive.size());
  return out;
}

Result<FileInfo> inspect(ByteView file) {
  auto header = parseHeader(file);
  if (!header) return header.error();
  return header.value().info;
}

Result<Opened> readContainer(ByteView file, const Unlock& unlock) {
  if (file.size() > kMaxFileBytes) return Error{ErrorCode::ResourceLimit, "The file is too large to open.", "file size"};
  auto parsed = parseHeader(file);
  if (!parsed) return parsed.error();
  const Header& h = parsed.value();
  auto dataKey = unlockDataKey(h, unlock);
  if (!dataKey) return dataKey.error();

  Reader r(file.subspan(h.headerEnd));
  ByteView streamHeader;
  if (!r.take(crypto::kStreamHeaderBytes, streamHeader)) return tampered("stream header missing");
  auto stream = crypto::StreamDecryptor::create(
      dataKey.value(), std::span<const std::uint8_t, crypto::kStreamHeaderBytes>(streamHeader.data(), crypto::kStreamHeaderBytes));
  if (!stream) return tampered("stream header");
  Bytes archive;
  archive.reserve(r.remaining());
  bool first = true;
  bool last = false;
  while (!last) {
    ByteView chunk;
    const std::size_t n = std::min(kChunkBytes + crypto::kStreamOverhead, r.remaining());
    if (n == 0 || !r.take(n, chunk)) return tampered("stream truncated");
    auto plain = stream.value().pull(chunk, first ? file.first(h.headerEnd) : ByteView{}, last);
    if (!plain) return tampered("stream chunk");
    // Only the final chunk may be short.
    if (!last && plain.value().size() != kChunkBytes) return tampered("short chunk before the end");
    archive.insert(archive.end(), plain.value().begin(), plain.value().end());
    first = false;
  }
  if (r.remaining() != 0) return tampered("bytes after the end of the stream");
  auto entries = detail::unpackArchive(archive, h.manifestHash, h.info.schemaVersion);
  if (!entries) return entries.error();
  return Opened{h.info, std::move(entries).value()};
}

}  // namespace astra::format
