from types import SimpleNamespace
from time import monotonic

import pytest


def test_deliberate_close_during_read_does_not_reclose():
    import logging
    pytest.importorskip('serial')
    from makertiles.connection import Connection

    connection = Connection()
    connection.set_logger(logging.getLogger('walk'))

    class Port:
        in_waiting = 0
        closed = False

        def read(self, size):
            connection.close()
            raise OSError("interrupted by close")

        def close(self):
            assert not self.closed
            self.closed = True

    port = connection.port = Port()
    assert connection.read() is None
    assert connection.port is None and port.closed


def test_text_after_reconnect_without_cached_values():
    import logging
    from makertiles import field_protocol as fp, ui_methods

    fields = {i: SimpleNamespace(name='', data=[0]) for i in range(6, 13)}
    fields[6] = SimpleNamespace(name='text', span=64, start_field=6, data=[0] * 64)
    sent = []
    screen = SimpleNamespace(_fields=fields, _logger=logging.getLogger('walk'),
                             _board=SimpleNamespace(id=1), _set_timeout=0,
                             _board_manager=SimpleNamespace(set_fields=lambda *a: sent.append(a)))
    ui_methods.draw_text(screen, 10, 8, 'WIRELESS WALK', 2, 0x4efc, 0x0843)
    encoded = fp.encode_field_data(fields[6].data, 64, fp.FIELD_DATA_TYPE_UTF8_CHAR, 1)
    assert encoded == b'WIRELESS WALK'.ljust(64, b'\x00')
    assert sent == [(1, 6, 70, 0)]


@pytest.mark.parametrize('options, capacity', [({}, 2048), ({'capacity': 2300}, 2300)])
def test_drain_requires_fresh_empty_reply(options, capacity):
    from makertiles.ui import UIBoard

    field = SimpleNamespace(name='cmd_space_remaining', span=1, start_field=10,
                            samples={0: (capacity, 0)})
    tile = SimpleNamespace(id=2, name='screen', online=True, fields={10: field})
    manager = SimpleNamespace(send_get_fields_request=lambda *args: args[-1].set())
    screen = UIBoard(manager, None, tile)
    with pytest.raises(ConnectionError):
        screen.wait_for_commands(**options)
    manager.send_get_fields_request = lambda *args: None
    with pytest.raises(TimeoutError):
        screen.read_fresh('cmd_space_remaining', timeout=0)
    replies = [2000, capacity]

    def respond(node, index, count, event):
        assert (node, index, count) == (2, 10, 1)
        field.samples[0] = (replies.pop(0), monotonic())
        event.set()

    manager.send_get_fields_request = respond
    screen.wait_for_commands(**options)
    assert not replies
