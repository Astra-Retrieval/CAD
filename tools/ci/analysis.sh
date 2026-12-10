#!/usr/bin/env bash
# Static analysis of our own C++: clang-tidy (config in .clang-tidy) and
# cppcheck. Any finding fails the stage; suppressions must be inline, narrow,
# and carry a reason.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
source "$here/env.sh"
cd "$root"

cmake --preset dev >/dev/null
# Generated protobuf sources must exist before the analysers read our code.
cmake --build build/dev --target astra_proto >/dev/null

mapfile -t sources < <(find core -name '*.cpp' | sort)
echo "== clang-tidy on ${#sources[@]} files"
jobs="$(nproc 2>/dev/null || sysctl -n hw.ncpu)"
printf '%s\n' "${sources[@]}" | xargs -P "$jobs" -n 1 clang-tidy -p build/dev --quiet

echo "== cppcheck"
cppcheck --enable=warning,performance,portability --inline-suppr --error-exitcode=1 \
  --std=c++20 --language=c++ -I core --suppress=missingIncludeSystem --quiet \
  -j "$jobs" "${sources[@]}"
echo "analysis: PASS"
