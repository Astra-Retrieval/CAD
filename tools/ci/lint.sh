#!/usr/bin/env bash
# Fast structural gates. Each one protects an architecture or licensing rule
# that a compiler will not enforce.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$root"
fail=0
bad() { echo "LINT FAIL: $*" >&2; fail=1; }

echo "== OCCT headers stay inside the kernel adapter (core/geom/occt)"
# OCCT headers are CamelCase_With.hxx, or Standard*/gp_* and friends.
if grep -rnE '^\s*#\s*include\s*[<"][A-Za-z0-9_]+\.hxx[>"]' core tests \
     --include='*.h' --include='*.cpp' --include='*.hpp' | grep -v '^core/geom/occt/'; then
  bad "an OCCT header is included outside core/geom/occt"
fi
# Code only: lines that are comments may mention OCCT names.
if grep -rnE '\b(TopoDS_|BRep[A-Z]|gp_[A-Z]|Standard_[A-Z]|Handle\()' core tests \
     --include='*.h' --include='*.cpp' | grep -v '^core/geom/occt/' | grep -vE '^[^:]+:[0-9]+:\s*(//|\*)'; then
  bad "an OCCT type is named outside core/geom/occt"
fi

echo "== only the core links OCCT, and it links it privately"
if grep -nE 'TK[A-Za-z]+' core/CMakeLists.txt | grep -v 'astra_geom' | grep -vE '^\S*\s*#' | grep -E 'target_link_libraries'; then
  bad "a target other than astra_geom links OCCT"
fi
grep -qE 'target_link_libraries\(astra_geom PUBLIC astra_base PRIVATE' core/CMakeLists.txt \
  || bad "astra_geom must link OCCT PRIVATE"

echo "== no OCCT, and no core source, in the browser bundle inputs"
if grep -rnE 'opencascade|occt' ui/package.json ui/src --include='*.ts' --include='*.tsx' --include='package.json' -i \
     | grep -v 'OCCT \${' | grep -viE "kernel|'OCCT'|· OCCT"; then
  bad "the UI references OCCT code"
fi

echo "== deferred paid or networked features stay off"
for option in ASTRA_ENABLE_REMOTE_REVIEW ASTRA_ENABLE_UPDATER; do
  grep -qE "option\($option .* OFF\)" CMakeLists.txt || bad "$option must default to OFF"
done
grep -q '"createUpdaterArtifacts": false' desktop/src-tauri/tauri.conf.json || bad "updater artifacts must be off"
if grep -nE 'tauri-plugin-|"updater"' desktop/src-tauri/Cargo.toml; then bad "no Tauri plugins are allowed in M0"; fi
python3 - <<'PY' || fail=1
import json, sys
cap = json.load(open("desktop/src-tauri/capabilities/default.json"))
if cap.get("permissions"):
    print("LINT FAIL: the desktop capability set must be empty", file=sys.stderr); sys.exit(1)
conf = json.load(open("desktop/src-tauri/tauri.conf.json"))
csp = conf["app"]["security"]["csp"]
for bad in ("'unsafe-inline'", "'unsafe-eval'", "http://", "https://", "*"):
    allowed = {"http://": ["http://ipc.localhost"], "*": ["ws://127.0.0.1:*"]}.get(bad, [])
    rest = csp
    for a in allowed:
        rest = rest.replace(a, "")
    if bad in rest:
        print(f"LINT FAIL: desktop CSP contains {bad}", file=sys.stderr); sys.exit(1)
PY

echo "== no third-party network locations in shipped sources"
if grep -rnE "https?://[A-Za-z0-9]" ui/src ui/index.html core --include='*.ts' --include='*.tsx' --include='*.html' \
     --include='*.css' --include='*.h' --include='*.cpp' \
     | grep -vE 'http://(ipc|tauri)\.localhost|https://tauri\.localhost|127\.0\.0\.1|//\s|\* ' ; then
  bad "a remote URL appears in shipped sources"
fi

echo "== the sanitizer manifest matches the main manifest"
python3 - <<'PY' || fail=1
import json, sys
main = json.load(open("vcpkg.json")); san = json.load(open("third_party/vcpkg/sanitizer/vcpkg.json"))
ok = main["builtin-baseline"] == san["builtin-baseline"]
want = {o["name"]: o for o in main["overrides"]}
for o in san["overrides"]:
    ok = ok and want.get(o["name"]) == o
# Both manifests must use the built-in registry of the pinned vcpkg checkout:
# a git registry would contact the network on every build.
for path in ("vcpkg-configuration.json", "third_party/vcpkg/sanitizer/vcpkg-configuration.json"):
    ok = ok and "default-registry" not in json.load(open(path)) and "registries" not in json.load(open(path))
env = open("tools/ci/env.sh").read()
ok = ok and f'ASTRA_VCPKG_COMMIT="{main["builtin-baseline"]}"' in env
if not ok:
    print("LINT FAIL: vcpkg baselines or versions have drifted between manifests", file=sys.stderr); sys.exit(1)
PY

echo "== every dependency version is pinned exactly"
python3 - <<'PY' || fail=1
import json, re, sys
bad = []
for path in ("ui/package.json", "desktop/package.json", "tests/e2e/package.json"):
    data = json.load(open(path))
    for section in ("dependencies", "devDependencies"):
        for name, version in data.get(section, {}).items():
            if not re.fullmatch(r"\d+\.\d+\.\d+(-[\w.]+)?", version):
                bad.append(f"{path}: {name}@{version}")
for line in open("tests/py/requirements.txt"):
    line = line.strip()
    if line and not line.startswith("#") and "==" not in line:
        bad.append(f"tests/py/requirements.txt: {line}")
main = json.load(open("vcpkg.json"))
pinned = {o["name"] for o in main["overrides"]}
for dep in main["dependencies"]:
    name = dep if isinstance(dep, str) else dep["name"]
    if name not in pinned:
        bad.append(f"vcpkg.json: {name} has no version override")
for b in bad:
    print(f"LINT FAIL: unpinned dependency {b}", file=sys.stderr)
sys.exit(1 if bad else 0)
PY

echo "== protocol definitions"
buf="$root/ui/node_modules/.bin/buf"
[ -x "$buf" ] || { echo "lint: run npm ci in ui/ first (buf is pinned there)" >&2; exit 2; }
"$buf" lint

[ "$fail" = 0 ] && echo "lint: PASS" || { echo "lint: FAIL" >&2; exit 1; }
