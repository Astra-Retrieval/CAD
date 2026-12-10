# Sourced by every CI script. Defines where dependencies live and routes every
# vcpkg download through the hash-verified vendored mirror.
ASTRA_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
export ASTRA_ROOT
export ASTRA_DEPS="${ASTRA_DEPS:-$HOME/astra-deps}"
export VCPKG_ROOT="${VCPKG_ROOT:-$ASTRA_DEPS/vcpkg}"
export VCPKG_DISABLE_METRICS=1
export VCPKG_DOWNLOADS="$ASTRA_DEPS/downloads"
export VCPKG_DEFAULT_BINARY_CACHE="$ASTRA_DEPS/bincache"
export ASTRA_MIRROR="${ASTRA_MIRROR:-$ASTRA_DEPS/mirror}"
export X_VCPKG_ASSET_SOURCES="clear;x-script,python3 $ASTRA_ROOT/tools/mirror/vcpkg_asset.py {url} {sha512} {dst};x-block-origin"
# Pinned vcpkg revision; must equal builtin-baseline in vcpkg.json.
export ASTRA_VCPKG_COMMIT="d8503b31b695e197a6ed7e0a3005f8f8dfa433b5"

case "$(uname -s)-$(uname -m)" in
  Linux-x86_64)  ASTRA_TRIPLET=x64-linux-astra ;;
  Linux-aarch64) ASTRA_TRIPLET=arm64-linux-astra ;;
  Darwin-arm64)  ASTRA_TRIPLET=arm64-osx-astra ;;
  MINGW*|MSYS*)  ASTRA_TRIPLET=x64-windows-astra ;;
  *) echo "unsupported platform $(uname -s)-$(uname -m)" >&2; return 1 ;;
esac
export ASTRA_TRIPLET
export VCPKG_DEFAULT_TRIPLET="$ASTRA_TRIPLET" VCPKG_DEFAULT_HOST_TRIPLET="$ASTRA_TRIPLET"
export VCPKG_TARGET_TRIPLET="$ASTRA_TRIPLET"
export ASTRA_INSTALLED="$ASTRA_DEPS/installed/$ASTRA_TRIPLET"
