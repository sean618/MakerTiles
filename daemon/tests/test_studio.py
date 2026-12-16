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
