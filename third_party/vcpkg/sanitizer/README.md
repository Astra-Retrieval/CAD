# Sanitizer-instrumented dependencies

Protobuf and Abseil change their inline code, and under ThreadSanitizer their
class layout, when a sanitizer is active. Sanitized code that links against the
ordinary builds of those libraries is an ABI mismatch and crashes inside
protobuf (this was observed, not assumed). The `asan`, `tsan`, and `fuzz` CMake
presets therefore take protobuf and Abseil from a second vcpkg tree built with
the matching sanitizer, and everything else (OCCT, Boost, OpenSSL, libsodium,
zstd, GoogleTest) from the ordinary tree.

- Manifest: `vcpkg.json` here. Same registry baseline and the same protobuf
  version as the root manifest; `tools/ci/lint.sh` fails if they drift.
- Triplets: `../triplets/*-astra-asan.cmake` and `*-astra-tsan.cmake`.
- Install: `tools/ci/bootstrap.sh --sanitizers`, into
  `$ASTRA_DEPS/installed-san/<asan or tsan>/<triplet>` (one install root each,
  because a vcpkg manifest install prunes other triplets from its root).

These libraries are never shipped. Release builds use the ordinary tree only.
