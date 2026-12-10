"""End-to-end fixtures: run the real core binary and talk to it over the real protocol."""
import json
import os
import pathlib
import secrets
import shutil
import ssl
import subprocess
import sys
import time

import pytest

ROOT = pathlib.Path(__file__).resolve().parents[2]
GEN = pathlib.Path(os.environ.get("ASTRA_PY_PROTO", ROOT / "build" / "py_proto"))
sys.path.insert(0, str(GEN))

TAURI_ORIGIN = "tauri://localhost"


def core_path() -> str:
    path = os.environ.get("ASTRA_CORE", str(ROOT / "build" / "dev" / "core" / "astracad-core"))
    if not os.path.isfile(path):
        pytest.exit(f"core binary not found at {path}; set ASTRA_CORE", returncode=2)
    return path


class Core:
    def __init__(self, proc: subprocess.Popen, port: int, token: bytes, tls: bool = False):
        self.proc, self.port, self.token, self.tls = proc, port, token, tls

    @property
    def ws_url(self) -> str:
        return f"{'wss' if self.tls else 'ws'}://127.0.0.1:{self.port}/ws"

    @property
    def http_origin(self) -> str:
        return f"{'https' if self.tls else 'http'}://127.0.0.1:{self.port}"

    def stop(self) -> None:
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.proc.kill()


def read_port(proc: subprocess.Popen) -> int:
    line = proc.stdout.readline()
    assert line, "core exited before announcing its port"
    return int(json.loads(line)["port"])


def start_sidecar(extra=()) -> Core:
    token = secrets.token_bytes(32)
    proc = subprocess.Popen([core_path(), "sidecar", *extra], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    proc.stdin.write(token.hex() + "\n")
    proc.stdin.flush()
    return Core(proc, read_port(proc), token)


@pytest.fixture
def sidecar():
    core = start_sidecar()
    yield core
    core.stop()


@pytest.fixture(scope="session")
def tls_material(tmp_path_factory):
    """A throwaway private CA-less self-signed certificate for 127.0.0.1."""
    d = tmp_path_factory.mktemp("tls")
    cert, key = d / "cert.pem", d / "key.pem"
    subprocess.run(
        ["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes",
         "-keyout", str(key), "-out", str(cert), "-days", "2", "-subj", "/CN=127.0.0.1",
         "-addext", "subjectAltName=IP:127.0.0.1,DNS:localhost"],
        check=True, capture_output=True)
    ctx = ssl.create_default_context(cafile=str(cert))
    return cert, key, ctx


@pytest.fixture(scope="session")
def static_dir(tmp_path_factory):
    dist = ROOT / "ui" / "dist"
    if (dist / "index.html").is_file():
        return dist
    d = tmp_path_factory.mktemp("www")
    (d / "assets").mkdir()
    (d / "index.html").write_text("<!doctype html><title>t</title>")
    (d / "assets" / "app-abc123.js").write_text("export {};")
    return d


def start_server(tmp_path, static_dir, tls_material=None, bind="127.0.0.1", extra=()) -> Core:
    token = secrets.token_bytes(32)
    token_file = tmp_path / "token"
    token_file.write_text(token.hex() + "\n")
    token_file.chmod(0o600)
    args = [core_path(), "server", "--bind", bind, "--port", "0", "--token-file", str(token_file),
            "--static-dir", str(static_dir), *extra]
    if tls_material:
        args += ["--tls-cert", str(tls_material[0]), "--tls-key", str(tls_material[1])]
    proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL, text=True)
    return Core(proc, read_port(proc), token, tls=bool(tls_material))


@pytest.fixture
def server(tmp_path, static_dir):
    core = start_server(tmp_path, static_dir)
    yield core
    core.stop()


@pytest.fixture
def tls_server(tmp_path, static_dir, tls_material):
    core = start_server(tmp_path, static_dir, tls_material)
    yield core
    core.stop()


def wait_exit(proc: subprocess.Popen, seconds: float) -> bool:
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            return True
        time.sleep(0.02)
    return False


assert shutil.which("openssl"), "the openssl command-line tool is required for the TLS tests"
