#include "base/secret.h"

#include <sodium.h>

#include <cstdlib>
#include <new>

namespace astra {

bool cryptoInit() { return sodium_init() >= 0; }

namespace detail {

void* secureAlloc(std::size_t n) {
  // A secret may be constructed before anything else has initialized the
  // library (for example as a member of a default-constructed Config).
  // sodium_init() is idempotent and thread-safe.
  if (sodium_init() < 0) throw std::bad_alloc();
  // sodium_malloc gives guard pages, mlock, and MADV_DONTDUMP where available.
  void* p = sodium_malloc(n);
  if (p == nullptr) throw std::bad_alloc();
  sodium_memzero(p, n);
  return p;
}

void secureFree(void* p) {
  if (p != nullptr) sodium_free(p);  // zeroizes before unmapping
}

bool constantTimeEqual(const std::uint8_t* a, const std::uint8_t* b, std::size_t n) {
  return sodium_memcmp(a, b, n) == 0;
}

void randomBytes(std::uint8_t* out, std::size_t n) { randombytes_buf(out, n); }

bool hexDecode(std::string_view hex, std::uint8_t* out, std::size_t n) {
  if (hex.size() != 2 * n) return false;
  std::size_t written = 0;
  const char* end = nullptr;
  if (sodium_hex2bin(out, n, hex.data(), hex.size(), nullptr, &written, &end) != 0) return false;
  return written == n && end == hex.data() + hex.size();
}

}  // namespace detail
}  // namespace astra
