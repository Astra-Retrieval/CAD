#!/usr/bin/env bash
# Stage: end-to-end. Browser tests against the packaged core in server mode
# over TLS, then (Linux) the packaged desktop app through tauri-driver and the
# no-network gate. Requires the package stage.
#   ASTRA_E2E_BROWSERS  comma-separated engines; defaults per platform below.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
cd "$root"

case "$(uname -s)" in
  Darwin) default_browsers="chromium,firefox,webkit" ;;  # WebKit stands in for Safari
  *)      default_browsers="chromium,firefox" ;;
esac
export ASTRA_E2E_BROWSERS="${ASTRA_E2E_BROWSERS:-$default_browsers}"

echo "== browsers: $ASTRA_E2E_BROWSERS"
(cd tests/e2e && { [ -d node_modules ] || npm ci --no-audit --no-fund; } && NO_PROXY=127.0.0.1,localhost npx playwright test --trace off)

if [ "$(uname -s)" = "Linux" ]; then
  deb="$(ls desktop/src-tauri/target/release/bundle/deb/*.deb | head -n 1)"
  rm -rf build/desktop-root && dpkg-deb -x "$deb" build/desktop-root
  export ASTRA_DESKTOP_APP="$root/build/desktop-root/usr/bin/astracad-desktop"
  echo "== desktop app (packaged .deb contents) through tauri-driver"
  xvfb-run -a -s "-screen 0 1280x800x24" python3 -W ignore -m pytest tests/desktop -q -p no:cacheprovider
  echo "== no-network gate"
  bash tools/ci/no-network.sh
else
  echo "== desktop app automation on this platform: see docs/CI.md (not automated yet)"
fi
echo "e2e: PASS"
