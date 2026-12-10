#!/usr/bin/env python3
"""Fails if a traced process tree made any non-loopback network call.

Input is the output of
    strace -f -e trace=network -o <log> <program>
The check is deliberately strict:
  * AF_INET and AF_INET6 addresses must be loopback (127.0.0.0/8 or ::1),
    for connect, bind, sendto, and sendmsg alike;
  * any use of port 53 is refused even on loopback, because a query handed to
    a local stub resolver is an attempt to reach the network;
  * AF_UNIX and AF_NETLINK are local by construction and are allowed, except
    the name-service sockets (nscd, systemd-resolved), which again mean DNS.
Exit status: 0 clean, 1 violations found, 2 unusable input.
"""
import ipaddress
import re
import sys

CALLS = ("connect", "bind", "sendto", "sendmsg", "sendmmsg")
INET = re.compile(r'sa_family=AF_INET, sin_port=htons\((\d+)\), sin_addr=inet_addr\("([^"]+)"\)')
INET6 = re.compile(r'sa_family=AF_INET6, sin6_port=htons\((\d+)\).*?inet_pton\(AF_INET6, "([^"]+)"')
UNIX = re.compile(r'sa_family=AF_UNIX, sun_path=@?"([^"]*)"')
RESOLVER_SOCKETS = ("/nscd/socket", "/systemd/resolve/")
SOCKET = re.compile(r'\bsocket\((AF_[A-Z0-9_]+),')
LOCAL_FAMILIES = {"AF_UNIX", "AF_LOCAL", "AF_NETLINK", "AF_INET", "AF_INET6"}


def violations(lines):
    found = []
    calls = 0
    for number, line in enumerate(lines, 1):
        family = SOCKET.search(line)
        if family and family.group(1) not in LOCAL_FAMILIES:
            found.append((number, f"socket family {family.group(1)}", line.strip()))
        if not any(f"{c}(" in line for c in CALLS):
            continue
        calls += 1
        for pattern in (INET, INET6):
            for port, address in pattern.findall(line):
                ip = ipaddress.ip_address(address)
                mapped = getattr(ip, "ipv4_mapped", None)
                if mapped is not None:
                    ip = mapped
                # Binding to the wildcard address exposes a listener off-box.
                if not ip.is_loopback:
                    found.append((number, f"non-loopback address {address}:{port}", line.strip()))
                elif port == "53":
                    found.append((number, f"DNS query to {address}:53", line.strip()))
        for path in UNIX.findall(line):
            if any(marker in path for marker in RESOLVER_SOCKETS):
                found.append((number, f"name-service socket {path}", line.strip()))
    return found, calls


def main(argv):
    if len(argv) != 2:
        print("usage: netcheck.py <strace-log>", file=sys.stderr)
        return 2
    try:
        with open(argv[1], encoding="utf-8", errors="replace") as handle:
            lines = handle.readlines()
    except OSError as error:
        print(f"netcheck: cannot read the trace: {error}", file=sys.stderr)
        return 2
    if not any("execve(" in line or "+++ exited" in line or "socket(" in line for line in lines):
        # An empty or foreign file must never be reported as "clean".
        print("netcheck: the input is not a usable strace log", file=sys.stderr)
        return 2
    found, calls = violations(lines)
    for number, what, line in found:
        print(f"VIOLATION line {number}: {what}\n    {line[:300]}")
    print(f"netcheck: {len(lines)} trace lines, {calls} address-bearing calls, {len(found)} violations")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
