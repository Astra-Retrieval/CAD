"""A minimal protocol client used by the end-to-end tests."""
import struct

from websockets.sync.client import connect

from astra.cad.v1 import envelope_pb2, geometry_pb2, session_pb2


def open_ws(core, origin, ssl_context=None, **kw):
    # proxy=None: never route loopback test traffic through an HTTP proxy.
    return connect(core.ws_url, origin=origin, ssl=ssl_context, proxy=None, open_timeout=5,
                   compression=None, max_size=64 * 1024 * 1024, **kw)


def send(ws, message) -> envelope_pb2.ServerMessage:
    ws.send(message.SerializeToString())
    reply = envelope_pb2.ServerMessage()
    reply.ParseFromString(ws.recv(timeout=10))
    return reply


def hello(token: bytes, major: int = 1, request_id: int = 1) -> envelope_pb2.ClientMessage:
    m = envelope_pb2.ClientMessage(request_id=request_id)
    m.hello.protocol_major = major
    m.hello.client_kind = session_pb2.CLIENT_KIND_DESKTOP
    m.hello.token = token
    m.hello.codecs.extend([session_pb2.MESH_CODEC_ZSTD, session_pb2.MESH_CODEC_RAW])
    return m


def request_scene(lod: int = 1, scene: str = "builtin:cube", request_id: int = 2) -> envelope_pb2.ClientMessage:
    m = envelope_pb2.ClientMessage(request_id=request_id)
    m.request_scene.scene = scene
    m.request_scene.lod = lod
    return m


def raw_positions(body) -> list:
    """Dequantizes positions of a RAW-coded body."""
    assert body.codec == geometry_pb2.BUFFER_CODEC_RAW
    assert body.position_format == geometry_pb2.POSITION_FORMAT_QUANTIZED_U16
    q = struct.unpack(f"<{body.vertex_count * 3}H", body.positions)
    lo = (body.bounds.min.x, body.bounds.min.y, body.bounds.min.z)
    hi = (body.bounds.max.x, body.bounds.max.y, body.bounds.max.z)
    return [lo[i % 3] + v / 65535 * (hi[i % 3] - lo[i % 3]) for i, v in enumerate(q)]
