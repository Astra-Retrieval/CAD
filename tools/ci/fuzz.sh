#!/usr/bin/env bash
# Builds the libFuzzer harnesses (ASan + UBSan) and runs each for a bounded
# time. Any crash, leak, timeout, or sanitizer report fails the stage and
# leaves the reproducer in build/fuzz/artifacts.
#   ASTRA_FUZZ_SECONDS  seconds per harness (default 60; nightly runs use more)
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
source "$here/env.sh"
cd "$root"
export LD_LIBRARY_PATH="$ASTRA_INSTALLED/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
seconds="${ASTRA_FUZZ_SECONDS:-60}"

cmake --preset fuzz >/dev/null
cmake --build build/fuzz --target session_fuzz mesh_decode_fuzz http_fuzz value_json_fuzz command_fuzz container_fuzz payload_fuzz

mkdir -p build/fuzz/artifacts
for harness in session_fuzz mesh_decode_fuzz http_fuzz value_json_fuzz command_fuzz container_fuzz payload_fuzz; do
  name="${harness%_fuzz}"
  work="build/fuzz/corpus/$name"
  mkdir -p "$work" "tests/fuzz/corpus/$name"
  echo "== $harness for ${seconds}s"
  "build/fuzz/tests/fuzz/$harness" "$work" "tests/fuzz/corpus/$name" \
    -max_total_time="$seconds" -max_len=4096 -timeout=10 -rss_limit_mb=2048 \
    -artifact_prefix="build/fuzz/artifacts/${name}-" -print_final_stats=1 2>&1 \
    | grep -E "^(stat::|SUMMARY|==[0-9]+==ERROR|Done )|ERROR: libFuzzer" || true
  if compgen -G "build/fuzz/artifacts/${name}-*" >/dev/null; then
    echo "fuzz: $harness found a failure; reproducer in build/fuzz/artifacts" >&2
    exit 1
  fi
done
echo "fuzz: PASS"
