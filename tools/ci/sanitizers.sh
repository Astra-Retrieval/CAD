#!/usr/bin/env bash
# Builds and runs the C++ suites under AddressSanitizer + UndefinedBehavior
# Sanitizer and under ThreadSanitizer, then runs the end-to-end and negative
# tests against the ASan-instrumented core binary.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
source "$here/env.sh"
cd "$root"
export LD_LIBRARY_PATH="$ASTRA_INSTALLED/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export ASAN_OPTIONS="detect_leaks=1:strict_string_checks=1:detect_stack_use_after_return=1:abort_on_error=1"
export UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1"
export TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1"

for preset in asan tsan; do
  echo "== $preset: configure, build, and unit tests"
  cmake --preset "$preset" >/dev/null
  cmake --build "build/$preset"
  ctest --test-dir "build/$preset" --output-on-failure
done

echo "== asan: end-to-end and negative tests against the instrumented core"
ASTRA_CORE="$root/build/asan/core/astracad-core" NO_PROXY=127.0.0.1,localhost \
  python3 -W ignore -m pytest tests/py -q -p no:cacheprovider
echo "== tsan: end-to-end and negative tests against the instrumented core"
ASTRA_CORE="$root/build/tsan/core/astracad-core" NO_PROXY=127.0.0.1,localhost \
  python3 -W ignore -m pytest tests/py -q -p no:cacheprovider
echo "sanitizers: PASS"
