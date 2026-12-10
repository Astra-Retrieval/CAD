// Result<T>: the core's error-handling vocabulary (ARCHITECTURE.md 1.4).
#pragma once
#include <cassert>
#include <string>
#include <utility>
#include <variant>

namespace astra {

enum class ErrorCode {
  InvalidInput,
  OperationFailed,
  InvalidResult,
  Cancelled,
  Unsupported,
  ResourceLimit,
  Unauthenticated,
  Denied,
  NotFound,
  Io,
};

struct Error {
  ErrorCode code;
  std::string userMessage;  // safe to show to the user
  std::string detail;       // for logs; never contains secrets or model data
};

template <class T>
class [[nodiscard]] Result {
 public:
  Result(T value) : v_(std::move(value)) {}  // NOLINT(google-explicit-constructor)
  Result(Error error) : v_(std::move(error)) {}  // NOLINT(google-explicit-constructor)
  bool ok() const { return std::holds_alternative<T>(v_); }
  explicit operator bool() const { return ok(); }
  T& value() & { assert(ok()); return std::get<T>(v_); }
  const T& value() const& { assert(ok()); return std::get<T>(v_); }
  T&& value() && { assert(ok()); return std::get<T>(std::move(v_)); }
  const Error& error() const { assert(!ok()); return std::get<Error>(v_); }

 private:
  std::variant<T, Error> v_;
};

template <>
class [[nodiscard]] Result<void> {
 public:
  Result() = default;
  Result(Error error) : e_(std::move(error)), ok_(false) {}  // NOLINT(google-explicit-constructor)
  bool ok() const { return ok_; }
  explicit operator bool() const { return ok_; }
  const Error& error() const { assert(!ok_); return e_; }

 private:
  Error e_{};
  bool ok_ = true;
};

}  // namespace astra
