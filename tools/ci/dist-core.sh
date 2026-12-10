#!/usr/bin/env bash
# Builds the release core and assembles build/dist-core:
#   astracad-core            the stripped executable
#   lib/libTK*.so.*          the OCCT shared libraries it loads (LGPL, replaceable)
# The desktop bundle and the server tarball both package this directory.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
# shellcheck source=tools/ci/env.sh
source "$here/env.sh"
cd "$root"

cmake --preset release
cmake --build build/release --target astracad-core

out="$root/build/dist-core"
rm -rf "$out"
mkdir -p "$out/lib"
bin="$root/build/release/core/astracad-core"
cp "$bin" "$out/astracad-core"

case "$(uname -s)" in
  Linux)
    # Copy exactly the OCCT libraries in the load closure, nothing else.
    LD_LIBRARY_PATH="$ASTRA_INSTALLED/lib" ldd "$bin" \
      | awk '/libTK/ {print $3}' | while read -r lib; do
        cp -L "$lib" "$out/lib/$(basename "$lib")"
      done
    strip --strip-all "$out/astracad-core"
    strip --strip-unneeded "$out"/lib/*.so*
    patchelf --set-rpath '$ORIGIN/lib' "$out/astracad-core"
    for lib in "$out"/lib/*.so*; do patchelf --set-rpath '$ORIGIN' "$lib"; done
    ;;
  Darwin)
    otool -L "$bin" | awk '/libTK/ {print $1}' | while read -r lib; do
      name="$(basename "$lib")"
      cp -L "$ASTRA_INSTALLED/lib/$name" "$out/lib/$name"
      install_name_tool -change "$lib" "@executable_path/lib/$name" "$out/astracad-core"
    done
    strip -x "$out/astracad-core"
    ;;
  *)
    echo "dist-core.sh: use tools/ci/dist-core.ps1 on Windows" >&2
    exit 1
    ;;
esac

# The licence texts travel with the binaries they cover.
mkdir -p "$out/licenses"
cp "$root/THIRD_PARTY_LICENSES.md" "$out/licenses/"
for port in opencascade protobuf boost-asio boost-beast openssl libsodium zstd abseil utf8-range; do
  src="$ASTRA_INSTALLED/share/$port/copyright"
  if [ -f "$src" ]; then cp "$src" "$out/licenses/$port.txt"; fi
done

# Self-check: the packaged binary must start using only its own lib directory.
env -u LD_LIBRARY_PATH -u DYLD_LIBRARY_PATH "$out/astracad-core" version
