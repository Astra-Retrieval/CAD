// Secret<N>: fixed-size secret bytes held in locked, zeroized memory.
// Deliberately has no stream operator, no copy, and no string conversion, so a
// secret cannot be logged or printed by accident (SECURITY.md 5.4).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ostream>
#include <span>
#include <string_view>

namespace astra {

// Initializes libsodium. Returns false if the library cannot be used.
bool cryptoInit();

namespace detail {
void* secureAlloc(std::size_t n);
void secureFree(void* p);
bool constantTimeEqual(const std::uint8_t* a, const std::uint8_t* b, std::size_t n);
void randomBytes(std::uint8_t* out, std::size_t n);
bool hexDecode(std::string_view hex, std::uint8_t* out, std::size_t n);
}  // namespace detail

template <std::size_t N>
class Secret {
 public:
  Secret() : p_(static_cast<std::uint8_t*>(detail::secureAlloc(N))) {}
  ~Secret() { detail::secureFree(p_); }
  Secret(const Secret&) = delete;
  Secret& operator=(const Secret&) = delete;
  Secret(Secret&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
  Secret& operator=(Secret&& o) noexcept {
    if (this != &o) { detail::secureFree(p_); p_ = o.p_; o.p_ = nullptr; }
    return *this;
  }

  static Secret random() { Secret s; detail::randomBytes(s.p_, N); return s; }
  // Parses exactly 2*N hex characters. Rejects anything else.
  static std::optional<Secret> fromHex(std::string_view hex) {
    Secret s;
    if (!detail::hexDecode(hex, s.p_, N)) return std::nullopt;
    return s;
  }

  // Constant-time comparison against untrusted bytes.
  bool equals(std::span<const std::uint8_t> other) const {
    return other.size() == N && detail::constantTimeEqual(p_, other.data(), N);
  }
  // For passing to cryptographic functions only.
  std::span<const std::uint8_t, N> reveal() const { return std::span<const std::uint8_t, N>(p_, N); }
  // For cryptographic functions that write a key in place. Nothing else.
  std::span<std::uint8_t, N> writable() { return std::span<std::uint8_t, N>(p_, N); }
  static constexpr std::size_t size() { return N; }

 private:
  std::uint8_t* p_;
};

// Printing a secret is a compile error.
template <std::size_t N>
std::ostream& operator<<(std::ostream&, const Secret<N>&) = delete;

using SessionToken = Secret<32>;

}  // namespace astra
