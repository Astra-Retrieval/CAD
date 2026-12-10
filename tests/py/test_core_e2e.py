"""M0 end-to-end and negative tests against the real core binary.

NT = negative test required by SECURITY.md section 13.
"""
import http.client
import os
import socket
import ssl
import subprocess
import time

import pytest
from websockets.exceptions import ConnectionClosed, InvalidStatus

import client
from astra.cad.v1 import envelope_pb2, geometry_pb2, session_pb2
from conftest import TAURI_ORIGIN, core_path, start_server, wait_exit

E = envelope_pb2.Error

SECURITY_HEADERS = {
    "content-security-policy":
        "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; style-src 'self'; "
        "img-src 'self' blob: data:; font-src 'self'; connect-src 'self'; worker-src 'self'; "
        "frame-ancestors 'none'; base-uri 'none'; form-action 'self'; require-trusted-types-for 'script'",
    "x-content-type-options": "nosniff",
    "referrer-policy": "no-referrer",
    "cross-origin-opener-policy": "same-origin",
    "cross-origin-embedder-policy": "require-corp",
    "cross-origin-resource-policy": "same-origin",
    "permissions-policy": "camera=(), microphone=(), geolocation=(), usb=(), serial=(), payment=()",
}


def expect_closed(ws):
    with pytest.raises(ConnectionClosed):
        ws.recv(timeout=5)


# --- Desktop sidecar ---------------------------------------------------------

def test_sidecar_handshake_and_cube(sidecar):
    with client.open_ws(sidecar, TAURI_ORIGIN) as ws:
        ack = client.send(ws, client.hello(sidecar.token))
        assert ack.WhichOneof("body") == "hello_ack"
        assert ack.request_id == 1
        assert ack.hello_ack.protocol_major == 1
        assert ack.hello_ack.mode == session_pb2.CORE_MODE_SIDECAR
        assert ack.hello_ack.codec == session_pb2.MESH_CODEC_RAW  # loopback is never compressed
        assert len(ack.hello_ack.session_id) == 32
        assert ack.hello_ack.kernel_version

        reply = client.send(ws, client.request_scene(lod=1))
        assert reply.WhichOneof("body") == "mesh_update"
        body = reply.mesh_update.upserted[0]
        assert (len(body.faces), len(body.edges), len(body.vertices)) == (6, 12, 8)
        assert body.vertex_count == 24 and body.index_count == 36
        positions = client.raw_positions(body)
        assert min(positions) == 0.0 and max(positions) == 40.0  # the built-in cube is 40 mm
        covered = 0
        for face in body.faces:
            assert face.first_index == covered
            covered += face.index_count
        assert covered == body.index_count
        ids = [f.topo_id for f in body.faces] + [e.topo_id for e in body.edges] + [v.topo_id for v in body.vertices]
        assert len(set(ids)) == 26

        ping = envelope_pb2.ClientMessage(request_id=3)
        ping.ping.nonce = 99
        assert client.send(ws, ping).pong.nonce == 99


def test_nt_sidecar_refuses_missing_and_wrong_token(sidecar):
    wrong = bytes([sidecar.token[0] ^ 1]) + sidecar.token[1:]
    for token in (b"", wrong, sidecar.token[:31], sidecar.token + b"\0", sidecar.token.hex().encode()):
        with client.open_ws(sidecar, TAURI_ORIGIN) as ws:
            reply = client.send(ws, client.hello(token))
            assert reply.error.code == E.CODE_UNAUTHENTICATED
            assert sidecar.token not in reply.SerializeToString()
            expect_closed(ws)


def test_nt_sidecar_refuses_disallowed_origins(sidecar):
    own = f"http://127.0.0.1:{sidecar.port}"
    for origin in (None, "http://evil.example", own, "null", "tauri://localhost.evil.example", "http://localhost"):
        with pytest.raises(InvalidStatus) as info:
            client.open_ws(sidecar, origin).close()
        assert info.value.response.status_code == 403, origin


def test_nt_message_before_hello_is_refused(sidecar):
    with client.open_ws(sidecar, TAURI_ORIGIN) as ws:
        reply = client.send(ws, client.request_scene())
        assert reply.error.code == E.CODE_UNAUTHENTICATED
        expect_closed(ws)


def test_nt_garbage_oversized_and_text_frames_are_refused(sidecar):
    with client.open_ws(sidecar, TAURI_ORIGIN) as ws:
        ws.send(b"\xff" * 64)
        reply = envelope_pb2.ServerMessage()
        reply.ParseFromString(ws.recv(timeout=5))
        assert reply.error.code == E.CODE_INVALID_MESSAGE
        expect_closed(ws)
    with client.open_ws(sidecar, TAURI_ORIGIN) as ws:
        # Above the 1 MiB inbound cap. The core closes with 1009 as soon as the
        # frame header announces the size, possibly while we are still sending.
        with pytest.raises(ConnectionClosed) as closed:
            ws.send(b"\x00" * (2 * 1024 * 1024))
            ws.recv(timeout=5)
        assert closed.value.rcvd is None or closed.value.rcvd.code == 1009
    with client.open_ws(sidecar, TAURI_ORIGIN) as ws:
        ws.send("hello")  # text frame: the protocol is binary only
        expect_closed(ws)
    # The core is still healthy afterwards.
    with client.open_ws(sidecar, TAURI_ORIGIN) as ws:
        assert client.send(ws, client.hello(sidecar.token)).WhichOneof("body") == "hello_ack"


def test_nt_unsupported_protocol_version(sidecar):
    with client.open_ws(sidecar, TAURI_ORIGIN) as ws:
        assert client.send(ws, client.hello(sidecar.token, major=2)).error.code == E.CODE_UNSUPPORTED_VERSION
        expect_closed(ws)


def test_nt_unauthenticated_connection_is_dropped_after_idle(sidecar):
    with client.open_ws(sidecar, TAURI_ORIGIN) as ws:
        start = time.monotonic()
        with pytest.raises(ConnectionClosed):
            ws.recv(timeout=20)
        assert 5 < time.monotonic() - start < 16


def test_invalid_requests_keep_an_authenticated_session(sidecar):
    with client.open_ws(sidecar, TAURI_ORIGIN) as ws:
        client.send(ws, client.hello(sidecar.token))
        assert client.send(ws, client.request_scene(scene="nope")).error.code == E.CODE_NOT_FOUND
        assert client.send(ws, client.request_scene(lod=7)).error.code == E.CODE_INVALID_MESSAGE
        assert client.send(ws, client.request_scene(lod=0)).WhichOneof("body") == "mesh_update"


def test_nt_sidecar_exits_when_the_shell_goes_away(sidecar):
    sidecar.proc.stdin.close()  # what the OS does when the desktop shell dies
    assert wait_exit(sidecar.proc, 2.0), "sidecar must exit within 2 s of losing its parent pipe"


def test_nt_core_exits_promptly_on_sigterm_with_open_connections(sidecar):
    # Regression: shutdown used to deadlock while a thread was reading stdin.
    with client.open_ws(sidecar, TAURI_ORIGIN) as ws:
        client.send(ws, client.hello(sidecar.token))
        sidecar.proc.terminate()
        assert wait_exit(sidecar.proc, 2.0)


@pytest.mark.skipif(not os.path.isdir("/proc/self"), reason="needs procfs")
def test_nt_token_never_appears_in_process_list_or_environment(sidecar):
    pid = sidecar.proc.pid
    cmdline = open(f"/proc/{pid}/cmdline", "rb").read()
    environ = open(f"/proc/{pid}/environ", "rb").read()
    for needle in (sidecar.token, sidecar.token.hex().encode()):
        assert needle not in cmdline
        assert needle not in environ


@pytest.mark.skipif(not os.path.exists("/proc/net/tcp"), reason="needs procfs")
def test_nt_sidecar_is_loopback_only(sidecar):
    # It has no option to bind elsewhere ...
    for args in (["--bind", "0.0.0.0"], ["--tls-cert", "x"], ["--static-dir", "/"]):
        p = subprocess.run([core_path(), "sidecar", *args], input="00" * 32 + "\n", capture_output=True, text=True)
        assert p.returncode != 0 and "unknown option" in p.stderr
    # ... and its socket really is bound to 127.0.0.1 only.
    mine = listening_addresses(sidecar.port)
    assert mine == ["127.0.0.1"], mine
    assert sidecar_http_status(sidecar, "/") == 404  # the sidecar serves no files


def listening_addresses(port):
    """Local addresses of every listening TCP socket on `port`, from procfs."""
    found = []
    for table, width in (("/proc/net/tcp", 8), ("/proc/net/tcp6", 32)):
        if not os.path.exists(table):
            continue
        for line in open(table).read().splitlines()[1:]:
            fields = line.split()
            address, hex_port = fields[1].rsplit(":", 1)
            if fields[3] == "0A" and int(hex_port, 16) == port:  # 0A = LISTEN
                if width == 8:
                    found.append(".".join(str(b) for b in reversed(bytes.fromhex(address))))
                else:
                    found.append("v6:" + address)
    return found


def sidecar_http_status(core, path):
    conn = http.client.HTTPConnection("127.0.0.1", core.port, timeout=5)
    conn.request("GET", path)
    return conn.getresponse().status


def test_nt_sidecar_rejects_bad_tokens_on_stdin():
    for bad in ("", "short\n", "zz" * 32 + "\n", "00" * 33 + "\n"):
        p = subprocess.run([core_path(), "sidecar"], input=bad, capture_output=True, text=True, timeout=10)
        assert p.returncode != 0
        assert p.stdout == ""  # no port is announced


# --- Server mode -------------------------------------------------------------

def http_get(core, path, method="GET", context=None):
    cls = http.client.HTTPSConnection if core.tls else http.client.HTTPConnection
    kwargs = {"context": context} if core.tls else {}
    conn = cls("127.0.0.1", core.port, timeout=5, **kwargs)
    conn.request(method, path)
    response = conn.getresponse()
    return response.status, {k.lower(): v for k, v in response.getheaders()}, response.read()


def test_nt_security_headers_exact_set(tls_server, tls_material):
    ctx = tls_material[2]
    for path, status in (("/", 200), ("/index.html", 200), ("/healthz", 200), ("/missing", 404)):
        code, headers, _ = http_get(tls_server, path, context=ctx)
        assert code == status, path
        for name, value in SECURITY_HEADERS.items():
            assert headers.get(name) == value, (path, name)
        assert headers.get("strict-transport-security") == "max-age=63072000; includeSubDomains"
        assert headers.get("cache-control") == "no-store"
        assert headers.get("server") == "astracad"  # no version banner
        assert "unsafe-inline" not in headers["content-security-policy"]
    code, headers, _ = http_get(tls_server, "/", method="POST", context=ctx)
    assert code == 405 and headers.get("allow") == "GET, HEAD"
    for name, value in SECURITY_HEADERS.items():
        assert headers.get(name) == value


def test_static_assets_are_immutable_and_typed(server, static_dir):
    asset = sorted((static_dir / "assets").glob("*.js"))[0].name
    code, headers, body = http_get(server, f"/assets/{asset}")
    assert code == 200 and body
    assert headers["content-type"] == "text/javascript; charset=utf-8"
    assert headers["cache-control"] == "public, max-age=31536000, immutable"
    assert "strict-transport-security" not in headers  # plain loopback listener
    code, headers, body = http_get(server, "/", method="HEAD")
    assert code == 200 and body == b"" and int(headers["content-length"]) > 0


def test_nt_path_traversal_is_refused(server):
    for target in ("/../../etc/passwd", "/%2e%2e/%2e%2e/etc/passwd", "/..%2f..%2fetc/passwd", "//etc/passwd",
                   "/assets/../../../etc/passwd", "/index.html%00", "/assets\\..\\..\\etc\\passwd"):
        with socket.create_connection(("127.0.0.1", server.port), timeout=5) as s:
            s.sendall(f"GET {target} HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n".encode())
            data = b""
            while chunk := s.recv(65536):
                data += chunk
        status = int(data.split(b" ", 2)[1])
        assert status in (400, 404), target
        assert b"root:" not in data


def test_server_over_tls_serves_compressed_cube(tls_server, tls_material):
    origin = tls_server.http_origin
    with client.open_ws(tls_server, origin, ssl_context=tls_material[2]) as ws:
        ack = client.send(ws, client.hello(tls_server.token))
        assert ack.hello_ack.mode == session_pb2.CORE_MODE_SERVER
        assert ack.hello_ack.codec == session_pb2.MESH_CODEC_ZSTD
        body = client.send(ws, client.request_scene()).mesh_update.upserted[0]
        assert body.codec == geometry_pb2.BUFFER_CODEC_ZSTD
        assert body.positions[:4] == b"\x28\xb5\x2f\xfd"  # zstd frame magic
        assert len(body.faces) == 6


def test_nt_server_refuses_cross_site_websocket(tls_server, tls_material):
    for origin in (None, "https://evil.example", f"http://127.0.0.1:{tls_server.port}", "tauri://localhost"):
        with pytest.raises(InvalidStatus) as info:
            client.open_ws(tls_server, origin, ssl_context=tls_material[2]).close()
        assert info.value.response.status_code == 403, origin


def test_nt_server_refuses_wrong_token(tls_server, tls_material):
    with client.open_ws(tls_server, tls_server.http_origin, ssl_context=tls_material[2]) as ws:
        assert client.send(ws, client.hello(b"\x00" * 32)).error.code == E.CODE_UNAUTHENTICATED
        expect_closed(ws)


def test_nt_tls_listener_rejects_plaintext_and_old_protocols(tls_server, tls_material):
    with pytest.raises((http.client.HTTPException, OSError)):
        conn = http.client.HTTPConnection("127.0.0.1", tls_server.port, timeout=5)
        conn.request("GET", "/")
        conn.getresponse()
    old = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    old.check_hostname = False
    old.verify_mode = ssl.CERT_NONE
    old.minimum_version = ssl.TLSVersion.MINIMUM_SUPPORTED
    old.maximum_version = ssl.TLSVersion.TLSv1_1
    with pytest.raises((ssl.SSLError, OSError)):
        with socket.create_connection(("127.0.0.1", tls_server.port), timeout=5) as raw:
            old.wrap_socket(raw).do_handshake()
    with socket.create_connection(("127.0.0.1", tls_server.port), timeout=5) as raw:
        with tls_material[2].wrap_socket(raw, server_hostname="127.0.0.1") as tls:
            assert tls.version() == "TLSv1.3"


def test_nt_server_requires_tls_off_loopback(tmp_path, static_dir):
    token_file = tmp_path / "token"
    token_file.write_text("ab" * 32)
    token_file.chmod(0o600)
    p = subprocess.run([core_path(), "server", "--bind", "0.0.0.0", "--port", "0", "--token-file", str(token_file)],
                       capture_output=True, text=True, timeout=10)
    assert p.returncode != 0
    assert "TLS certificate and key are required" in p.stderr
    assert p.stdout == ""


def test_server_accepts_non_loopback_bind_with_tls(tmp_path, static_dir, tls_material):
    core = start_server(tmp_path, static_dir, tls_material, bind="0.0.0.0")
    try:
        assert http_get(core, "/healthz", context=tls_material[2])[0] == 200
    finally:
        core.stop()


def test_nt_server_token_file_must_be_private_and_valid(tmp_path):
    token_file = tmp_path / "token"
    token_file.write_text("ab" * 32)
    token_file.chmod(0o644)
    p = subprocess.run([core_path(), "server", "--token-file", str(token_file)], capture_output=True, text=True, timeout=10)
    assert p.returncode != 0 and "owner only" in p.stderr
    token_file.chmod(0o600)
    token_file.write_text("not-a-token")
    p = subprocess.run([core_path(), "server", "--token-file", str(token_file)], capture_output=True, text=True, timeout=10)
    assert p.returncode != 0 and "64 hexadecimal" in p.stderr
    assert "not-a-token" not in p.stderr  # the token value is never echoed
    p = subprocess.run([core_path(), "server"], capture_output=True, text=True, timeout=10)
    assert p.returncode != 0 and "--token-file" in p.stderr


def test_nt_sidecar_cannot_be_told_to_bind_elsewhere():
    # The sidecar has no bind or port option at all: asking for one is an error
    # before any socket is opened (SECURITY.md section 13, "Loopback bind").
    for extra in (["--bind", "0.0.0.0"], ["--port", "9000"], ["--tls-cert", "x"], ["--static-dir", "."]):
        proc = subprocess.run([core_path(), "sidecar", *extra], input=b"00" * 32 + b"\n",
                              capture_output=True, timeout=10)
        assert proc.returncode != 0, extra
        assert b'"port"' not in proc.stdout, extra
