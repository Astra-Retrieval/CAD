// Fuzzes the property value decoders (JSON and protobuf). Whatever decodes
// must validate, re-encode, and decode again to the identical value.
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "astra/cad/v1/document.pb.h"
#include "doc/value.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  using namespace astra::doc;
  const std::string_view text(reinterpret_cast<const char*>(data), size);  // NOLINT
  if (const auto v = fromJson(text); v.ok()) {
    if (!validate(v.value()).ok()) std::abort();
    const auto again = fromJson(toJson(v.value()));
    if (!again.ok() || !identical(v.value(), again.value())) std::abort();
  }
  (void)canonicalJson(text);
  astra::cad::v1::PropertyValue message;
  if (message.ParseFromArray(data, static_cast<int>(size))) {
    if (const auto v = fromProto(message); v.ok()) {
      astra::cad::v1::PropertyValue out;
      toProto(v.value(), out);
      const auto again = fromProto(out);
      if (!again.ok() || !identical(v.value(), again.value())) std::abort();
    }
  }
  return 0;
}
