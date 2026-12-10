#!/usr/bin/env bash
# Stage: tests. C++ unit and golden tests, UI unit tests, UI type check and
# lint, end-to-end and negative tests against the real core binary, and the
# security-tooling self-tests. Requires the build stage.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
source "$here/env.sh"
cd "$root"
preset="${ASTRA_PRESET:-dev}"
case "$(uname -s)" in
  Linux)  export LD_LIBRARY_PATH="$ASTRA_INSTALLED/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" ;;
  Darwin) export DYLD_LIBRARY_PATH="$ASTRA_INSTALLED/lib${DYLD_LIBRARY_PATH:+:$DYLD_LIBRARY_PATH}" ;;
  *)      export PATH="$ASTRA_INSTALLED/bin:$PATH" ;;
esac

echo "== C++ unit and golden tests ($preset)"
ctest --test-dir "build/$preset" --output-on-failure

echo "== UI: type check, lint, unit tests"
(cd ui && npm run typecheck && npm run lint && npm test)

echo "== end-to-end and negative tests against the core binary"
ASTRA_CORE="${ASTRA_CORE:-$root/build/$preset/core/astracad-core}" NO_PROXY=127.0.0.1,localhost \
  python3 -W ignore -m pytest tests/py tests/security -q -p no:cacheprovider
echo "test: PASS"
