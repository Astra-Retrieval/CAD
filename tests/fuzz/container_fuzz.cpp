// Fuzzes the native file reader on raw bytes: header parsing, key slot
// parsing, and the refusal paths. Only a keystore key is offered, so that a
// crafted passphrase slot cannot make the harness spend its time in Argon2id.
// Invariant: an input is opened only if it authenticates, and then it must
// survive a save and reopen unchanged.
#include <cstdint>
#include <cstdlib>

#include "format/native_file.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  using namespace astra;
  static const crypto::MemoryKeyService keys{
      Secret<32>::fromHex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f").value()};
  const format::ByteView file(data, size);
  (void)format::inspect(file);
  format::Unlock unlock;
  unlock.keystore = &keys;
  const auto loaded = format::deserialize(file, unlock, *doc::TypeRegistry::builtin());
  if (loaded.ok()) {
    format::Protect protect;
    protect.keystore = &keys;
    const auto again = format::serialize(loaded.value().model, protect);
    if (!again.ok()) std::abort();
    const auto reopened = format::deserialize(again.value(), unlock, *doc::TypeRegistry::builtin());
    if (!reopened.ok() || !doc::sameModel(reopened.value().model, loaded.value().model)) std::abort();
  }
  return 0;
}
