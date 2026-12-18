from pathlib import Path
import time

import pytest

from tools.studio import Studio, MAX_OUTPUT


def wait_for(studio, status):
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        state = studio.action('state', {})
        if any(b['online'] for b in state['boards']) and state['status'] == status:
            return state
        time.sleep(.03)
    pytest.fail(str(state)[:500])


@pytest.fixture
def studio(tmp_path, monkeypatch):
    monkeypatch.setenv('PYTHONPATH', str(Path(__file__).resolve().parents[1] / 'src'))
    app = Studio(tmp_path, preview=True)
    try:
        yield app
    finally:
        app.close()
        assert not app.thread.is_alive()


def test_preview_runs_and_recovers(studio):
    state = wait_for(studio, 'Ready')
    assert state['preview']
    assert state['boards'][0]['fields'][0]['name'] == 'temperature'
    assert state['boards'][0]['fields'][0]['value']
    script = dict(name='test.py', code='print(tiles.battery.read_fresh("level"))')
    studio.action('run', script)
    assert wait_for(studio, 'Finished')['output'] == '86\n'
    studio.action('run', dict(script, code='raise RuntimeError("test")'))
    assert 'RuntimeError: test' in wait_for(studio, 'Exited (1)')['output']
    studio.action('run', dict(script, code='import time; time.sleep(60)'))
    with pytest.raises(ValueError):
        studio.action('run', script)
    studio.action('stop', {})
    wait_for(studio, 'Stopped')
    studio.action('run', dict(script, code=f'print("x" * {MAX_OUTPUT + 5000})'))
    assert len(wait_for(studio, 'Finished')['output']) == MAX_OUTPUT
    studio.action('clear', {})
    assert studio.action('state', {})['output'] == ''


def test_scripts(studio, tmp_path):
    script = dict(name='test.py', code='print("°C")')
    studio.action('save', script)
    assert studio.action('save', dict(script, code='')) == {'exists': True}
    assert studio.action('load', script) == script['code']
    studio.action('save', dict(script, code='updated', overwrite=True))
    assert studio.action('load', script) == 'updated'
    (tmp_path / 'link.py').symlink_to(tmp_path / 'test.py')
    assert studio.action('list', {}) == ['test.py']
    with pytest.raises(ValueError):
        studio.action('load', dict(name='link.py'))
    for name in ('../test.py', '/tmp/test.py', 'test', '.hidden.py'):
        with pytest.raises(ValueError):
            studio.action('save', dict(script, name=name))


def test_usb_wait_reports_empty_boards_then_starts_discovery(monkeypatch):
    from unittest.mock import Mock
    from tools.studio import ASSETS

    monkeypatch.syspath_prepend(str(ASSETS))
    import worker

    manager = Mock()
    manager.connection.open_port.side_effect = [ConnectionError('missing'), '/dev/ttyACM0']
    channel = Mock()
    monkeypatch.setattr(worker.time, 'sleep', lambda _: None)
    worker.start_usb(manager, '', channel)
    channel.sendall.assert_called_once_with(b'[]\n')
    manager.start.assert_called_once_with()


@pytest.mark.parametrize('boards, message', [
    ([], 'No boards connected'),
    ([{'online': False}], 'All boards are asleep'),
])
def test_run_requires_online_board_and_recovers(studio, boards, message):
    ready = wait_for(studio, 'Ready')
    script = dict(name='check.py', code='print("started")')
    # Supply the last inspector snapshot before dispatching a run.
    with studio.lock:
        studio.boards = boards
    studio.action('run', script)
    state = studio.action('state', {})
    assert state['status'] == 'Ready'
    assert message in state['output']
    assert 'Traceback' not in state['output']
    assert not studio.process.stdin.closed

    with studio.lock:
        studio.boards = ready['boards']
    studio.action('run', script)
    assert wait_for(studio, 'Finished')['output'] == 'started\n'


def test_script_traceback_only_shows_user_frames(studio):
    wait_for(studio, 'Ready')
    studio.action('run', dict(name='script.py', code='def divide():\n    return 1 / 0\ndivide()'))
    output = wait_for(studio, 'Exited (1)')['output']
    assert 'script.py' in output and 'return 1 / 0' in output
    assert 'ZeroDivisionError' in output and 'worker.py' not in output
    studio.action('run', dict(name='bad.py', code='if 1'))
    output = wait_for(studio, 'Exited (1)')['output']
    assert 'bad.py' in output and 'SyntaxError' in output and 'worker.py' not in output


def test_field_history_is_bounded_and_keeps_gaps_and_board_identity():
    from tools.studio import History

    history = History(limit=3)
    for sample in [1, 2, None, 4]:
        history.record([dict(key='sensor_A', online=True, fields=[dict(name='temp', sample=sample)]),
                        dict(key='sensor_B', online=True, fields=[dict(name='temp', sample=[0, 5])])])
    assert [v for _, v in history.series('sensor_A', 'temp', 0)] == [2, None, 4]
    assert [v for _, v in history.series('sensor_B', 'temp', 1)] == [5, 5, 5]
    with pytest.raises(ValueError):
        history.series('sensor_B', 'temp', -1)


def test_inspector_retains_readings_and_graph_until_same_board_returns():
    from tools.studio import History

    def sensor(key, node, value, online=True):
        field = dict(name='temp', value=str(value) if value is not None else None, sample=value)
        return dict(key=key, node=node, online=online, fields=[field])

    history = History(limit=5)
    history.record([sensor('A', 1, 20)])
    history.record([sensor('A', 1, None)])  # final read timed out
    history.record([sensor('A', 1, None, online=False)])
    sleeping = history.known['A']
    assert not sleeping['online'] and not sleeping['disconnected']
    assert sleeping['fields'][0]['value'] == '20'
    frozen = history.series('A', 'temp', 0)
    assert [v for _, v in frozen] == [20, None]

    history.record([])  # worker exited
    for _ in range(10):
        history.record([sensor('B', 1, 30)])
    lost = history.known['A']
    assert not lost['online'] and lost['disconnected']
    assert lost['fields'][0]['value'] == '20'
    assert history.series('A', 'temp', 0) == frozen

    history.record([sensor('A', 7, 21), sensor('B', 1, 31)])
    assert list(history.known) == ['A', 'B']
    assert history.known['A']['online'] and history.known['A']['node'] == 7
    assert history.known['A']['fields'][0]['value'] == '21'
    assert history.series('A', 'temp', 0)[-1][1] == 21
    history.record([])
    history.record([sensor('A', 7, 22)])
    assert [v for _, v in history.series('A', 'temp', 0)[-3:]] == [21, None, 22]


def test_climate_example_and_live_history(studio):
    from tools.studio import ASSETS

    board = wait_for(studio, 'Ready')['boards'][0]
    code = (ASSETS / 'examples/climate.py').read_text()
    studio.action('run', dict(name='climate.py', code=code))
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        output = studio.action('state', {})['output']
        if '%RH' in output:
            break
        time.sleep(.05)
    assert '#1' in output and '°C' in output and '%RH' in output
    history = studio.action('history', dict(board=board['key'], field='temperature'))
    assert 20 < history[-1][1] < 25
    studio.action('stop', {})
    wait_for(studio, 'Stopped')


def test_climate_displays_multiple_sensors_including_sleeping_and_older_boards(monkeypatch):
    from types import SimpleNamespace
    from unittest.mock import Mock
    from tools.studio import ASSETS

    monkeypatch.syspath_prepend(str(ASSETS / 'examples'))
    import climate

    awake = Mock(online=True, _board=SimpleNamespace(id=4))
    awake.read_fresh.side_effect = [22.25, 68.45]
    sleeping = Mock(online=False, sleeping=True, _board=SimpleNamespace(id=1))
    sleeping.cached.side_effect = [(19, 14), (54, 14)]
    older = Mock(online=True, _board=SimpleNamespace(id=7))
    older.read_fresh.side_effect = [18, AttributeError()]
    known = {}
    for sensor in (awake, sleeping, older):
        sensor._board.full_name = f'sensor_{sensor._board.id}'
    climate.track(SimpleNamespace(temperatureSensor=[awake, sleeping, older]), known)
    climate.track(SimpleNamespace(temperatureSensor=[awake, older]), known)
    rows = climate.collect(known, '09:45:12')
    assert rows == [(1, '19.00', '54.00', True), (4, '22.25', '68.45', False),
                    (7, '18.00', '--', False)]
    screen = Mock()
    climate.display(screen, '09:45:12', rows, 0, 1)
    screen.wait_for_commands.assert_called_once()
    for call in screen.draw_text.call_args_list:
        x, y, text, size, *_ = call.args
        assert x + len(text) * size * 7 < 320 and y + size * 11 <= 240


def test_tile_settings(studio, tmp_path):
    from tools.studio import ScriptStore, TileSettings

    boards = wait_for(studio, 'Ready')['boards']
    sensor = boards[0]['key']
    radio = next(b['key'] for b in boards if b['name'] == 'wireless')
    request = dict(board=sensor, label='  Greenhouse 🌱 ', wireless=radio)
    studio.action('tile', request)
    expected = {sensor: dict(label='Greenhouse 🌱', wireless=radio)}
    assert studio.action('state', {})['settings'] == expected
    assert studio.action('list', {}) == []
    assert TileSettings(ScriptStore(tmp_path), preview=False).entries == {}
    restored = TileSettings(ScriptStore(tmp_path), preview=True)
    assert restored.entries == expected
    # Reassigned nodes and an absent radio must not lose the assignment.
    restored.update([dict(boards[0], node=21)], sensor, 'Outside', radio)
    assert restored.entries[sensor]['wireless'] == radio
    for invalid in [dict(board='absent'), dict(label='a' * 49), dict(label='a\nb'),
                    dict(wireless=sensor), dict(board=radio), dict(wireless='unknown')]:
        with pytest.raises(ValueError):
            studio.action('tile', dict(request, **invalid))
    assert studio.action('state', {})['settings'] == expected
    studio.action('tile', dict(request, label='', wireless=''))
    assert TileSettings(ScriptStore(tmp_path), preview=True).entries == {}
