#!/usr/bin/env bash
# Stage: package. Produces everything under build/dist:
#   desktop installers for the host platform (.deb and .AppImage on Linux,
#   .dmg on macOS, .msi on Windows), the self-hosted server tarball, the
#   bill of materials, the notice file, and SHA-256 checksums.
# Platform signing (Apple notarization, Windows Authenticode) is a deferred
# paid step and is never attempted here (COSTS.md). Our own release signature
# is added only when ASTRA_RELEASE_KEY points at an Ed25519 private key.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
source "$here/env.sh"
cd "$root"
version="$(python3 -c 'import json;print(json.load(open("desktop/src-tauri/tauri.conf.json"))["version"])')"
dist="$root/build/dist"
mkdir -p "$dist"

echo "== core distribution"
bash "$here/dist-core.sh"

echo "== UI bundle"
(cd ui && { [ -d node_modules ] || npm ci --no-audit --no-fund; } && npm run build)

echo "== licences, bill of materials, notices"
bash "$here/licenses.sh"
cp "$dist/licenses.txt" build/dist-core/licenses/THIRD_PARTY_NOTICES.txt

echo "== desktop installers"
case "$(uname -s)" in
  Linux)  bundles="deb,appimage" ;;
  Darwin) bundles="dmg" ;;
  *)      bundles="msi" ;;
esac
(cd desktop && { [ -d node_modules ] || npm ci --no-audit --no-fund; } && npx tauri build --bundles "$bundles")
find desktop/src-tauri/target/release/bundle -maxdepth 2 -type f \
  \( -name '*.deb' -o -name '*.AppImage' -o -name '*.dmg' -o -name '*.msi' \) -exec cp {} "$dist/" \;

echo "== server tarball"
stage="$root/build/server-stage/astracad-server-$version"
rm -rf "$root/build/server-stage"; mkdir -p "$stage"
cp -R build/dist-core/. "$stage/"
cp -R ui/dist "$stage/ui"
cp packaging/server/README.md packaging/server/Containerfile packaging/server/astracad-server.service "$stage/"
tar -C "$root/build/server-stage" --sort=name --owner=0 --group=0 --numeric-owner --mtime='2026-01-01' \
  -czf "$dist/astracad-server-$version-$(uname -s | tr '[:upper:]' '[:lower:]')-$(uname -m).tar.gz" \
  "astracad-server-$version"

echo "== release hygiene checks"
if [ "$(uname -s)" = "Linux" ]; then
  # Stripped, no debug info, and OCCT is dynamic while nothing else of ours is.
  file build/dist-core/astracad-core | grep -q 'stripped' || { echo "core is not stripped" >&2; exit 1; }
  if readelf -S build/dist-core/astracad-core | grep -q '\.debug_'; then echo "core has debug sections" >&2; exit 1; fi
  if readelf -d build/dist-core/astracad-core | grep NEEDED | grep -vE 'libTK|libstdc\+\+|libm\.|libgcc_s|libc\.|ld-linux|libpthread|libdl'; then
    echo "unexpected dynamic dependency in the core" >&2; exit 1
  fi
fi
if find ui/dist -name '*.map' | grep -q .; then echo "source maps in the UI bundle" >&2; exit 1; fi

echo "== checksums"
(cd "$dist" && find . -maxdepth 1 -type f ! -name SHA256SUMS ! -name '*.sig' -print0 | sort -z \
   | xargs -0 sha256sum > SHA256SUMS)
if [ -n "${ASTRA_RELEASE_KEY:-}" ]; then
  openssl pkeyutl -sign -inkey "$ASTRA_RELEASE_KEY" -rawin -in "$dist/SHA256SUMS" -out "$dist/SHA256SUMS.sig"
  echo "signed SHA256SUMS with the release key"
else
  echo "release signing skipped (ASTRA_RELEASE_KEY is not set)"
fi
ls -la "$dist"
echo "package: PASS"
