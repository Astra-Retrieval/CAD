#!/usr/bin/env bash
# The no-network gate (SECURITY.md: desktop is offline by default).
#
# Runs the packaged desktop app, and separately the bare sidecar, under strace
# and fails if any process in either tree makes a non-loopback network call,
# resolves a name, or opens a listener off loopback. The app is exercised (it
# must reach "cube on screen") so the trace covers start-up, the sidecar
# handshake, rendering, and shutdown.
#
# Linux only: the equivalent gates on macOS and Windows are listed as pending
# in PROGRESS.md.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
app="${ASTRA_DESKTOP_APP:-$root/build/desktop-root/usr/bin/astracad-desktop}"
core="${ASTRA_CORE:-$root/build/dist-core/astracad-core}"
work="$root/build/no-network"
seconds="${ASTRA_NO_NETWORK_SECONDS:-20}"
rm -rf "$work"; mkdir -p "$work"

command -v strace >/dev/null || { echo "no-network: strace is required" >&2; exit 2; }
[ -x "$app" ] || { echo "no-network: desktop app not found at $app" >&2; exit 2; }
[ -x "$core" ] || { echo "no-network: core not found at $core" >&2; exit 2; }

echo "== 1/3 the checker rejects seeded violations"
python3 -W ignore -m pytest "$root/tests/security/test_netcheck.py" -q -p no:cacheprovider

echo "== 2/3 bare sidecar"
(
  # Hand over a token, hold stdin open, then close it: the sidecar must exit.
  { printf '%064d\n' 0; sleep 3; } \
    | strace -f -e trace=network,execve -o "$work/sidecar.trace" "$core" sidecar >"$work/sidecar.out" 2>/dev/null
)
grep -q '"port"' "$work/sidecar.out" || { echo "no-network: the sidecar did not start" >&2; exit 1; }
python3 "$here/netcheck.py" "$work/sidecar.trace"

echo "== 3/3 packaged desktop app"
cat > "$work/session.sh" <<INNER
#!/usr/bin/env bash
export WEBKIT_DISABLE_DMABUF_RENDERER=1 LIBGL_ALWAYS_SOFTWARE=1
strace -f -e trace=network,execve -o "$work/desktop.trace" "$app" >/dev/null 2>&1 &
tracer=\$!
sleep $seconds
import -window root "$work/desktop.png"
pkill -TERM -P \$tracer || true
wait \$tracer || true
INNER
chmod +x "$work/session.sh"
xvfb-run -a -s "-screen 0 1280x800x24" "$work/session.sh"

# The run only counts if the app really got as far as drawing the cube.
python3 - "$work/desktop.png" <<'PY'
import sys
from PIL import Image, ImageChops
image = Image.open(sys.argv[1]).convert("RGB")
background = Image.new("RGB", image.size, image.getpixel((40, image.height // 2)))
histogram = ImageChops.difference(image, background).convert("L").histogram()
lit = sum(histogram[9:]) / (image.width * image.height)
print(f"no-network: {lit:.1%} of the window is lit")
sys.exit(0 if lit > 0.08 else 1)
PY
grep -q 'astracad-core' "$work/desktop.trace" || { echo "no-network: the trace does not include the sidecar" >&2; exit 1; }
python3 "$here/netcheck.py" "$work/desktop.trace"
echo "no-network: PASS"
