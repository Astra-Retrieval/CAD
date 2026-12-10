"""Proves the no-network gate catches what it must (seeded failures).

A gate that cannot fail is not a control, so each kind of forbidden call is
made for real under strace and the checker is required to reject it.
"""
import os
import shutil
import subprocess
import sys
import textwrap

import pytest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
NETCHECK = os.path.join(ROOT, "tools", "ci", "netcheck.py")

pytestmark = pytest.mark.skipif(shutil.which("strace") is None, reason="needs strace")


def traced(tmp_path, body):
    log = tmp_path / "trace.log"
    script = tmp_path / "probe.py"
    script.write_text(textwrap.dedent(body))
    subprocess.run(
        ["strace", "-f", "-e", "trace=network,execve", "-o", str(log), sys.executable, "-I", str(script)],
        check=False, timeout=30, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )
    result = subprocess.run([sys.executable, NETCHECK, str(log)], capture_output=True, text=True)
    return result.returncode, result.stdout + result.stderr


def test_loopback_only_program_is_clean(tmp_path):
    code, out = traced(tmp_path, """
        import socket
        server = socket.socket(); server.bind(("127.0.0.1", 0)); server.listen()
        client = socket.socket(); client.connect(server.getsockname())
    """)
    assert code == 0, out


@pytest.mark.parametrize("name,body", [
    ("tcp connect to a public address", """
        import socket
        s = socket.socket(); s.setblocking(False)
        try: s.connect(("192.0.2.1", 443))
        except OSError: pass
    """),
    ("udp datagram to a public address", """
        import socket
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try: s.sendto(b"x", ("192.0.2.1", 9))
        except OSError: pass
    """),
    ("listener bound to every interface", """
        import socket
        s = socket.socket(); s.bind(("0.0.0.0", 0))
    """),
    ("name resolution", """
        import socket
        try: socket.getaddrinfo("example.invalid", 443)
        except OSError: pass
    """),
    ("dns query to a loopback stub resolver", """
        import socket
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try: s.sendto(b"x", ("127.0.0.53", 53))
        except OSError: pass
    """),
], ids=lambda v: v if " " in v and "\n" not in v else "")
def test_forbidden_call_is_caught(tmp_path, name, body):
    code, out = traced(tmp_path, body)
    assert code == 1, f"{name} was not caught:\n{out}"
    assert "VIOLATION" in out


@pytest.mark.parametrize("line", [
    # Canned strace lines, so the IPv6 rules are covered on hosts without IPv6.
    '7 connect(3, {sa_family=AF_INET6, sin6_port=htons(443), sin6_flowinfo=htonl(0), '
    'inet_pton(AF_INET6, "2001:db8::1", &sin6_addr), sin6_scope_id=0}, 28) = -1 EINPROGRESS',
    '7 connect(3, {sa_family=AF_INET6, sin6_port=htons(443), sin6_flowinfo=htonl(0), '
    'inet_pton(AF_INET6, "::ffff:192.0.2.1", &sin6_addr), sin6_scope_id=0}, 28) = 0',
    '7 bind(3, {sa_family=AF_INET6, sin6_port=htons(8080), sin6_flowinfo=htonl(0), '
    'inet_pton(AF_INET6, "::", &sin6_addr), sin6_scope_id=0}, 28) = 0',
    '7 socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL)) = 3',
])
def test_forbidden_trace_line_is_caught(tmp_path, line):
    log = tmp_path / "trace.log"
    log.write_text('7 execve("/bin/x", ["x"], 0x0) = 0\n' + line + "\n")
    result = subprocess.run([sys.executable, NETCHECK, str(log)], capture_output=True, text=True)
    assert result.returncode == 1, result.stdout


def test_ipv6_loopback_trace_line_is_clean(tmp_path):
    log = tmp_path / "trace.log"
    log.write_text('7 execve("/bin/x", ["x"], 0x0) = 0\n'
                   '7 connect(3, {sa_family=AF_INET6, sin6_port=htons(443), sin6_flowinfo=htonl(0), '
                   'inet_pton(AF_INET6, "::1", &sin6_addr), sin6_scope_id=0}, 28) = 0\n')
    assert subprocess.run([sys.executable, NETCHECK, str(log)]).returncode == 0


def test_empty_or_foreign_input_is_never_reported_clean(tmp_path):
    empty = tmp_path / "empty.log"
    empty.write_text("")
    assert subprocess.run([sys.executable, NETCHECK, str(empty)]).returncode == 2
    assert subprocess.run([sys.executable, NETCHECK, str(tmp_path / "missing.log")]).returncode == 2
