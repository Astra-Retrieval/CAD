#!/usr/bin/env bash
# Copies build/dist to a directory on this machine, one folder per commit.
#   ASTRA_ARTIFACT_DIR  destination root (default ~/astra-artifacts)
#   ASTRA_ARTIFACT_KEEP how many builds to keep (default 10)
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
dest_root="${ASTRA_ARTIFACT_DIR:-$HOME/astra-artifacts}"
keep="${ASTRA_ARTIFACT_KEEP:-10}"
commit="$(git -C "$root" rev-parse --short=12 HEAD)"
dest="$dest_root/$(date -u +%Y%m%dT%H%M%SZ)-$commit"
mkdir -p "$dest"
cp -R "$root/build/dist/." "$dest/"
# Drop the oldest builds beyond the retention count.
ls -1d "$dest_root"/*/ 2>/dev/null | sort | head -n "-$keep" | while read -r old; do rm -rf "$old"; done
echo "archive: $dest"
