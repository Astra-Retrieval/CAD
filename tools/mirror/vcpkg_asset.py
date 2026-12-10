#!/usr/bin/env python3
"""vcpkg asset source for the vendored mirror (used through x-script).

vcpkg calls:  vcpkg_asset.py <url> <sha512> <destination>

Order of resolution:
  1. The mirror directory ($ASTRA_MIRROR/assets/<sha512>). Offline builds stop here.
  2. For GitHub source archives: fetch the ref over git and rebuild the archive
     deterministically (git archive | gzip -n). This yields the same bytes GitHub
     serves, and is accepted only if the SHA-512 pinned by the port matches.
  3. A plain HTTPS download.
Every result is verified against the pinned SHA-512 before it is stored or used.
Set ASTRA_MIRROR_OFFLINE=1 to forbid steps 2 and 3.
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request

MIRROR = os.environ.get("ASTRA_MIRROR", os.path.expanduser("~/astra-deps/mirror"))
OFFLINE = os.environ.get("ASTRA_MIRROR_OFFLINE") == "1"
GITHUB_ARCHIVE = re.compile(
    r"^https://github\.com/([^/]+)/([^/]+)/archive/(?:refs/tags/)?(.+?)\.tar\.gz$")


def sha512(path: str) -> str:
    h = hashlib.sha512()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def from_git(org: str, repo: str, ref: str, want: str, out: str) -> bool:
    with tempfile.TemporaryDirectory() as tmp:
        run = lambda *a, **k: subprocess.run(a, cwd=tmp, check=True, **k)
        run("git", "init", "-q")
        run("git", "fetch", "-q", "--depth", "1",
            f"https://github.com/{org}/{repo}", ref)
        flat = ref.replace("/", "-")
        prefixes = [f"{repo}-{flat}"]
        if re.match(r"^[vV]\d", flat):
            prefixes.append(f"{repo}-{flat[1:]}")
        for prefix in prefixes:
            with open(out, "wb") as dst:
                tar = subprocess.Popen(
                    ["git", "archive", "--format=tar", f"--prefix={prefix}/", "FETCH_HEAD"],
                    cwd=tmp, stdout=subprocess.PIPE)
                subprocess.run(["gzip", "-n"], stdin=tar.stdout, stdout=dst, check=True)
                if tar.wait() != 0:
                    return False
            if sha512(out) == want:
                return True
    return False


def from_https(url: str, out: str) -> None:
    # ftpmirror.gnu.org redirects to arbitrary third-party mirrors. Use the
    # canonical GNU origin instead; the pinned hash is verified either way.
    url = url.replace("https://ftpmirror.gnu.org/", "https://ftp.gnu.org/", 1)
    with urllib.request.urlopen(url, timeout=300) as r, open(out, "wb") as dst:
        shutil.copyfileobj(r, dst)


def main() -> int:
    url, want, dst = sys.argv[1], sys.argv[2].lower(), sys.argv[3]
    store = os.path.join(MIRROR, "assets")
    os.makedirs(store, exist_ok=True)
    cached = os.path.join(store, want)
    if not os.path.exists(cached):
        if OFFLINE:
            print(f"mirror: offline and missing {url}", file=sys.stderr)
            return 1
        tmp = cached + ".part"
        m = GITHUB_ARCHIVE.match(url)
        ok = False
        if m:
            try:
                ok = from_git(m.group(1), m.group(2), m.group(3), want, tmp)
            except subprocess.CalledProcessError:
                ok = False
        if not ok:
            from_https(url, tmp)
        got = sha512(tmp)
        if got != want:
            os.remove(tmp)
            print(f"mirror: hash mismatch for {url}\n expected {want}\n got      {got}",
                  file=sys.stderr)
            return 1
        os.replace(tmp, cached)
        with open(os.path.join(MIRROR, "assets.index"), "a", encoding="utf-8") as idx:
            idx.write(f"{want}  {url}\n")
    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    shutil.copyfile(cached, dst)
    return 0


if __name__ == "__main__":
    sys.exit(main())
