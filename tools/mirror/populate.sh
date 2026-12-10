#!/usr/bin/env bash
# Fills the vendored mirror ($ASTRA_MIRROR) with everything a build downloads,
# so later builds can run with no network at all:
#   assets/      vcpkg source archives, keyed by SHA-512 (filled by vcpkg_asset.py
#                during tools/ci/bootstrap.sh; this script only checks it exists)
#   npm/         npm content-addressed cache for ui, desktop, and tests/e2e
#   cargo-home/  Cargo registry cache for the desktop shell
# Needs network access once. Everything is verified against the lockfiles'
# hashes by the package managers themselves.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
source "$root/tools/ci/env.sh"
mkdir -p "$ASTRA_MIRROR/npm" "$ASTRA_MIRROR/cargo-home"

[ -d "$ASTRA_MIRROR/assets" ] || { echo "populate: run tools/ci/bootstrap.sh first (vcpkg assets missing)" >&2; exit 1; }

echo "== vcpkg: every source archive and build tool, through the mirror script"
# An empty download directory forces vcpkg to ask the mirror script for each
# archive, including the build tools it manages itself (CMake, Ninja,
# patchelf), so anything not mirrored yet is fetched, verified, and stored.
scratch="$(mktemp -d)"
VCPKG_DOWNLOADS="$scratch/downloads" "$VCPKG_ROOT/vcpkg" install --only-downloads --binarysource=clear \
  --triplet "$ASTRA_TRIPLET" --host-triplet "$ASTRA_TRIPLET" \
  --x-manifest-root="$root" --x-install-root="$scratch/installed" --x-buildtrees-root="$scratch/buildtrees" \
  --x-packages-root="$scratch/packages" > "$scratch/vcpkg.log" 2>&1 \
  || { tail -30 "$scratch/vcpkg.log" >&2; rm -rf "$scratch"; exit 1; }
rm -rf "$scratch"

for dir in ui desktop tests/e2e; do
  echo "== npm cache for $dir"
  tmp="$(mktemp -d)"
  cp "$root/$dir/package.json" "$root/$dir/package-lock.json" "$tmp/"
  # --force also caches the platform-specific optional packages of the other
  # operating systems, so one mirror serves all three runners.
  (cd "$tmp" && npm ci --ignore-scripts --no-audit --no-fund --cache "$ASTRA_MIRROR/npm" >/dev/null)
  rm -rf "$tmp"
done

echo "== cargo registry cache"
CARGO_HOME="$ASTRA_MIRROR/cargo-home" cargo fetch --locked --manifest-path "$root/desktop/src-tauri/Cargo.toml"
echo "populate: done ($(du -sh "$ASTRA_MIRROR" | cut -f1) in $ASTRA_MIRROR)"
