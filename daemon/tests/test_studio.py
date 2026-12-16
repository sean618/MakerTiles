from pathlib import Path
import time

import pytest

from tools.studio import Studio, MAX_OUTPUT


def wait_for(studio, status):
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        state = studio.action('state', {})
        if state['boards'] and state['status'] == status:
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
