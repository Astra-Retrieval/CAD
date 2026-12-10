#!/usr/bin/env python3
"""Writes the seed corpus for the session fuzzer from real protocol messages."""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "build", "py_proto"))
from astra.cad.v1 import envelope_pb2 as env  # noqa: E402

out = os.path.join(os.path.dirname(__file__), "..", "..", "tests", "fuzz", "corpus", "session")
os.makedirs(out, exist_ok=True)


def frame(message) -> bytes:
    raw = message.SerializeToString()
    return struct.pack("<H", len(raw)) + raw


def hello(token: bytes):
    m = env.ClientMessage(request_id=1)
    m.hello.protocol_major = 1
    m.hello.token = token
    return m


def scene(name: str, lod: int):
    m = env.ClientMessage(request_id=2)
    m.request_scene.scene = name
    m.request_scene.lod = lod
    return m


seeds = {
    "hello_ok": b"\x00" + frame(hello(bytes(range(32)))) + frame(scene("builtin:cube", 1)),
    "hello_bad": b"\x00" + frame(hello(b"\x00" * 32)),
    "scene_first": b"\x00" + frame(scene("builtin:cube", 0)),
    "authed_scene": b"\x01" + frame(scene("builtin:cube", 2)),
    "authed_unknown": b"\x01" + frame(scene("builtin:none", 99)),
    "authed_second_hello": b"\x01" + frame(hello(bytes(range(32)))),
}
for name, data in seeds.items():
    with open(os.path.join(out, name), "wb") as handle:
        handle.write(data)
print(f"wrote {len(seeds)} seeds to {os.path.normpath(out)}")
