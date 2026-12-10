// M1-10: cryptography wrappers (known-answer tests against libsodium's own
// vectors and the RFCs, wrappers only) and the key service.
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

#include "base/fs.h"
#include "crypto/crypto.h"
#include "crypto/key_service.h"

namespace {

using namespace astra;
using namespace astra::crypto;

Bytes hex(std::string_view h) { return fromHex(h, h.size()).value(); }

template <std::size_t N>
Secret<N> secretFromHex(std::string_view h) { return Secret<N>::fromHex(h).value(); }

struct TempDir {
  std::filesystem::path path;
  TempDir() {
    std::array<std::uint8_t, 8> r{};
    randomBytes(r);
    path = std::filesystem::temp_directory_path() / ("astra-test-" + toHex(r));
    std::filesystem::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
};

// --- Known answers ---------------------------------------------------------
// libsodium test/default/aead_xchacha20poly1305.c and .exp.
TEST(CryptoKnownAnswer, XChaCha20Poly1305) {
  const Key key = secretFromHex<32>("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
  const Bytes nonce = hex("07000000404142434445464748494a4b4c4d4e4f50515253");
  const Bytes ad = hex("50515253c0c1c2c3c4c5c6c7");
  const std::string_view message =
      "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen "
      "would be it.";
  const Bytes sealed = crypto::detail::aeadSealWithNonce(
      key, std::span<const std::uint8_t, kNonceBytes>(nonce.data(), kNonceBytes), bytesOf(message), ad);
  EXPECT_EQ(toHex(ByteView(sealed).first(kNonceBytes)), toHex(nonce));
  EXPECT_EQ(toHex(ByteView(sealed).subspan(kNonceBytes)),
            "f8ebea4875044066fc162a0604e171feecfb3d20425248563bcfd5a155dcc47bbda70b86e5ab9b55002bd1274c02db35321acd7a"
            "f8b2e2d25015e136b7679458e9f43243bf719d639badb5feac03f80a19a96ef10cb1d15333a837b90946ba3854ee74da3f2585ef"
            "c7e1e170e17e15e563e77601f4f85cafa8e5877614e143e68420");
  const auto opened = aeadOpen(key, sealed, ad);
  ASSERT_TRUE(opened.ok());
  EXPECT_EQ(std::string(opened.value().begin(), opened.value().end()), message);
}

// RFC 7693 appendix A, truncated variant as produced by crypto_generichash
// with a 32-byte output.
TEST(CryptoKnownAnswer, Blake2b256) {
  EXPECT_EQ(toHex(hash(bytesOf("abc"))), "bddd813c634239723171ef3fee98579b94964e3bb1cb3e427262c8c068d52319");
  EXPECT_EQ(toHex(hash({})), "0e5751c026e543b2e8ab2eb06099daa1d1e5df47778f7787faab45cdf12fe3a8");
}

// RFC 8032 section 7.1, tests 1 and 2.
TEST(CryptoKnownAnswer, Ed25519) {
  const auto keys = SignKeyPair::fromSeed(secretFromHex<32>("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"));
  EXPECT_EQ(toHex(keys.publicKey), "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
  const Signature sig = sign(keys, {});
  EXPECT_EQ(toHex(sig), "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46b"
                        "d25bf5f0595bbe24655141438e7a100b");
  EXPECT_TRUE(verify(keys.publicKey, {}, sig));

  const auto keys2 = SignKeyPair::fromSeed(secretFromHex<32>("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb"));
  EXPECT_EQ(toHex(keys2.publicKey), "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c");
  const Bytes message = hex("72");
  const Signature sig2 = sign(keys2, message);
  EXPECT_EQ(toHex(sig2), "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c"
                         "387b2eaeb4302aeeb00d291612bb0c00");
  EXPECT_TRUE(verify(keys2.publicKey, message, sig2));
}

// libsodium test/default/pwhash_argon2id.c, tv() entry 6.
TEST(CryptoKnownAnswer, Argon2id) {
  const Bytes passphrase = hex("b540beb016a5366524d4605156493f9874514a5aa58818cd0c6dfffaa9e90205f17b");
  const Bytes saltBytes = hex("44071f6d181561670bda728d43fb79b4");
  Salt salt{};
  std::copy(saltBytes.begin(), saltBytes.end(), salt.begin());
  Bytes out(231);
  ASSERT_TRUE(crypto::detail::argon2id(out, std::string_view(reinterpret_cast<const char*>(passphrase.data()), passphrase.size()),
                               salt, 1, 1631659));
  EXPECT_EQ(toHex(out),
            "7fb72409b0987f8190c3729710e98c3f80c5a8727d425fdcde7f3644d467fe973f5b5fee683bd3fce812cb9ae5e9921a2d06c2f1"
            "905e4e839692f2b934b682f11a2fe2b90482ea5dd234863516dba6f52dc0702d324ec77d860c2e181f84472bd7104fedce071ffa"
            "93c5309494ad51623d214447a7b2b1462dc7d5d55a1f6fd5b54ce024118d86f0c6489d16545aaa87b6689dad9f2fb47fda9894f8"
            "e12b87d978b483ccd4cc5fd9595cdc7a818452f915ce2f7df95ec12b1c72e3788d473441d884f9748eb14703c21b45d82fd667b8"
            "5f5b2d98c13303b3fe76285531a826b6fc0fe8e3dddecf");
}

// --- Authenticated encryption ----------------------------------------------
TEST(CryptoAead, RoundTripAndFreshNonces) {
  const Key key = Key::random();
  const Bytes a = aeadSeal(key, bytesOf("payload"), bytesOf("context"));
  const Bytes b = aeadSeal(key, bytesOf("payload"), bytesOf("context"));
  EXPECT_NE(a, b) << "two seals of the same data must not repeat a nonce";
  EXPECT_EQ(a.size(), kNonceBytes + 7 + kTagBytes);
  EXPECT_EQ(aeadOpen(key, a, bytesOf("context")).value(), Bytes({'p', 'a', 'y', 'l', 'o', 'a', 'd'}));
  EXPECT_TRUE(aeadOpen(key, aeadSeal(key, {}, {}), {}).value().empty());
}

TEST(CryptoAead, RejectsEveryBitFlipWrongKeyAndWrongContext) {
  const Key key = Key::random();
  const Bytes sealed = aeadSeal(key, bytesOf("the quick brown fox"), bytesOf("ad"));
  for (std::size_t i = 0; i < sealed.size(); ++i) {
    for (unsigned bit = 0; bit < 8; ++bit) {
      Bytes bad = sealed;
      bad[i] = static_cast<std::uint8_t>(bad[i] ^ (1U << bit));
      const auto r = aeadOpen(key, bad, bytesOf("ad"));
      ASSERT_FALSE(r.ok()) << "byte " << i << " bit " << bit;
      ASSERT_EQ(r.error().code, ErrorCode::Tampered);
    }
  }
  EXPECT_FALSE(aeadOpen(Key::random(), sealed, bytesOf("ad")).ok());
  EXPECT_FALSE(aeadOpen(key, sealed, bytesOf("other")).ok());
  EXPECT_FALSE(aeadOpen(key, sealed, {}).ok());
  EXPECT_FALSE(aeadOpen(key, ByteView(sealed).first(sealed.size() - 1), bytesOf("ad")).ok());
  EXPECT_FALSE(aeadOpen(key, ByteView(sealed).first(kNonceBytes), bytesOf("ad")).ok());
  EXPECT_FALSE(aeadOpen(key, {}, bytesOf("ad")).ok());
}

TEST(CryptoAead, KeyWrap) {
  const Key kek = Key::random();
  const Key key = Key::random();
  const Bytes wrapped = wrapKey(kek, key, bytesOf("slot"));
  const auto back = unwrapKey(kek, wrapped, bytesOf("slot"));
  ASSERT_TRUE(back.ok());
  EXPECT_TRUE(back.value().equals(key.reveal()));
  EXPECT_FALSE(unwrapKey(Key::random(), wrapped, bytesOf("slot")).ok());
  EXPECT_FALSE(unwrapKey(kek, wrapped, bytesOf("other slot")).ok());
  Bytes longer = wrapped;
  longer.push_back(0);
  EXPECT_FALSE(unwrapKey(kek, longer, bytesOf("slot")).ok());
  // A wrapped key is not a valid ciphertext of anything else of the same size.
  EXPECT_FALSE(unwrapKey(kek, aeadSeal(kek, bytesOf("short"), bytesOf("slot")), bytesOf("slot")).ok());
}

// --- Key derivation ----------------------------------------------------------
TEST(CryptoKdf, DeterministicAndSaltDependent) {
  Salt salt{};
  randomBytes(salt);
  const auto a = deriveKey("correct horse", salt, KdfParams::interactive());
  const auto b = deriveKey("correct horse", salt, KdfParams::interactive());
  const auto c = deriveKey("correct horsf", salt, KdfParams::interactive());
  Salt other = salt;
  other[0] ^= 1U;
  const auto d = deriveKey("correct horse", other, KdfParams::interactive());
  ASSERT_TRUE(a.ok() && b.ok() && c.ok() && d.ok());
  EXPECT_TRUE(a.value().equals(b.value().reveal()));
  EXPECT_FALSE(a.value().equals(c.value().reveal()));
  EXPECT_FALSE(a.value().equals(d.value().reveal()));
}

TEST(CryptoKdf, RefusesWeakAndAbusiveParameters) {
  const Salt salt{};
  EXPECT_EQ(deriveKey("p", salt, {1, 64ULL << 20U}).error().code, ErrorCode::InvalidInput);
  EXPECT_EQ(deriveKey("p", salt, {2, 8ULL << 20U}).error().code, ErrorCode::InvalidInput);
  EXPECT_EQ(deriveKey("p", salt, {2, 64ULL << 30U}).error().code, ErrorCode::ResourceLimit);  // 64 GiB
  EXPECT_EQ(deriveKey("p", salt, {1000000, 64ULL << 20U}).error().code, ErrorCode::ResourceLimit);
  EXPECT_EQ(deriveKey("", salt, KdfParams::interactive()).error().code, ErrorCode::InvalidInput);
  EXPECT_TRUE(KdfParams{}.validate().ok());
}

// --- Sealed boxes and signatures -------------------------------------------
TEST(CryptoBox, SealedKeyOpensOnlyForTheRecipient) {
  const BoxKeyPair alice = BoxKeyPair::generate();
  const BoxKeyPair bob = BoxKeyPair::generate();
  const Key key = Key::random();
  const Bytes sealed = sealKeyTo(alice.publicKey, key);
  EXPECT_NE(sealed, sealKeyTo(alice.publicKey, key));
  ASSERT_TRUE(openSealedKey(alice, sealed).ok());
  EXPECT_TRUE(openSealedKey(alice, sealed).value().equals(key.reveal()));
  EXPECT_EQ(openSealedKey(bob, sealed).error().code, ErrorCode::Tampered);
  Bytes bad = sealed;
  bad[40] ^= 1U;
  EXPECT_FALSE(openSealedKey(alice, bad).ok());
  EXPECT_FALSE(openSealedKey(alice, ByteView(sealed).first(sealed.size() - 1)).ok());
}

TEST(CryptoSign, RejectsAlteredMessagesSignaturesAndKeys) {
  const SignKeyPair keys = SignKeyPair::generate();
  const Signature sig = sign(keys, bytesOf("policy bundle"));
  EXPECT_TRUE(verify(keys.publicKey, bytesOf("policy bundle"), sig));
  EXPECT_FALSE(verify(keys.publicKey, bytesOf("policy bundlf"), sig));
  EXPECT_FALSE(verify(SignKeyPair::generate().publicKey, bytesOf("policy bundle"), sig));
  for (std::size_t i = 0; i < sig.size(); ++i) {
    Signature bad = sig;
    bad[i] ^= 0x10U;
    EXPECT_FALSE(verify(keys.publicKey, bytesOf("policy bundle"), bad)) << i;
  }
  EXPECT_FALSE(verify(PublicKey{}, bytesOf("policy bundle"), sig));
}

// --- Streams -----------------------------------------------------------------
struct Stream {
  Key key = Key::random();
  std::array<std::uint8_t, kStreamHeaderBytes> header{};
  std::vector<Bytes> chunks;
  Stream() {
    StreamEncryptor enc(key);
    header = enc.header();
    chunks.push_back(enc.push(bytesOf("first"), bytesOf("file header"), false));
    chunks.push_back(enc.push(bytesOf("second"), {}, false));
    chunks.push_back(enc.push(bytesOf("third"), {}, true));
  }
  // Decrypts the given chunks in order; returns how many authenticated and
  // whether the last one carried the end mark.
  std::pair<std::size_t, bool> read(const std::vector<Bytes>& in, std::string_view firstAd = "file header",
                                    unsigned headerFlip = 0) const {
    auto h = header;
    h[3] = static_cast<std::uint8_t>(h[3] ^ headerFlip);
    auto dec = StreamDecryptor::create(key, h);
    bool last = false;
    std::size_t ok = 0;
    for (const Bytes& c : in) {
      if (!dec.value().pull(c, ok == 0 ? bytesOf(firstAd) : ByteView{}, last).ok()) break;
      ++ok;
    }
    return {ok, last};
  }
};

TEST(CryptoStream, AuthenticatesContentOrderAndEnd) {
  const Stream s;
  EXPECT_EQ(s.read(s.chunks), (std::pair<std::size_t, bool>{3, true}));
  // Truncation: every chunk verifies but the end mark never arrives.
  EXPECT_EQ(s.read({s.chunks[0], s.chunks[1]}), (std::pair<std::size_t, bool>{2, false}));
  // Reordering, duplication, and dropping a chunk all fail at the first wrong one.
  EXPECT_EQ(s.read({s.chunks[1], s.chunks[0], s.chunks[2]}).first, 0U);
  EXPECT_EQ(s.read({s.chunks[0], s.chunks[2]}).first, 1U);
  EXPECT_EQ(s.read({s.chunks[0], s.chunks[0]}).first, 1U);
  // The associated data of the first chunk is bound.
  EXPECT_EQ(s.read(s.chunks, "another header").first, 0U);
  // A chunk from another stream under the same key is refused.
  const Stream other;
  EXPECT_EQ(s.read({s.chunks[0], other.chunks[1]}).first, 1U);
  // Bit flips.
  for (std::size_t i = 0; i < s.chunks[1].size(); ++i) {
    auto bad = s.chunks;
    bad[1][i] ^= 1U;
    EXPECT_EQ(s.read(bad).first, 1U) << i;
  }
  EXPECT_EQ(s.read(s.chunks, "file header", 1U).first, 0U) << "an altered stream header";
}

// --- Encoding ----------------------------------------------------------------
TEST(CryptoEncoding, HexIsStrict) {
  EXPECT_EQ(toHex(hex("00ff10AB")), "00ff10ab");
  EXPECT_TRUE(fromHex("", 4).value().empty());
  for (const char* bad : {"0", "0g", "00 ", " 00", "0x00", "00:11"}) EXPECT_FALSE(fromHex(bad, 16).ok()) << bad;
  EXPECT_FALSE(fromHex("0011223344", 4).ok()) << "longer than allowed";
}

TEST(CryptoEncoding, KeyIdIsStableAndDoesNotRevealTheKey) {
  const Key a = secretFromHex<32>("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
  EXPECT_EQ(keyId(a), keyId(a));
  EXPECT_EQ(keyId(a).size(), 32U);
  EXPECT_NE(keyId(a), keyId(Key::random()));
  EXPECT_EQ(toHex(a.reveal()).find(keyId(a)), std::string::npos);
}

// --- Key service ---------------------------------------------------------------
TEST(KeyServiceTest, MemoryServiceWrapsAndUnwraps) {
  const auto service = MemoryKeyService::random();
  const auto other = MemoryKeyService::random();
  const Key key = Key::random();
  const auto wrapped = service->wrap(key, bytesOf("doc"));
  ASSERT_TRUE(wrapped.ok());
  EXPECT_TRUE(service->unwrap(wrapped.value(), bytesOf("doc")).value().equals(key.reveal()));
  EXPECT_FALSE(other->unwrap(wrapped.value(), bytesOf("doc")).ok());
  EXPECT_NE(service->keyId(), other->keyId());
}

TEST(KeyServiceTest, SealedKeyFileRoundTrip) {
  const TempDir dir;
  const auto path = dir.path / "server.kek";
  auto created = createSealedKeyFile(path, "operator passphrase", KdfParams::interactive());
  ASSERT_TRUE(created.ok()) << created.error().detail;
  EXPECT_TRUE(fs::isPrivateFile(path));
  const Key key = Key::random();
  const Bytes wrapped = created.value()->wrap(key, bytesOf("doc")).value();

  auto reopened = openSealedKeyFile(path, "operator passphrase");
  ASSERT_TRUE(reopened.ok()) << reopened.error().detail;
  EXPECT_EQ(reopened.value()->keyId(), created.value()->keyId());
  EXPECT_TRUE(reopened.value()->unwrap(wrapped, bytesOf("doc")).value().equals(key.reveal()));

  // The file does not contain the key it protects, in any encoding we use.
  const Bytes file = fs::readFile(path, 4096).value();
  EXPECT_EQ(toHex(file).find(toHex(key.reveal())), std::string::npos);
  EXPECT_EQ(file.size(), 113U);
}

TEST(KeyServiceTest, SealedKeyFileNegativeCases) {
  const TempDir dir;
  const auto path = dir.path / "server.kek";
  ASSERT_TRUE(createSealedKeyFile(path, "operator passphrase", KdfParams::interactive()).ok());
  // Never overwritten: that would destroy the only copy of the key.
  EXPECT_EQ(createSealedKeyFile(path, "other", KdfParams::interactive()).error().code, ErrorCode::Io);
  EXPECT_EQ(openSealedKeyFile(path, "wrong passphrase").error().code, ErrorCode::Denied);
  EXPECT_EQ(openSealedKeyFile(dir.path / "missing.kek", "x").error().code, ErrorCode::NotFound);
  EXPECT_FALSE(createSealedKeyFile(dir.path / "weak.kek", "x", {1, 1024}).ok());
  EXPECT_FALSE(std::filesystem::exists(dir.path / "weak.kek"));
  EXPECT_FALSE(createSealedKeyFile(dir.path / "empty.kek", "", KdfParams::interactive()).ok());

  const Bytes good = fs::readFile(path, 4096).value();
  const auto rewrite = [&](const Bytes& bytes) {
    std::filesystem::remove(path);
    ASSERT_TRUE(fs::writeNewPrivateFile(path, bytes).ok());
  };
  // One altered byte in each region: magic, cost parameters, salt, wrapped key.
  for (const std::size_t offset : {std::size_t{0}, std::size_t{25}, std::size_t{30}, std::size_t{60}, good.size() - 1}) {
    Bytes bad = good;
    bad[offset] ^= 1U;
    rewrite(bad);
    EXPECT_FALSE(openSealedKeyFile(path, "operator passphrase").ok()) << offset;
  }
  // Raising the stored cost to something absurd is refused, not attempted.
  Bytes costly = good;
  costly[9 + 8 + 5] = 0xFF;  // memlimit, far above the ceiling
  rewrite(costly);
  EXPECT_EQ(openSealedKeyFile(path, "operator passphrase").error().code, ErrorCode::ResourceLimit);
  rewrite(Bytes(good.begin(), good.end() - 1));
  EXPECT_FALSE(openSealedKeyFile(path, "operator passphrase").ok());
  rewrite(good);
  EXPECT_TRUE(openSealedKeyFile(path, "operator passphrase").ok());
#if !defined(_WIN32)
  std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::group_read);
  EXPECT_EQ(openSealedKeyFile(path, "operator passphrase").error().code, ErrorCode::Denied);
#endif
}

TEST(KeyServiceTest, NoKeystoreMeansAnExplicitMessageNotAPlaintextKey) {
  const auto r = openPlatformKeystore();
  ASSERT_FALSE(r.ok());
  EXPECT_EQ(r.error().code, ErrorCode::Unsupported);
  EXPECT_NE(r.error().userMessage.find("passphrase"), std::string::npos);
}

// --- File helpers ----------------------------------------------------------------
TEST(FsTest, PrivateExclusiveAndAtomicReplace) {
  const TempDir dir;
  const auto path = dir.path / "file.bin";
  const Bytes one{1, 2, 3};
  const Bytes two{4, 5, 6, 7};
  const Bytes three{8};
  ASSERT_TRUE(fs::writeNewPrivateFile(path, one).ok());
  EXPECT_TRUE(fs::isPrivateFile(path));
  EXPECT_FALSE(fs::writeNewPrivateFile(path, two).ok());
  EXPECT_EQ(fs::readFile(path, 16).value(), one);
  EXPECT_EQ(fs::readFile(path, 2).error().code, ErrorCode::ResourceLimit);
  EXPECT_EQ(fs::readFile(dir.path, 16).error().code, ErrorCode::NotFound);

  ASSERT_TRUE(fs::replaceFileAtomic(path, two, true).ok());
  EXPECT_EQ(fs::readFile(path, 16).value(), two);
  EXPECT_EQ(fs::readFile(fs::backupPathOf(path), 16).value(), one);
  ASSERT_TRUE(fs::replaceFileAtomic(path, three, true).ok());
  EXPECT_EQ(fs::readFile(fs::backupPathOf(path), 16).value(), two);
  EXPECT_TRUE(fs::isPrivateFile(path));
  // No temporary files are left behind.
  std::size_t count = 0;
  for (const auto& e : std::filesystem::directory_iterator(dir.path)) {
    (void)e;
    ++count;
  }
  EXPECT_EQ(count, 2U);
  // A save into a directory that does not exist fails and creates nothing.
  EXPECT_FALSE(fs::replaceFileAtomic(dir.path / "missing" / "x.bin", one, true).ok());
}

}  // namespace
