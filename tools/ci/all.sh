#!/usr/bin/env bash
# Runs every CI stage in order, exactly as the workflow does. Stops at the
# first failure. Use this before pushing.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
for stage in lint build test analysis sanitizers fuzz licenses package e2e; do
  echo
  echo "################ stage: $stage ################"
  if [ "$(uname -s)" != "Linux" ] && { [ "$stage" = sanitizers ] || [ "$stage" = fuzz ] || [ "$stage" = analysis ]; }; then
    echo "(runs on the Linux runner only)"; continue
  fi
  bash "$here/$stage.sh"
done
echo
echo "all stages: PASS"
