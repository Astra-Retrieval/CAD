#!/usr/bin/env python3
"""Dependency inventory for the C++ (vcpkg), Rust (Cargo), and npm trees.

  deps.py check              fail if any component's licence is off the allowlist
  deps.py sbom <out.json>    write a CycloneDX 1.5 bill of materials
  deps.py notices <out.txt>  write the third-party notice list shipped with builds

The allowlist is the one in THIRD_PARTY_LICENSES.md section 1. Everything is
read from lockfiles and installed metadata, so the result describes exactly
what was built. No network access is needed.
"""
import glob
import hashlib
import json
import os
import re
import subprocess
import sys
import uuid

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))

ALLOWED = {
    "MIT", "MIT-0", "ISC", "BSD-2-Clause", "BSD-3-Clause", "0BSD", "Apache-2.0", "BSL-1.0", "Zlib",
    "Unlicense", "CC0-1.0", "BlueOak-1.0.0", "Python-2.0", "Unicode-3.0", "Unicode-DFS-2016",
    "CC-BY-4.0",  # data and documentation only
    "MPL-2.0",    # unmodified use only
}
# LGPL is allowed only for components that are dynamically linked and replaceable.
LGPL_DYNAMIC_ONLY = {("vcpkg", "opencascade"): "LGPL-2.1-only"}
# Components whose metadata is missing or non-standard, reviewed by hand:
# (ecosystem, name) -> (elected licence, reason).
REVIEWED = {
    ("vcpkg", "vcpkg-make"): ("MIT", "vcpkg build helper scripts; part of vcpkg (MIT); never shipped"),
    ("cargo", "astracad-desktop"): ("LicenseRef-Proprietary", "our own crate"),
}
OURS = {"LicenseRef-Proprietary", "UNLICENSED"}


def spdx_allowed(expression: str, allowed=ALLOWED) -> bool:
    """Evaluates an SPDX expression: OR needs one allowed side, AND needs both.
    The legacy Cargo separator "/" means OR."""
    expression = re.sub(r"\s*/\s*", " OR ", expression)
    tokens = re.findall(r"\(|\)|[^\s()]+", expression)
    pos = 0

    def atom():
        nonlocal pos
        if pos >= len(tokens):
            raise ValueError("unexpected end")
        token = tokens[pos]
        pos += 1
        if token == "(":
            value = either()
            if pos >= len(tokens) or tokens[pos] != ")":
                raise ValueError("missing )")
            pos += 1
            return value
        if token in (")", "AND", "OR", "WITH"):
            raise ValueError(f"unexpected {token}")
        if pos < len(tokens) and tokens[pos] == "WITH":
            pos += 2  # an exception only ever relaxes the terms
        return token in allowed

    def both():
        nonlocal pos
        value = atom()
        while pos < len(tokens) and tokens[pos] == "AND":
            pos += 1
            value = atom() and value
        return value

    def either():
        nonlocal pos
        value = both()
        while pos < len(tokens) and tokens[pos] == "OR":
            pos += 1
            value = both() or value
        return value

    try:
        result = either()
    except ValueError:
        return False
    return result and pos == len(tokens)


def vcpkg_components():
    installed = os.environ.get("ASTRA_INSTALLED")
    if not installed or not os.path.isdir(installed):
        sys.exit("deps.py: ASTRA_INSTALLED is not set; source tools/ci/env.sh")
    out = []
    for path in sorted(glob.glob(os.path.join(installed, "share", "*", "vcpkg.spdx.json"))):
        document = json.load(open(path, encoding="utf-8"))
        port = next(p for p in document["packages"] if p.get("SPDXID") == "SPDXRef-port")
        name = os.path.basename(os.path.dirname(path))
        version = port.get("versionInfo", "").split("#")[0]
        out.append({"ecosystem": "vcpkg", "name": name, "version": version,
                    "license": port.get("licenseConcluded") or "", "purl": f"pkg:generic/{name}@{version}",
                    "hash": None})
    return out


def cargo_components():
    manifest = os.path.join(ROOT, "desktop", "src-tauri", "Cargo.toml")
    raw = subprocess.run(["cargo", "metadata", "--format-version", "1", "--locked", "--manifest-path", manifest],
                         capture_output=True, text=True)
    if raw.returncode != 0:
        sys.exit("deps.py: cargo metadata failed:\n" + raw.stderr)
    out = []
    for package in json.loads(raw.stdout)["packages"]:
        out.append({"ecosystem": "cargo", "name": package["name"], "version": package["version"],
                    "license": package.get("license") or "",
                    "purl": f"pkg:cargo/{package['name']}@{package['version']}", "hash": None})
    return out


def npm_components():
    out = []
    for directory in ("ui", "desktop", "tests/e2e"):
        lock = json.load(open(os.path.join(ROOT, directory, "package-lock.json"), encoding="utf-8"))
        for path, entry in lock["packages"].items():
            if not path:
                continue
            name = path.split("node_modules/")[-1]
            manifest = os.path.join(ROOT, directory, path, "package.json")
            licence = entry.get("license", "")
            if os.path.exists(manifest):
                licence = json.load(open(manifest, encoding="utf-8")).get("license", licence)
            elif entry.get("optional"):
                continue  # platform-specific binary for another operating system
            if isinstance(licence, dict):
                licence = licence.get("type", "")
            out.append({"ecosystem": "npm", "name": name, "version": entry.get("version", ""),
                        "license": licence or "", "purl": f"pkg:npm/{name.replace('@', '%40', 1)}@{entry.get('version', '')}",
                        "hash": entry.get("integrity"), "scope": directory,
                        "shipped": directory == "ui" and not entry.get("dev", False)})
    return out


def collect():
    return vcpkg_components() + cargo_components() + npm_components()


def verdict(component):
    key = (component["ecosystem"], component["name"])
    licence = component["license"].strip()
    if key in REVIEWED:
        return True, REVIEWED[key][0]
    if key in LGPL_DYNAMIC_ONLY and licence == LGPL_DYNAMIC_ONLY[key]:
        return True, licence
    if licence in OURS and component["name"].startswith("astracad"):
        return True, licence
    return (bool(licence) and spdx_allowed(licence)), licence or "(none declared)"


def cmd_check():
    components = collect()
    bad = []
    counts = {}
    for component in components:
        ok, licence = verdict(component)
        counts[component["ecosystem"]] = counts.get(component["ecosystem"], 0) + 1
        if not ok:
            bad.append(f"  {component['ecosystem']}: {component['name']}@{component['version']}: {licence}")
    summary = ", ".join(f"{count} {ecosystem}" for ecosystem, count in sorted(counts.items()))
    if bad:
        print(f"licence check: FAIL ({summary})\n" + "\n".join(bad), file=sys.stderr)
        return 1
    print(f"licence check: PASS ({summary}; all on the allowlist)")
    return 0


def cmd_sbom(path):
    components = collect()
    seen, items = set(), []
    for component in sorted(components, key=lambda c: (c["ecosystem"], c["name"], c["version"])):
        ref = component["purl"]
        if ref in seen:
            continue
        seen.add(ref)
        item = {"type": "library", "bom-ref": ref, "name": component["name"], "version": component["version"],
                "purl": ref, "properties": [{"name": "astra:ecosystem", "value": component["ecosystem"]}]}
        licence = verdict(component)[1]
        if licence and licence != "(none declared)":
            item["licenses"] = [{"expression": re.sub(r"\s*/\s*", " OR ", licence)}]
        if component.get("hash", None) and component["hash"].startswith("sha512-"):
            import base64
            item["hashes"] = [{"alg": "SHA-512", "content": base64.b64decode(component["hash"][7:]).hex()}]
        items.append(item)
    # A stable serial number: the same inputs give the same document.
    digest = hashlib.sha256(json.dumps(items, sort_keys=True).encode()).hexdigest()
    document = {
        "bomFormat": "CycloneDX", "specVersion": "1.5", "version": 1,
        "serialNumber": "urn:uuid:" + str(uuid.UUID(digest[:32])),
        "metadata": {"component": {"type": "application", "name": "astra-cad", "version": "0.1.0",
                                   "bom-ref": "astra-cad"}},
        "components": items,
    }
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(document, handle, indent=1, sort_keys=True)
        handle.write("\n")
    print(f"sbom: wrote {len(items)} components to {path}")
    return 0


def cmd_notices(path):
    lines = ["Astra CAD: third-party components", "", "This build includes or was built with the following components.",
             "Licence texts are in the licenses directory of the installation.", ""]
    seen = set()
    for component in sorted(collect(), key=lambda c: (c["ecosystem"], c["name"].lower(), c["version"])):
        row = f"{component['ecosystem']:6} {component['name']} {component['version']}  [{verdict(component)[1]}]"
        if row not in seen:
            seen.add(row)
            lines.append(row)
    with open(path, "w", encoding="utf-8") as handle:
        handle.write("\n".join(lines) + "\n")
    print(f"notices: wrote {len(seen)} entries to {path}")
    return 0


if __name__ == "__main__":
    command = sys.argv[1:2]
    if command == ["check"]:
        sys.exit(cmd_check())
    if command == ["sbom"] and len(sys.argv) == 3:
        sys.exit(cmd_sbom(sys.argv[2]))
    if command == ["notices"] and len(sys.argv) == 3:
        sys.exit(cmd_notices(sys.argv[2]))
    sys.exit(__doc__)
