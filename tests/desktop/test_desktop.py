"""Milestone M0 acceptance, desktop side (Linux): the packaged Tauri app shows
the OCCT cube from its own sidecar, the cube can be orbited, and the sidecar
obeys its security rules. Drives the real release binary through tauri-driver;
no test hook exists inside the app (DECISIONS.md D-011).

Run under a display, for example:  xvfb-run -a python3 -m pytest tests/desktop
ASTRA_DESKTOP_APP must point at the packaged astracad-desktop executable.
"""
import io
import os
import re
import shutil
import signal
import socket
import subprocess
import time

import pytest
from PIL import Image, ImageChops

from webdriver import Session

APP = os.environ.get("ASTRA_DESKTOP_APP", "")
DRIVER_PORT = 4444

pytestmark = [
    pytest.mark.skipif(not os.path.isfile(APP), reason="ASTRA_DESKTOP_APP is not a packaged desktop binary"),
    pytest.mark.skipif(shutil.which("tauri-driver") is None, reason="needs tauri-driver"),
    pytest.mark.skipif(not os.environ.get("DISPLAY"), reason="needs a display (use xvfb-run)"),
]


def wait_port(port, timeout=15.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        with socket.socket() as probe:
            if probe.connect_ex(("127.0.0.1", port)) == 0:
                return
        time.sleep(0.1)
    raise RuntimeError(f"nothing is listening on port {port}")


def core_pids():
    out = subprocess.run(["pgrep", "-x", "astracad-core"], capture_output=True, text=True).stdout
    return [int(p) for p in out.split()]


def wait_until(predicate, timeout=15.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.2)
    return predicate()


@pytest.fixture(scope="module")
def driver():
    env = dict(os.environ, WEBKIT_DISABLE_DMABUF_RENDERER="1", LIBGL_ALWAYS_SOFTWARE="1",
               NO_PROXY="127.0.0.1,localhost")
    proc = subprocess.Popen(["tauri-driver", "--port", str(DRIVER_PORT)], env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    try:
        wait_port(DRIVER_PORT)
        yield f"http://127.0.0.1:{DRIVER_PORT}"
    finally:
        os.killpg(proc.pid, signal.SIGTERM)
        proc.wait(timeout=10)


@pytest.fixture(scope="module")
def app(driver):
    assert wait_until(lambda: core_pids() == [], timeout=10) is True, "a stale core process is running"
    session = Session(driver, APP)
    try:
        assert wait_until(lambda: session.text('[data-testid="status"]') == "Ready"), \
            session.text('[data-testid="status"]')
        yield session
    finally:
        session.close()


def lit_fraction(png: bytes, box) -> float:
    image = Image.open(io.BytesIO(png)).convert("RGB")
    scale = image.width / box["window_width"]
    crop = image.crop(tuple(int(v * scale) for v in
                            (box["x"], box["y"], box["x"] + box["width"], box["y"] + box["height"])))
    background = Image.new("RGB", crop.size, crop.getpixel((0, 0)))
    histogram = ImageChops.difference(crop, background).convert("L").histogram()
    return sum(histogram[9:]) / (crop.width * crop.height)


def viewport_box(session):
    box = session.rect('[data-testid="viewport"]')
    box["window_width"] = session.script("return window.innerWidth")
    return box


def test_the_cube_is_shown_from_the_sidecar(app):
    mode = app.text('[data-testid="mode"]')
    assert mode.startswith("desktop · core ") and " · OCCT " in mode, mode
    box = viewport_box(app)
    assert wait_until(lambda: lit_fraction(app.screenshot(), box) > 0.08), lit_fraction(app.screenshot(), box)


def test_hover_reports_a_face_identifier(app):
    # In the initial isometric view this point is well inside the top face.
    box = viewport_box(app)
    app.pointer([("move", box["x"] + box["width"] / 2, box["y"] + box["height"] / 2 - 100), ("pause", 200)])
    assert wait_until(lambda: app.text('[data-testid="hover"]').startswith("face ")), \
        app.text('[data-testid="hover"]')


def test_the_cube_can_be_orbited(app):
    box = viewport_box(app)
    cx, cy = box["x"] + box["width"] / 2, box["y"] + box["height"] / 2
    before = app.screenshot()
    app.pointer([("move", cx, cy), ("down", 1), ("move", cx + 90, cy + 30), ("move", cx + 180, cy + 60),
                 ("up", 1), ("pause", 300)])
    assert wait_until(lambda: app.screenshot() != before)
    assert lit_fraction(app.screenshot(), box) > 0.08


def test_the_webview_cannot_reach_tauri_apis_beyond_the_one_command(app):
    # withGlobalTauri is off and the capability set is empty.
    assert app.script("return typeof window.__TAURI__") == "undefined"


def test_nt_sidecar_listens_on_loopback_only_and_hides_the_token(app):
    pids = core_pids()
    assert len(pids) == 1, pids
    pid = pids[0]
    inodes = {os.readlink(f"/proc/{pid}/fd/{fd}") for fd in os.listdir(f"/proc/{pid}/fd")}
    listening = []
    for line in open("/proc/net/tcp").read().splitlines()[1:]:
        f = line.split()
        if f[3] == "0A" and f"socket:[{f[9]}]" in inodes:
            listening.append(".".join(str(b) for b in reversed(bytes.fromhex(f[1].split(":")[0]))))
    assert listening == ["127.0.0.1"], listening
    assert open(f"/proc/{pid}/cmdline", "rb").read().split(b"\0")[1:2] == [b"sidecar"]
    # The token is 64 hexadecimal characters. Nothing of that shape may appear
    # on the command line, and nothing of that shape may appear in the core's
    # environment unless this test process already had it (inherited, so not
    # something the shell put there).
    token_like = re.compile(rb"(?<![0-9a-f])[0-9a-f]{64}(?![0-9a-f])")
    assert not token_like.search(open(f"/proc/{pid}/cmdline", "rb").read())
    inherited = set(token_like.findall("\0".join(os.environ.values()).encode()))
    added = set(token_like.findall(open(f"/proc/{pid}/environ", "rb").read())) - inherited
    assert not added, "a token-like value was placed in the core's environment"


def test_zz_sidecar_exits_when_the_app_closes(app):
    assert len(core_pids()) == 1
    app.close()
    assert wait_until(lambda: core_pids() == [], timeout=10) is True
