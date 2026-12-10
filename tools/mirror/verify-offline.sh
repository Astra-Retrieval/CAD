#!/usr/bin/env bash
# Proves the vendored mirror is sufficient: inside a network namespace that has
# no interfaces except loopback, every dependency of every ecosystem must
# resolve from the mirror with its pinned hash.
#   1. vcpkg: all source archives for the full manifest, from an empty
#      download directory, with the binary cache disabled.
#   2. npm:   npm ci --offline for ui, desktop, and tests/e2e.
#   3. Cargo: cargo fetch --locked --offline for the desktop shell.
# Linux only (uses unshare). Run tools/mirror/populate.sh first.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
source "$root/tools/ci/env.sh"

if [ "${1:-}" != "--inside" ]; then
  command -v unshare >/dev/null || { echo "verify-offline: unshare is required" >&2; exit 2; }
  exec unshare -n -- bash "$0" --inside
fi

# From here on there is no network: prove it before trusting the result.
if python3 - <<'PY'
import socket, sys
s = socket.socket(); s.settimeout(2)
try:
    s.connect(("192.0.2.1", 443)); sys.exit(0)
except OSError as e:
    sys.exit(1 if e.errno in (101, 113) or "unreachable" in str(e).lower() else 0)
PY
then echo "verify-offline: the namespace still has a route; refusing to continue" >&2; exit 2; fi
unset HTTP_PROXY HTTPS_PROXY http_proxy https_proxy ALL_PROXY all_proxy
export ASTRA_MIRROR_OFFLINE=1
work="$(mktemp -d)"
trap '[ -n "${ASTRA_KEEP_WORK:-}" ] || rm -rf "$work"' EXIT; echo "work dir: $work"

echo "== 1/3 vcpkg source archives from the mirror only"
export VCPKG_DOWNLOADS="$work/downloads"; mkdir -p "$VCPKG_DOWNLOADS"
# With --only-downloads vcpkg does not install dependencies, so ports that
# configure against them report CMake errors after their download succeeded.
# Those are expected and ignored; what must never appear is a failed or
# blocked download.
"$VCPKG_ROOT/vcpkg" install --only-downloads --binarysource=clear \
  --triplet "$ASTRA_TRIPLET" --host-triplet "$ASTRA_TRIPLET" \
  --x-manifest-root="$root" --x-install-root="$work/installed" --x-buildtrees-root="$work/buildtrees" \
  --x-packages-root="$work/packages" > "$work/vcpkg.log" 2>&1 || true
missing='mirror: offline and missing|asset cache script returned nonzero|x-block-origin blocks|[Ff]ailed to download|Could not resolve host|unable to access'
if grep -qE "$missing" "$work/vcpkg.log"; then
  grep -E "$missing" "$work/vcpkg.log" | sort -u >&2
  echo "verify-offline: vcpkg needed the network" >&2; exit 1
fi
grep -q "Downloading\|asset cache" "$work/vcpkg.log" || { echo "verify-offline: vcpkg did not exercise the mirror" >&2; exit 1; }
# Completeness: every archive a real build downloaded (some, such as patchelf
# and licence texts, are only requested while building) must be in the mirror
# under its SHA-512.
python3 - "$ASTRA_DEPS/downloads" "$ASTRA_MIRROR/assets" <<'PY'
import hashlib, os, sys
downloads, assets = sys.argv[1:3]
missing = []
names = [n for n in sorted(os.listdir(downloads))
         if os.path.isfile(os.path.join(downloads, n)) and not n.endswith(".part")]
for name in names:
    digest = hashlib.sha512(open(os.path.join(downloads, name), "rb").read()).hexdigest()
    if not os.path.isfile(os.path.join(assets, digest)):
        missing.append(name)
print(f"   {len(names) - len(missing)} of {len(names)} downloaded archives are in the mirror")
for name in missing:
    print(f"verify-offline: not mirrored: {name}", file=sys.stderr)
sys.exit(1 if missing else 0)
PY
echo "   $(find "$VCPKG_DOWNLOADS" -maxdepth 1 -type f | wc -l) archives served from the mirror"

echo "== 2/3 npm ci --offline"
for dir in ui desktop tests/e2e; do
  mkdir -p "$work/npm/$dir"
  cp "$root/$dir/package.json" "$root/$dir/package-lock.json" "$work/npm/$dir/"
  (cd "$work/npm/$dir" && npm ci --offline --ignore-scripts --no-audit --no-fund --cache "$ASTRA_MIRROR/npm" >/dev/null)
  echo "   $dir: $(ls "$work/npm/$dir/node_modules" | wc -l) top-level packages"
done

echo "== 3/3 cargo fetch --offline"
CARGO_HOME="$ASTRA_MIRROR/cargo-home" cargo fetch --locked --offline \
  --manifest-path "$root/desktop/src-tauri/Cargo.toml"
echo "verify-offline: PASS"
