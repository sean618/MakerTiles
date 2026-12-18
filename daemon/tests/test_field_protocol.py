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


def test_sleeping_tile_keeps_identity_and_confirmed_value():
    from makertiles import board, board_manager

    manager = board_manager.BoardManager(Mock())
    tile = board.Board(3, manager.logger)
    tile.name = tile.custom_name = "sensor"
    tile.unique_id, tile.num_fields, tile.full_name = 50, 1, "sensor_50"
    field = board.Field(0)
    field.name, field.size, field.span = "sample", 2, 1
    field.type, field.streaming, field.data = fp.FIELD_DATA_TYPE_UINT, False, [0]
    tile.fields[0] = field
    manager.tiles[3] = tile
    manager._create_ui_tiles([3])
    sensor = manager.ui_tiles.sensor
    tile.update_field_data_from_packet(0, 1, bytes([42, 0]))
    field.data[0] = 99  # Optimistic local write, never confirmed by the device.

    def discover(online, sleeping, epoch):
        width = fp.MAX_NODES // 8
        packet = bytearray(fp.RESP_DATA_START + 2 * width + fp.MAX_NODES)
        packet[fp.RESP_COMMAND] = fp.Command.SENDING_CONNECTED_NODES.value
        packet[fp.RESP_DATA_START] = online
        packet[fp.RESP_DATA_START + width] = sleeping
        packet[fp.RESP_DATA_START + 2 * width + 3] = epoch

        def refresh(event):
            manager.rx._process_rx_packet(packet)
            event.set()
        manager.send_get_connected_nodes_request = refresh
        manager.update_connected_tiles()

    discover(0, 0x10, 1)
    assert sensor.sleeping and not sensor.online
    assert sensor.cached("sample")[0] == 42
    assert sensor.cached("sample")[1] >= 0
    with pytest.raises(ConnectionError):
        sensor.sample = 17
    with pytest.raises(ConnectionError):
        _ = sensor.sample
    assert field.data == [99]

    def info(node_id, event):
        fresh = manager.tiles[node_id]
        fresh.name, fresh.num_fields, fresh.unique_id = "sensor", 1, 50
        event.set()
    manager.send_get_tile_info_request = info
    manager.send_get_field_info_request = Mock()
    discover(0x10, 0, 2)
    assert manager.ui_tiles.sensor is sensor
    assert sensor.online and not sensor.sleeping
    manager.send_get_field_info_request.assert_not_called()
    discover(0, 0, 2)
    assert not sensor.online and not sensor.sleeping
    assert not hasattr(manager.ui_tiles, "sensor")
    with pytest.raises(ConnectionError):
        sensor.sample = 31


def test_serial_read_drains_available_bytes_and_preserves_split_prefix():
    # The protocol test environment runs without pyserial.
    with patch.dict("sys.modules", {name: Mock() for name in ("serial", "serial.tools", "serial.tools.list_ports")}):
        from makertiles.connection import Connection

    frame = struct.pack("<H", fp.MASTER_DAEMON_HEADER_SIZE) + bytes(fp.MASTER_DAEMON_HEADER_SIZE - 2)
    connection = Connection()
    port = connection.port = Mock()
    type(port).in_waiting = property(lambda _: next(waiting))
    waiting = iter([0, len(frame), len(frame) - 1])
    port.read.side_effect = [frame[:1], frame[1:] + frame[:1], frame[1:]]
    assert connection.read() == [frame[2:]]
    assert connection.read() == [frame[2:]]
    assert [call.args[0] for call in port.read.call_args_list] == [1, len(frame), len(frame) - 1]


def test_returned_credits_cannot_exceed_negotiated_window():
    from makertiles.tx_manager import TxManager

    tx = TxManager(Mock(), Mock())
    tx.set_credits(10, 12)
    tx._credits -= 2
    tx.return_credits(0, 5)
    tx.return_credits(0, 1)
    assert tx._credits == 20


def test_write_accepts_a_full_packet_of_byte_fields():
    size = fp.MAX_PACKET_DATA_SIZE
    request = fp.Request(1, fp.Command.SENDING_FIELDS, 0, size, bytes(size))
    assert len(fp.request_to_packet(request)) == fp.MAX_PACKET_SIZE
    request.data += b"x"
    with pytest.raises(ValueError):
        fp.request_to_packet(request)



def test_rx_thread_stops_on_disconnect_but_not_timeout():
    from makertiles.rx_manager import RxManager

    connection = Mock()
    connection.read.side_effect = [[], None]
    RxManager(connection, Mock(), Mock(), Mock())._process_rx()
    assert connection.read.call_count == 2


def test_partial_discovery_retries_before_publishing_and_skips_unreadable_fields():
    from makertiles import board, board_manager

    manager = board_manager.BoardManager(Mock())
    manager.connected_nodes = [3]
    manager.send_get_connected_nodes_request = lambda event: event.set()

    def info(node, event):
        tile = manager.tiles[node]
        tile.name, tile.full_name, tile.num_fields = 'sensor', 'sensor_1', 3
        event.set()

    def descriptor(node, index, event):
        if index != 2 or complete:
            field = board.Field(index)
            field.name, field.span, field.start_field = f'f{index}', 1, index
            field.gettable = index != 1
            field.streaming = index == 2
            manager.tiles[node].fields[index] = field
        event.set()

    manager.send_get_tile_info_request = info
    manager.send_get_field_info_request = descriptor
    manager.send_get_fields_request = Mock(side_effect=lambda *args: args[-1].set())
    complete = False
    manager.update_connected_tiles()
    assert 3 not in manager.tiles
    assert not hasattr(manager.ui_tiles, 'sensor')
    manager.send_get_fields_request.assert_not_called()

    complete = True
    manager.update_connected_tiles()
    assert manager.ui_tiles.sensor.online
    assert manager.send_get_fields_request.call_count == 1
    assert manager.send_get_fields_request.call_args.args[:3] == (3, 0, 1)


def test_timed_out_reads_do_not_exhaust_slots_or_complete_new_reads():
    from makertiles import board_manager
    from threading import Event

    manager = board_manager.BoardManager(Mock(), max_requests=1)
    tx = manager.tx
    tx.set_credits(2, 1)
    manager.update_field_data_from_packet = Mock()

    def reserve():
        event = Event()
        request = manager.send_get_fields_request(7, 0, 1, event)
        with tx._cond:
            assert tx._can_send()
            assert tx._reserve() is request
        return request

    def reply(request_id):
        packet = bytearray(fp.RESP_DATA_START + 1)
        packet[fp.RESP_SRC_NODE] = 7
        packet[fp.RESP_REQUEST_ID] = request_id
        packet[fp.RESP_COMMAND] = fp.Command.SENDING_FIELDS.value
        packet[fp.RESP_NUM_FIELDS] = (1).to_bytes(2, 'little')
        manager.rx._process_rx_packet(packet)

    for _ in range(8):
        expired = reserve()
        tx.cancel_read(expired)
        assert tx._credits == 0
        tx.return_credits(0, 1)
    current = reserve()
    assert current.id != expired.id
    reply(expired.id)
    assert not current.response_event.is_set()
    manager.update_field_data_from_packet.assert_not_called()
    reply(current.id)
    assert current.response_event.is_set()
    assert not tx._outstanding
    reply(0)  # Unsolicited publication.
    assert manager.update_field_data_from_packet.call_count == 2

    queued = manager.send_get_fields_request(7, 0, 1, Event())
    tx.cancel_read(queued)
    assert not tx._pending
