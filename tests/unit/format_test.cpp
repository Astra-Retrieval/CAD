// M1-11 and M1-18: the encrypted native file, its tamper matrix, schema
// migration, atomic save, and encrypted autosave.
#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <fstream>

#include "base/fs.h"
#include "base/tolerance.h"
#include "doc/serialize.h"
#include "format/autosave.h"
#include "format/native_file.h"
#include "geom/ops.h"

#ifndef ASTRA_FIXTURE_DIR
#error "ASTRA_FIXTURE_DIR must be defined by the build"
#endif

namespace {

using namespace astra;
using namespace astra::format;
using crypto::KdfParams;
using doc::ObjectId;
using doc::Value;

const std::string kFixturePassphrase = "fixture passphrase, not a secret";

struct TempDir {
  std::filesystem::path path;
  TempDir() {
    std::array<std::uint8_t, 8> r{};
    crypto::randomBytes(r);
    path = std::filesystem::temp_directory_path() / ("astra-format-" + crypto::toHex(r));
    std::filesystem::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
};

Value mm(double v) { return Value{doc::Quantity{v, doc::Dimension::Length, "mm", ""}}; }

// A small part: a moved box, a cylinder, a group of both, and a parameter.
// `padding` adds incompressible text so that the payload spans several chunks.
void build(doc::Document& d, std::size_t padding = 0) {
  auto tx = d.begin();
  const auto box = tx.create("Part.Box", "Gehäuse — 梁", {{"length", mm(10)}, {"width", mm(20)}, {"height", mm(30)}});
  const auto cyl = tx.create("Part.Cylinder", {}, {{"radius", mm(5)}, {"height", mm(40)}});
  ASSERT_TRUE(tx.set(box.value(), "placement",
                     Value{doc::Placement{{100, 0, 0}, {0, 0, 0.7071067811865476, 0.7071067811865476}}}).ok());
  ASSERT_TRUE(tx.create("Core.Group", {}, {{"members", Value{doc::ObjectRefList{{box.value(), cyl.value()}}}}}).ok());
  ASSERT_TRUE(tx.create("Core.Parameter", "wall", {{"value", Value{doc::Quantity{2.5, doc::Dimension::Length, "mm", "t + 0.5"}}}}).ok());
  ASSERT_TRUE(tx.setSuppressed(cyl.value(), false).ok());
  ASSERT_TRUE(d.commit(std::move(tx), "build").ok());
  if (padding > 0) {
    // Random hex compresses to about half its size.
    Bytes noise(padding);
    crypto::randomBytes(noise);
    auto pad = d.begin();
    ASSERT_TRUE(pad.rename(4, crypto::toHex(ByteView(noise).first(100))).ok());
    ASSERT_TRUE(d.commit(std::move(pad), "pad").ok());
  }
  d.recompute();
}

struct Sample {
  doc::Document document{doc::TypeRegistry::builtin()};
  std::unique_ptr<crypto::MemoryKeyService> keys = crypto::MemoryKeyService::random();
  Sample() { build(document); }
  Protect protect() const {
    Protect p;
    p.keystore = keys.get();
    return p;
  }
  Unlock unlock() const {
    Unlock u;
    u.keystore = keys.get();
    return u;
  }
  Bytes file() const { return serialize(document.snapshot()->model, protect()).value(); }
};

// Offset of the first byte after the plaintext header.
std::size_t headerEnd(const Bytes& f) {
  std::size_t len = 0;
  for (std::size_t i = 0; i < 4; ++i) len |= static_cast<std::size_t>(f[11 + i]) << (8U * i);
  return 15 + len;
}

Result<Loaded> open(const Bytes& file, const Unlock& unlock) {
  return deserialize(file, unlock, *doc::TypeRegistry::builtin());
}

// --- Round trip ----------------------------------------------------------------
TEST(NativeFile, SaveReloadRecomputeGivesTheSameModelAndGeometry) {
  const Sample s;
  const auto loaded = open(s.file(), s.unlock());
  ASSERT_TRUE(loaded.ok()) << loaded.error().detail;
  const auto before = s.document.snapshot();
  EXPECT_TRUE(doc::sameModel(loaded.value().model, before->model));
  EXPECT_EQ(loaded.value().model.nextId, before->model.nextId);
  EXPECT_EQ(loaded.value().info.schemaVersion, kSchemaVersion);
  EXPECT_EQ(loaded.value().info.slotTypes, (std::vector<std::string>{"keystore"}));

  doc::Document reopened{doc::TypeRegistry::builtin()};
  ASSERT_TRUE(reopened.restore(loaded.value().model).ok());
  EXPECT_FALSE(reopened.canUndo()) << "opening a file is not an undo step";
  reopened.recompute();
  const auto after = reopened.snapshot();
  ASSERT_EQ(after->states.size(), before->states.size());
  int shapes = 0;
  for (const auto& [id, state] : before->states) {
    const doc::ObjectState* other = after->state(id);
    ASSERT_NE(other, nullptr);
    EXPECT_EQ(other->status, state.status);
    ASSERT_TRUE(state.output && other->output);
    EXPECT_EQ(other->output->hash, state.output->hash) << id;
    if (state.output->shape.isNull()) continue;
    ++shapes;
    const auto a = geom::massProperties(state.output->shape).value();
    const auto b = geom::massProperties(other->output->shape).value();
    EXPECT_NEAR(a.volume, b.volume, a.volume * tol::kGoldenRelative);
    EXPECT_NEAR(a.area, b.area, a.area * tol::kGoldenRelative);
    EXPECT_NEAR(a.centroid.x, b.centroid.x, tol::kModelLinear);
    EXPECT_NEAR(a.centroid.y, b.centroid.y, tol::kModelLinear);
    EXPECT_NEAR(a.centroid.z, b.centroid.z, tol::kModelLinear);
    EXPECT_EQ(state.output->shape.count(geom::ShapeKind::Face), other->output->shape.count(geom::ShapeKind::Face));
  }
  EXPECT_EQ(shapes, 2);
  // Editing continues with fresh ids after the reload.
  auto tx = reopened.begin();
  EXPECT_EQ(tx.create("Part.Box").value(), before->model.nextId);
}

TEST(NativeFile, RequiredEntriesAreByteIdenticalAcrossSavesAndKeys) {
  const Sample s;
  Protect withPassphrase;
  withPassphrase.passphrase = "another way in";
  withPassphrase.kdf = KdfParams::interactive();
  const Bytes a = s.file();
  const Bytes b = s.file();
  const Bytes c = serialize(s.document.snapshot()->model, withPassphrase).value();
  EXPECT_NE(a, b) << "ciphertext differs on every save: fresh data key and nonces";
  Unlock byPassphrase;
  byPassphrase.passphrase = "another way in";
  const auto ea = readContainer(a, s.unlock()).value().entries;
  const auto eb = readContainer(b, s.unlock()).value().entries;
  const auto ec = readContainer(c, byPassphrase).value().entries;
  ASSERT_EQ(ea.size(), 4U);
  for (std::size_t i = 0; i < ea.size(); ++i) {
    EXPECT_EQ(ea[i].name, eb[i].name);
    EXPECT_EQ(ea[i].data, eb[i].data) << ea[i].name;
    EXPECT_EQ(ea[i].data, ec[i].data) << ea[i].name;
  }
  EXPECT_EQ(ea[0].name, "document.json");
  // And the entries are exactly what the model serializes to.
  const auto expected = requiredEntries(s.document.snapshot()->model);
  for (std::size_t i = 0; i < ea.size(); ++i) EXPECT_EQ(ea[i].data, expected[i].data);
}

TEST(NativeFile, CanonicalDocumentJsonIsStable) {
  const Sample s;
  const std::string text = doc::modelToJson(s.document.snapshot()->model);
  const auto back = doc::modelFromJson(text, *doc::TypeRegistry::builtin());
  ASSERT_TRUE(back.ok());
  EXPECT_EQ(doc::modelToJson(back.value()), text);
  EXPECT_EQ(text.find(' '), text.find(" — ")) << "no insignificant whitespace";
  EXPECT_EQ(text.rfind(R"({"next_id":"5","objects":[{"id":"1","name":"Gehäuse — 梁","props":{"height":)", 0), 0U) << text.substr(0, 120);
}

TEST(NativeFile, ThePlaintextHeaderRevealsNothingAboutTheDesign) {
  const Sample s;
  const Bytes file = s.file();
  const std::string raw(file.begin(), file.end());
  for (const char* secret : {"Gehäuse", "Part.Box", "wall", "document.json", "length", "t + 0.5"}) {
    EXPECT_EQ(raw.find(secret), std::string::npos) << secret;
  }
  const auto info = inspect(file);
  ASSERT_TRUE(info.ok());
  EXPECT_EQ(info.value().documentId.size(), 32U);
  EXPECT_EQ(std::memcmp(file.data(), "ASTRACAD\0", 9), 0);
}

// --- Key slots --------------------------------------------------------------------
TEST(NativeFile, EverySlotTypeOpensAndTheWrongKeyDoesNot) {
  const Sample s;
  const crypto::BoxKeyPair server = crypto::BoxKeyPair::generate();
  const crypto::BoxKeyPair stranger = crypto::BoxKeyPair::generate();
  Protect p = s.protect();
  p.passphrase = "correct horse battery staple";
  p.kdf = KdfParams::interactive();
  p.recipients = {server.publicKey};
  const Bytes file = serialize(s.document.snapshot()->model, p).value();
  EXPECT_EQ(inspect(file).value().slotTypes, (std::vector<std::string>{"keystore", "passphrase", "recipient"}));

  Unlock byPassphrase;
  byPassphrase.passphrase = "correct horse battery staple";
  Unlock byRecipient;
  byRecipient.recipient = &server;
  for (const Unlock& u : {s.unlock(), byPassphrase, byRecipient}) {
    const auto loaded = open(file, u);
    ASSERT_TRUE(loaded.ok()) << loaded.error().detail;
    EXPECT_TRUE(doc::sameModel(loaded.value().model, s.document.snapshot()->model));
  }

  const auto otherKeys = crypto::MemoryKeyService::random();
  Unlock wrongKeystore;
  wrongKeystore.keystore = otherKeys.get();
  Unlock wrongPassphrase;
  wrongPassphrase.passphrase = "correct horse battery stapler";
  Unlock wrongRecipient;
  wrongRecipient.recipient = &stranger;
  for (const Unlock& u : {Unlock{}, wrongKeystore, wrongPassphrase, wrongRecipient}) {
    const auto r = open(file, u);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::Denied);
    EXPECT_FALSE(r.error().userMessage.empty());
  }
  EXPECT_NE(open(file, wrongPassphrase).error().userMessage.find("passphrase"), std::string::npos);
}

TEST(NativeFile, SavingNeedsAtLeastOneKeyAndSoundSettings) {
  const Sample s;
  const doc::Model& model = s.document.snapshot()->model;
  EXPECT_FALSE(serialize(model, Protect{}).ok());
  Protect weak;
  weak.passphrase = "p";
  weak.kdf = {1, 1024};
  EXPECT_FALSE(serialize(model, weak).ok());
  Protect badId = s.protect();
  badId.documentId = "not-an-id";
  EXPECT_FALSE(serialize(model, badId).ok());
  Protect keepId = s.protect();
  keepId.documentId = "00112233445566778899aabbccddeeff";
  EXPECT_EQ(inspect(serialize(model, keepId).value()).value().documentId, keepId.documentId);
  EXPECT_FALSE(serialize(model, s.protect(), {Entry{"document.json", {}}}).ok());
  EXPECT_FALSE(serialize(model, s.protect(), {Entry{"../escape", {}}}).ok());
}

// --- Tamper matrix (SECURITY.md 13) -------------------------------------------------
// Every single-bit change anywhere in the file must be refused: prefix,
// header, key slot, stream header, every chunk.
TEST(NativeFileTamper, EveryBitFlipIsRefused) {
  const Sample s;
  const Bytes file = s.file();
  ASSERT_LT(file.size(), 4096U);
  for (std::size_t i = 0; i < file.size(); ++i) {
    for (unsigned bit = 0; bit < 8; ++bit) {
      Bytes bad = file;
      bad[i] = static_cast<std::uint8_t>(bad[i] ^ (1U << bit));
      const auto r = open(bad, s.unlock());
      ASSERT_FALSE(r.ok()) << "byte " << i << " bit " << bit << " was accepted";
      ASSERT_FALSE(r.error().userMessage.empty());
    }
  }
}

TEST(NativeFileTamper, EveryTruncationAndAnyAppendedByteIsRefused) {
  const Sample s;
  const Bytes file = s.file();
  for (std::size_t n = 0; n < file.size(); ++n) {
    ASSERT_FALSE(open(Bytes(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(n)), s.unlock()).ok()) << n;
  }
  Bytes longer = file;
  longer.push_back(0);
  EXPECT_EQ(open(longer, s.unlock()).error().code, ErrorCode::Tampered);
}

// A payload of several chunks: reordering, dropping, duplicating, and
// truncating at a chunk boundary are each refused.
TEST(NativeFileTamper, ChunkReorderDropDuplicateAndBoundaryTruncation) {
  doc::Document d{doc::TypeRegistry::builtin()};
  build(d);
  // About 400 KiB of incompressible text in a property-free place: names are
  // limited to 256 bytes, so use many objects with random names.
  auto tx = d.begin();
  for (int i = 0; i < 2500; ++i) {
    Bytes noise(100);
    crypto::randomBytes(noise);
    ASSERT_TRUE(tx.create("Core.Parameter", crypto::toHex(noise)).ok());
  }
  ASSERT_TRUE(d.commit(std::move(tx), "bulk").ok());
  const auto keys = crypto::MemoryKeyService::random();
  Protect p;
  p.keystore = keys.get();
  Unlock u;
  u.keystore = keys.get();
  const Bytes file = serialize(d.snapshot()->model, p).value();
  ASSERT_TRUE(open(file, u).ok());

  // Locate the chunks: prefix, header, 24-byte stream header, then full chunks.
  const std::size_t start = headerEnd(file) + crypto::kStreamHeaderBytes;
  const std::size_t chunk = kChunkBytes + crypto::kStreamOverhead;
  const std::size_t count = (file.size() - start + chunk - 1) / chunk;
  ASSERT_GE(count, 3U) << "the test needs at least three chunks";
  const auto slice = [&](std::size_t i) {
    const std::size_t from = start + i * chunk;
    return Bytes(file.begin() + static_cast<std::ptrdiff_t>(from),
                 file.begin() + static_cast<std::ptrdiff_t>(std::min(from + chunk, file.size())));
  };
  const auto assemble = [&](const std::vector<std::size_t>& order) {
    Bytes out(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(start));
    for (const std::size_t i : order) {
      const Bytes c = slice(i);
      out.insert(out.end(), c.begin(), c.end());
    }
    return out;
  };
  std::vector<std::size_t> identity(count);
  for (std::size_t i = 0; i < count; ++i) identity[i] = i;
  ASSERT_EQ(assemble(identity), file);

  auto swapped = identity;
  std::swap(swapped[0], swapped[1]);
  EXPECT_EQ(open(assemble(swapped), u).error().code, ErrorCode::Tampered) << "first two chunks swapped";
  swapped = identity;
  std::swap(swapped[1], swapped[count - 1]);
  EXPECT_EQ(open(assemble(swapped), u).error().code, ErrorCode::Tampered) << "middle and last swapped";
  auto dropped = identity;
  dropped.erase(dropped.begin() + 1);
  EXPECT_EQ(open(assemble(dropped), u).error().code, ErrorCode::Tampered) << "a middle chunk removed";
  auto duplicated = identity;
  duplicated.insert(duplicated.begin() + 1, 1);
  EXPECT_EQ(open(assemble(duplicated), u).error().code, ErrorCode::Tampered) << "a chunk repeated";
  auto truncated = identity;
  truncated.pop_back();
  EXPECT_EQ(open(assemble(truncated), u).error().code, ErrorCode::Tampered) << "cut exactly at a chunk boundary";
  // One flipped bit in each chunk.
  for (std::size_t i = 0; i < count; ++i) {
    Bytes bad = file;
    bad[start + i * chunk + 5] ^= 0x40U;
    EXPECT_EQ(open(bad, u).error().code, ErrorCode::Tampered) << "chunk " << i;
  }
}

TEST(NativeFileTamper, HeadersAndSlotsCannotBeMovedBetweenFiles) {
  const Sample s;
  const Bytes a = s.file();
  const Bytes b = s.file();  // same model, same key service, different data key
  const auto split = [](const Bytes& f) { return headerEnd(f); };
  // Header of A in front of the body of B, and the reverse.
  Bytes headerA(a.begin(), a.begin() + static_cast<std::ptrdiff_t>(split(a)));
  headerA.insert(headerA.end(), b.begin() + static_cast<std::ptrdiff_t>(split(b)), b.end());
  EXPECT_EQ(open(headerA, s.unlock()).error().code, ErrorCode::Tampered);
  Bytes headerB(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(split(b)));
  headerB.insert(headerB.end(), a.begin() + static_cast<std::ptrdiff_t>(split(a)), a.end());
  EXPECT_EQ(open(headerB, s.unlock()).error().code, ErrorCode::Tampered);

  // A slot copied into a file with another document id does not unwrap: the
  // id is part of what the slot authenticates.
  std::string textA(a.begin(), a.end());
  std::string textB(b.begin(), b.end());
  const auto wrappedOf = [](const std::string& t) {
    const std::size_t at = t.find("\"wrapped\":\"") + 11;
    return std::pair{at, t.find('"', at) - at};
  };
  const auto [atA, lenA] = wrappedOf(textA);
  const auto [atB, lenB] = wrappedOf(textB);
  ASSERT_EQ(lenA, lenB);
  textA.replace(atA, lenA, textB.substr(atB, lenB));
  EXPECT_FALSE(open(Bytes(textA.begin(), textA.end()), s.unlock()).ok());
}

TEST(NativeFileTamper, MalformedFilesAreRefusedWithoutAKeyBeingTried) {
  const Sample s;
  for (const std::string& text : {std::string{}, std::string("ASTRACAD"), std::string("PK\x03\x04 not ours"),
                                  std::string(4096, '\0'), std::string("ASTRACAD\0\x01\x00\xff\xff\xff\xff", 15)}) {
    const auto r = open(Bytes(text.begin(), text.end()), s.unlock());
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::InvalidInput);
    EXPECT_FALSE(inspect(Bytes(text.begin(), text.end())).ok());
  }
  // A future container version is refused as "newer", not as damage.
  Bytes future = s.file();
  future[9] = 2;
  EXPECT_EQ(open(future, s.unlock()).error().code, ErrorCode::Unsupported);
}

// The parser that runs after decryption is strict too (a valid key does not
// make a file trustworthy).
TEST(NativeFileTamper, ArchiveParserRejectsInconsistentPayloads) {
  crypto::Hash hash{};
  const std::vector<Entry> entries{{"document.json", Bytes{'{', '}'}}, {"extra/data.bin", Bytes(1000, 7)}};
  const Bytes good = format::detail::packArchive(entries, 2, hash);
  ASSERT_TRUE(format::detail::unpackArchive(good, hash, 2).ok());
  EXPECT_EQ(format::detail::unpackArchive(good, hash, 2).value().size(), 2U);
  EXPECT_FALSE(format::detail::unpackArchive(good, hash, 3).ok()) << "schema disagrees with the header";
  crypto::Hash otherHash = hash;
  otherHash[0] ^= 1U;
  EXPECT_FALSE(format::detail::unpackArchive(good, otherHash, 2).ok());
  for (std::size_t n = 0; n < good.size(); ++n) {
    ASSERT_FALSE(format::detail::unpackArchive(ByteView(good).first(n), hash, 2).ok()) << n;
  }
  for (std::size_t i = 0; i < good.size(); ++i) {
    Bytes bad = good;
    bad[i] ^= 0x01U;
    // Must never crash or over-allocate; almost every flip is refused, and
    // one that is accepted must not change what was read.
    const auto r = format::detail::unpackArchive(bad, hash, 2);
    if (r.ok()) {
      ASSERT_EQ(r.value().size(), 2U);
      ASSERT_EQ(r.value()[1].data, entries[1].data) << i;
    }
  }
  Bytes trailing = good;
  trailing.push_back(0);
  EXPECT_FALSE(format::detail::unpackArchive(trailing, hash, 2).ok());
}

TEST(NativeFile, RequiredEntriesMustBePresent) {
  const Sample s;
  const Bytes file = writeContainer({Entry{"document.json", Bytes{'{', '}'}}}, kSchemaVersion, s.protect()).value();
  EXPECT_EQ(open(file, s.unlock()).error().code, ErrorCode::Tampered);
}

// --- Loading untrusted document content -------------------------------------------
TEST(NativeFile, DocumentContentIsValidatedOnLoad) {
  const auto& registry = *doc::TypeRegistry::builtin();
  const std::vector<std::string> bad{
      "",
      "[]",
      R"({"schema_version":2,"next_id":"1"})",
      R"({"schema_version":3,"next_id":"1","objects":[]})",
      R"({"schema_version":2,"next_id":1,"objects":[]})",
      R"({"schema_version":2,"next_id":"2","objects":[{"id":"1","type":"Part.Box","name":"a","suppressed":false}]})",
      R"({"schema_version":2,"next_id":"2","objects":[{"id":"1","type":"Part.Box","name":"","suppressed":false,"props":{}}]})",
      R"({"schema_version":2,"next_id":"2","objects":[{"id":"0","type":"Part.Box","name":"a","suppressed":false,"props":{}}]})",
      R"({"schema_version":2,"next_id":"2","objects":[{"id":"1","type":"Part.Box","name":"a","suppressed":false,"props":{"nope":{"type":"Bool","value":true}}}]})",
      R"({"schema_version":2,"next_id":"2","objects":[{"id":"1","type":"Part.Box","name":"a","suppressed":false,"props":{"length":{"type":"Float","value":1}}}]})",
      R"({"schema_version":2,"next_id":"3","objects":[{"id":"1","type":"Part.Box","name":"a","suppressed":false,"props":{}},{"id":"1","type":"Part.Box","name":"b","suppressed":false,"props":{}}]})",
  };
  for (const std::string& text : bad) EXPECT_FALSE(doc::modelFromJson(text, registry).ok()) << text;
  const auto unknown = doc::modelFromJson(
      R"({"schema_version":2,"next_id":"2","objects":[{"id":"1","type":"Plugin.Gear","name":"a","suppressed":false,"props":{}}]})", registry);
  EXPECT_EQ(unknown.error().code, ErrorCode::Unsupported);

  // Rules that span objects are enforced when the model enters a document.
  const auto load = [&](const std::string& text) {
    auto model = doc::modelFromJson(text, registry);
    EXPECT_TRUE(model.ok()) << text;
    doc::Document d{doc::TypeRegistry::builtin()};
    return d.restore(std::move(model).value());
  };
  const std::string group = R"({"id":"%ID%","type":"Core.Group","name":"g","suppressed":false,"props":{"members":{"type":"ObjectRefList","value":["%REF%"]}}})";
  const auto object = [&](const char* id, const char* ref) {
    std::string o = group;
    o.replace(o.find("%ID%"), 4, id);
    o.replace(o.find("%REF%"), 5, ref);
    return o;
  };
  EXPECT_FALSE(load(R"({"schema_version":2,"next_id":"3","objects":[)" + object("1", "9") + "]}").ok()) << "dangling reference";
  EXPECT_FALSE(load(R"({"schema_version":2,"next_id":"3","objects":[)" + object("1", "2") + "," + object("2", "1") + "]}").ok()) << "cycle";
  EXPECT_FALSE(load(R"({"schema_version":2,"next_id":"2","objects":[)" + object("1", "2") + "," + object("2", "2") + "]}").ok()) << "self reference and stale next_id";
  EXPECT_FALSE(load(R"({"schema_version":2,"next_id":"1","objects":[{"id":"1","type":"Part.Box","name":"a","suppressed":false,"props":{}}]})").ok()) << "next_id not above the highest id";
  EXPECT_TRUE(load(R"({"schema_version":2,"next_id":"7","objects":[{"id":"1","type":"Part.Box","name":"a","suppressed":false,"props":{}}]})").ok()) << "missing properties take their defaults";

  // A document that is in use cannot be overwritten by a load.
  Sample s;
  EXPECT_FALSE(s.document.restore(doc::Model{}).ok());
}

// --- Schema migration ---------------------------------------------------------------
// What a schema 1 writer produced: "label" instead of "name", no "suppressed".
const std::string kSchema1Document =
    R"({"next_id":"4","objects":[)"
    R"({"id":"1","label":"Altes Gehäuse","props":{"height":{"type":"Quantity","value":{"dimension":"Length","expression":"","unit":"mm","value":30.0}},"length":{"type":"Quantity","value":{"dimension":"Length","expression":"","unit":"mm","value":10.0}},"width":{"type":"Quantity","value":{"dimension":"Length","expression":"","unit":"mm","value":20.0}}},"type":"Part.Box"},)"
    R"({"id":"3","label":"Gruppe","props":{"members":{"type":"ObjectRefList","value":["1"]}},"type":"Core.Group"})"
    R"(],"schema_version":1})";

Bytes schema1File(const Protect& p) {
  const auto b = [](std::string_view s) { return Bytes(s.begin(), s.end()); };
  return writeContainer({Entry{"document.json", b(kSchema1Document)}, Entry{"naming.json", b("{}")},
                         Entry{"requirements.json", b("{}")}, Entry{"security.json", b("{}")}}, 1, p).value();
}

void expectMigratedModel(const doc::Model& model) {
  ASSERT_EQ(model.order, (std::vector<ObjectId>{1, 3}));
  EXPECT_EQ(model.objects.at(1)->name, "Altes Gehäuse");
  EXPECT_FALSE(model.objects.at(1)->suppressed);
  EXPECT_EQ(std::get<doc::Quantity>(model.objects.at(1)->props.at("height")).value, 30.0);
  EXPECT_EQ(model.objects.at(1)->props.count("placement"), 1U) << "a property added since takes its default";
  EXPECT_EQ(model.nextId, 4U);
  doc::Document d{doc::TypeRegistry::builtin()};
  ASSERT_TRUE(d.restore(model).ok());
  d.recompute();
  const auto volume = geom::massProperties(d.snapshot()->state(1)->output->shape).value().volume;
  EXPECT_NEAR(volume, 6000.0, 6000.0 * tol::kGoldenRelative);
}

TEST(NativeFileMigration, ASchema1FileIsMigratedOnOpen) {
  const Sample s;
  const auto loaded = open(schema1File(s.protect()), s.unlock());
  ASSERT_TRUE(loaded.ok()) << loaded.error().detail;
  EXPECT_EQ(loaded.value().info.schemaVersion, 1);
  expectMigratedModel(loaded.value().model);
}

// The fixture is a file written once and kept forever: every future build must
// still open it. Regenerate only by setting ASTRA_WRITE_FIXTURES=1.
TEST(NativeFileMigration, TheCommittedSchema1FixtureStillOpens) {
  const std::filesystem::path path = std::filesystem::path(ASTRA_FIXTURE_DIR) / "format" / "schema1.astracad";
  if (std::getenv("ASTRA_WRITE_FIXTURES") != nullptr) {  // NOLINT(concurrency-mt-unsafe)
    Protect p;
    p.passphrase = kFixturePassphrase;
    p.kdf = KdfParams::interactive();
    p.documentId = "000102030405060708090a0b0c0d0e0f";
    const Bytes file = schema1File(p);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
  }
  Unlock u;
  u.passphrase = kFixturePassphrase;
  const auto loaded = openFile(path, u, *doc::TypeRegistry::builtin());
  ASSERT_TRUE(loaded.ok()) << loaded.error().detail << " (" << path << ")";
  EXPECT_EQ(loaded.value().info.schemaVersion, 1);
  EXPECT_EQ(loaded.value().info.documentId, "000102030405060708090a0b0c0d0e0f");
  expectMigratedModel(loaded.value().model);
}

TEST(NativeFileMigration, NewerSchemasAreRefusedBeforeAnyKeyIsTried) {
  const Sample s;
  const Bytes file = writeContainer({Entry{"document.json", Bytes{'{', '}'}}}, kSchemaVersion + 1, s.protect()).value();
  const auto withKey = open(file, s.unlock());
  const auto withoutKey = open(file, Unlock{});
  EXPECT_EQ(withKey.error().code, ErrorCode::Unsupported);
  EXPECT_EQ(withoutKey.error().code, ErrorCode::Unsupported) << "the user learns to update before being asked for a key";
  EXPECT_NE(withKey.error().userMessage.find("newer version"), std::string::npos);
}

TEST(NativeFileMigration, MigrationSteps) {
  const auto migrated = format::detail::migrateDocumentJson(kSchema1Document, 1);
  ASSERT_TRUE(migrated.ok());
  EXPECT_NE(migrated.value().find(R"("name":"Altes Gehäuse")"), std::string::npos);
  EXPECT_EQ(migrated.value().find("label"), std::string::npos);
  EXPECT_NE(migrated.value().find(R"("schema_version":2)"), std::string::npos);
  EXPECT_EQ(format::detail::migrateDocumentJson("{}", kSchemaVersion).value(), "{}") << "current schema: untouched";
  EXPECT_FALSE(format::detail::migrateDocumentJson("{}", 1).ok());
  EXPECT_FALSE(format::detail::migrateDocumentJson(R"({"objects":[{"name":"already new"}]})", 1).ok());
  EXPECT_FALSE(format::detail::migrateDocumentJson("{}", 0).ok());
  EXPECT_EQ(format::detail::migrateDocumentJson("{}", kSchemaVersion + 1).error().code, ErrorCode::Unsupported);
}

// --- Files on disk ------------------------------------------------------------------
TEST(NativeFileDisk, AtomicSaveKeepsTheLastVersionAsBackup) {
  const TempDir dir;
  const auto path = dir.path / "part.astracad";
  Sample s;
  ASSERT_TRUE(saveFile(path, s.document.snapshot()->model, s.protect()).ok());
  EXPECT_TRUE(fs::isPrivateFile(path));
  EXPECT_FALSE(std::filesystem::exists(fs::backupPathOf(path)));
  const doc::Model first = s.document.snapshot()->model;

  auto tx = s.document.begin();
  ASSERT_TRUE(tx.rename(1, "Zweite Fassung").ok());
  ASSERT_TRUE(s.document.commit(std::move(tx), "rename").ok());
  ASSERT_TRUE(saveFile(path, s.document.snapshot()->model, s.protect()).ok());

  const auto& registry = *doc::TypeRegistry::builtin();
  EXPECT_EQ(openFile(path, s.unlock(), registry).value().model.objects.at(1)->name, "Zweite Fassung");
  const auto backup = openFile(fs::backupPathOf(path), s.unlock(), registry);
  ASSERT_TRUE(backup.ok()) << "the backup is itself a complete encrypted file";
  EXPECT_TRUE(doc::sameModel(backup.value().model, first));

  // A save that cannot succeed leaves the existing file exactly as it was.
  const Bytes before = fs::readFile(path, kMaxFileBytes).value();
  EXPECT_FALSE(saveFile(path, s.document.snapshot()->model, Protect{}).ok());
  EXPECT_EQ(fs::readFile(path, kMaxFileBytes).value(), before);
  EXPECT_EQ(openFile(dir.path / "missing.astracad", s.unlock(), registry).error().code, ErrorCode::NotFound);
}

// --- Autosave -------------------------------------------------------------------------
TEST(Autosave, WritesCiphertextAndRecoversTheLastRevision) {
  const TempDir dir;
  Sample s;
  const auto store = AutosaveStore::open(dir.path / "recovery", *s.keys);
  ASSERT_TRUE(store.ok());
  const std::string id = "00112233445566778899aabbccddeeff";
  EXPECT_TRUE(store.value().pending().empty());

  ASSERT_TRUE(store.value().write(id, s.document.snapshot()->model, s.document.snapshot()->revision).ok());
  auto tx = s.document.begin();
  ASSERT_TRUE(tx.rename(1, "Nicht gespeicherte Arbeit").ok());
  ASSERT_TRUE(s.document.commit(std::move(tx), "rename").ok());
  ASSERT_TRUE(store.value().write(id, s.document.snapshot()->model, s.document.snapshot()->revision).ok());

  // The "crash": nothing but the directory survives. A new store finds it.
  const auto after = AutosaveStore::open(dir.path / "recovery", *s.keys);
  const auto pending = after.value().pending();
  ASSERT_EQ(pending.size(), 1U);
  EXPECT_EQ(pending[0].documentId, id);
  const Bytes raw = fs::readFile(pending[0].path, kMaxFileBytes).value();
  const std::string text(raw.begin(), raw.end());
  for (const char* secret : {"Nicht gespeicherte Arbeit", "Part.Box", "document.json", "revision"}) {
    EXPECT_EQ(text.find(secret), std::string::npos) << "plaintext in the autosave: " << secret;
  }
  EXPECT_TRUE(fs::isPrivateFile(pending[0].path));

  const auto recovered = after.value().recover(pending[0].path, *doc::TypeRegistry::builtin());
  ASSERT_TRUE(recovered.ok()) << recovered.error().detail;
  EXPECT_EQ(recovered.value().revision, s.document.snapshot()->revision);
  EXPECT_EQ(recovered.value().documentId, id);
  EXPECT_TRUE(doc::sameModel(recovered.value().model, s.document.snapshot()->model));

  ASSERT_TRUE(after.value().discard(id).ok());
  EXPECT_TRUE(after.value().pending().empty());
  EXPECT_TRUE(after.value().discard(id).ok()) << "discarding twice is harmless";
}

TEST(Autosave, NegativeCases) {
  const TempDir dir;
  const Sample s;
  const auto store = AutosaveStore::open(dir.path / "recovery", *s.keys).value();
  const std::string id = "00112233445566778899aabbccddeeff";
  EXPECT_FALSE(store.write("../../etc/passwd", s.document.snapshot()->model, 1).ok());
  EXPECT_FALSE(store.write("short", s.document.snapshot()->model, 1).ok());
  EXPECT_FALSE(store.discard("../x").ok());
  ASSERT_TRUE(store.write(id, s.document.snapshot()->model, 7).ok());

  // Another installation's key cannot read it.
  const auto otherKeys = crypto::MemoryKeyService::random();
  const auto foreign = AutosaveStore::open(dir.path / "recovery", *otherKeys).value();
  ASSERT_EQ(foreign.pending().size(), 1U);
  EXPECT_EQ(foreign.recover(foreign.pending()[0].path, *doc::TypeRegistry::builtin()).error().code, ErrorCode::Denied);

  // Junk and misnamed files in the directory are ignored, not deleted.
  const Bytes junk{1, 2, 3};
  ASSERT_TRUE(fs::writeNewPrivateFile(dir.path / "recovery" / "junk.autosave", junk).ok());
  const Bytes real = fs::readFile(store.pending()[0].path, kMaxFileBytes).value();
  ASSERT_TRUE(fs::writeNewPrivateFile(dir.path / "recovery" / "ffffffffffffffffffffffffffffffff.autosave", real).ok());
  EXPECT_EQ(store.pending().size(), 1U);
  EXPECT_TRUE(std::filesystem::exists(dir.path / "recovery" / "junk.autosave"));

  // A damaged autosave is reported, never half-loaded.
  Bytes damaged = real;
  damaged[damaged.size() / 2] ^= 1U;
  std::filesystem::remove(store.pending()[0].path);
  ASSERT_TRUE(fs::writeNewPrivateFile(dir.path / "recovery" / (id + ".autosave"), damaged).ok());
  EXPECT_FALSE(store.recover(dir.path / "recovery" / (id + ".autosave"), *doc::TypeRegistry::builtin()).ok());
#if !defined(_WIN32)
  EXPECT_EQ(std::filesystem::status(dir.path / "recovery").permissions() & std::filesystem::perms::others_all,
            std::filesystem::perms::none);
#endif
}

}  // namespace
