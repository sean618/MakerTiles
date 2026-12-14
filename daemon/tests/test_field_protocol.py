import ctypes
import struct
from unittest.mock import Mock, patch

import pytest

from makertiles import field_protocol as fp
from makertiles.clib_connection import ClibConnection


@pytest.mark.parametrize("width", [1, 2, 3, 4, 8])
@pytest.mark.parametrize("signed", [False, True], ids=["uint", "int"])
def test_integer_wire_format(width, signed):
    kind = fp.FIELD_DATA_TYPE_INT if signed else fp.FIELD_DATA_TYPE_UINT
    limit = 1 << (8 * width - int(signed))
    values = ([-limit, -1] if signed else []) + [0, 1, limit - 1]
    expected = b"".join(n.to_bytes(width, "little", signed=signed) for n in values)
    encoded = fp.encode_field_data(values, len(values), kind, width)
    assert encoded == expected
    for i, value in enumerate(values):
        assert fp.decode_field_data(memoryview(encoded), i * width, width, kind) == (
            value, (i + 1) * width
        )


@pytest.mark.parametrize("kind,width,values,wire", [
    (fp.FIELD_DATA_TYPE_RAW, 4, [0, 1, 128, 255], b"\x00\x01\x80\xff"),
    (fp.FIELD_DATA_TYPE_BOOLEAN, 1, [True, False], b"\x01\x00"),
    (fp.FIELD_DATA_TYPE_FLOAT, 4, [-3.5, 0, 1 / 3], struct.pack("<fff", -3.5, 0, 1 / 3)),
    (fp.FIELD_DATA_TYPE_UTF8_CHAR, 1, ["A", "z"], b"Az"),
    (fp.FIELD_DATA_TYPE_UTF8_STRING, 1, ["", "µ", "界"], b"\0\x02\xc2\xb5\x03\xe7\x95\x8c"),
    (fp.FIELD_DATA_TYPE_UTF8_STRING, 1, ["x" * 255], b"\xff" + b"x" * 255),
])
def test_field_wire_format(kind, width, values, wire):
    encoded = fp.encode_field_data(values, len(values), kind, width)
    assert encoded == wire
    index = 0
    for value in ([wire] if kind == fp.FIELD_DATA_TYPE_RAW else values):
        decoded, index = fp.decode_field_data(memoryview(encoded), index, width, kind)
        if kind == fp.FIELD_DATA_TYPE_FLOAT:
            assert decoded == pytest.approx(value, rel=1e-6)
        else:
            assert decoded == value
    assert index == len(wire)


def test_request_header_and_id_replacement():
    req = fp.Request(63, fp.Command.SENDING_FIELDS, 0x1234, 0x0102, b"abc")
    req.id = 255
    packet = fp.request_to_packet(req)
    assert packet == bytes.fromhex("0e 00 00 00 3f ff 07 02 01 34 12") + b"abc"
    fp.set_id_in_packet(packet, 0)
    assert packet[5] == 0
    response = fp.Response(memoryview(packet)[2:])
    assert (response.src_node, response.request_id, response.command) == (63, 0, req.command)
    assert (response.field_index, response.num_fields) == (0x1234, 0x0102)
    assert response.data == b"abc"


def test_unknown_response_preserves_opcode_and_credits():
    response = fp.Response(bytes.fromhex("03 04 05 06 ff 00 00 00 00"))
    assert response.command is None and response.command_byte == 255
    assert (response.return_rx_credits, response.return_tx_credits) == (3, 4)


@pytest.fixture
def native_bridge():
    with patch("makertiles.clib_connection.ctypes.CDLL", return_value=Mock()):
        return ClibConnection("test", None)


@pytest.mark.parametrize("length", [181, 197])
def test_native_maximum_replies(native_bridge, length):
    frame = length.to_bytes(2, "little") + bytes(range(length - 2))

    def receive(buffer, capacity):
        assert len(frame) <= capacity == len(buffer)
        ctypes.memmove(buffer, frame, length)
        return length

    native_bridge.lib.read_packet.side_effect = receive
    assert native_bridge.read() == [frame[2:]]


def test_native_short_buffer_reports_error(native_bridge):
    native_bridge.lib.read_packet.return_value = -1
    with pytest.raises(BufferError):
        native_bridge.read()
