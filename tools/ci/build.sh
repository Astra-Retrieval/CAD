#!/usr/bin/env bash
# Stage: build. Configures and builds the core (dev preset, or the preset in
# ASTRA_PRESET), generates the Python protocol bindings for the tests, and
# builds the UI bundle. Fails on any warning.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
source "$here/env.sh"
cd "$root"
preset="${ASTRA_PRESET:-dev}"

cmake --preset "$preset"
cmake --build "build/$preset"

mkdir -p build/py_proto
"$ASTRA_INSTALLED/tools/protobuf/protoc" -I proto --python_out=build/py_proto proto/astra/cad/v1/*.proto

(cd ui && npm ci --no-audit --no-fund && npm run build)
echo "build: PASS"
