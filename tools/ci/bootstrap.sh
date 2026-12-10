#!/usr/bin/env bash
# Fetches the pinned vcpkg and builds every C++ dependency from the manifest.
# Set ASTRA_MIRROR_OFFLINE=1 to prove the vendored mirror is complete.
set -euo pipefail
source "$(dirname "$0")/env.sh"
mkdir -p "$ASTRA_DEPS" "$VCPKG_DOWNLOADS" "$VCPKG_DEFAULT_BINARY_CACHE" "$ASTRA_MIRROR"

if [ ! -d "$VCPKG_ROOT/.git" ]; then
  git clone https://github.com/microsoft/vcpkg "$VCPKG_ROOT"
fi
if [ "$(git -C "$VCPKG_ROOT" rev-parse HEAD)" != "$ASTRA_VCPKG_COMMIT" ]; then
  git -C "$VCPKG_ROOT" fetch origin "$ASTRA_VCPKG_COMMIT"
  git -C "$VCPKG_ROOT" checkout --detach "$ASTRA_VCPKG_COMMIT"
fi
[ -x "$VCPKG_ROOT/vcpkg" ] || "$VCPKG_ROOT/bootstrap-vcpkg.sh" -disableMetrics

cd "$ASTRA_ROOT"
"$VCPKG_ROOT/vcpkg" install --triplet "$ASTRA_TRIPLET" --host-triplet "$ASTRA_TRIPLET" \
  --x-install-root="$ASTRA_DEPS/installed"

# Optional: the sanitizer-instrumented protobuf and Abseil used by the asan,
# tsan, and fuzz presets (third_party/vcpkg/sanitizer/README.md).
if [ "${1:-}" = "--sanitizers" ]; then
  for kind in asan tsan; do
    "$VCPKG_ROOT/vcpkg" install --triplet "$ASTRA_TRIPLET-$kind" --host-triplet "$ASTRA_TRIPLET" \
      --x-manifest-root="$ASTRA_ROOT/third_party/vcpkg/sanitizer" \
      --x-install-root="$ASTRA_DEPS/installed-san/$kind"
  done
fi
