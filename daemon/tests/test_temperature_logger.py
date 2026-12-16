from types import SimpleNamespace
from unittest.mock import Mock

import pytest

from tools import temperature_logger as logger


def test_persistent_policy():
    state = {'awake_timeout_seconds': 30, 'default_sleep_seconds': 0}
    writes = []

    class Battery:
        def read_fresh(self, name):
            return state[name]

        def __setattr__(self, name, value):
            writes.append((name, value))
            state[name] = value

    tile = SimpleNamespace(ui_board=Battery())
    logger.configure(tile, False)
    logger.configure(tile, False)
    assert writes == [('awake_timeout_seconds', 6), ('default_sleep_seconds', 54)]
    logger.configure(tile, True)
    assert writes[-1] == ('default_sleep_seconds', 0)


def test_unconfirmed_timeout_does_not_enable_sleep():
    tile = SimpleNamespace(ui_board=SimpleNamespace(read_fresh=lambda name: 30))
    with pytest.raises(ConnectionError):
        logger.configure(tile, False)
    assert not hasattr(tile.ui_board, 'default_sleep_seconds')


def test_uid_match_after_renumbering():
    tile = SimpleNamespace(name='battery', online=True, unique_id=12, num_fields=0, fields={})
    manager = SimpleNamespace(tiles={3: tile})
    assert logger.find(manager, 'battery', 11) is None
    manager.tiles = {1: tile}
    assert logger.find(manager, 'battery', 12) is tile


def test_old_csv_preserved(tmp_path):
    path = tmp_path / 'old.csv'
    path.write_text('utc,temperature_c\n')
    with path.open('a+') as output, pytest.raises(SystemExit):
        logger.run(None, output, 12, False)
    assert path.read_text() == 'utc,temperature_c\n'


@pytest.mark.parametrize('present, expected', [(None, 0), (True, 0), (False, None)])
def test_cycle(monkeypatch, present, expected):
    tiles = [SimpleNamespace(unique_id=i, ui_board=SimpleNamespace()) for i in range(3)]
    sensor, battery, screen = tiles
    battery.fields = {} if present is None else {1: SimpleNamespace(name='battery_present')}
    screen.ui_board = Mock()
    clock = [100.]
    monkeypatch.setattr(logger, 'monotonic', lambda: clock[0])
    monkeypatch.setattr(logger, 'sleep', lambda t: clock.__setitem__(0, clock[0] + t))
    values = dict(temperature=23.125, voltagemv=4200 if present is False else 3227,
                  battery_present=present, level=0, wake_count=1,
                  last_awake_ms=6250, currentma=142)
    sensor.ui_board.read_fresh = values.__getitem__
    battery.ui_board.read_fresh = values.__getitem__
    show = Mock()
    monkeypatch.setattr(logger, 'show', show)
    pipe = Mock()
    logger.cycle(pipe, tiles)
    show.assert_called_once_with(screen, 23.125, expected)
    assert clock[0] == 102
    assert set(vars(battery.ui_board)) == {'read_fresh'}
    screen.ui_board.wait_for_commands.assert_called_once_with()
    screen.ui_board.draw_rectangle.assert_called_once_with(0, 0, 320, 240, 0)
    row = dict(zip(logger.HEADER, pipe.send.call_args.args[0][2]))
    assert row['battery_percent'] == expected
    assert row['last_awake_ms'] == 6250 and row['currentma'] == 142
