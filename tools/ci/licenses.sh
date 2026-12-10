#!/usr/bin/env bash
# Stage: licences and supply chain. Fails if any dependency in any ecosystem
# is off the allowlist, then writes the bill of materials and notice file.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
source "$here/env.sh"
cd "$root"
for dir in ui desktop tests/e2e; do
  [ -d "$dir/node_modules" ] || (cd "$dir" && npm ci --no-audit --no-fund)
  node tools/license-check/npm-licenses.mjs --dir "$dir"
done
python3 tools/license-check/deps.py check
mkdir -p build/dist
python3 tools/license-check/deps.py sbom build/dist/astra-cad.cdx.json
python3 tools/license-check/deps.py notices build/dist/licenses.txt
echo "licenses: PASS"
