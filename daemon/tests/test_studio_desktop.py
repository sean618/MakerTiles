from unittest.mock import Mock, call

import pytest

from tools.studio import ASSETS


@pytest.fixture
def desktop(monkeypatch):
    monkeypatch.syspath_prepend(str(ASSETS))
    import open_desktop
    return open_desktop


def test_desktop_waits_for_current_authenticated_link(desktop, tmp_path, monkeypatch):
    link = tmp_path / 'makertiles-studio.url'
    base = 'http://127.0.0.1:8765/#'
    token = 'a' * 32
    attempts = iter(['https://example.com/#' + token, base + 'b' * 32, base + token])
    monkeypatch.setattr(desktop.time, 'sleep', lambda _: link.write_text('Studio\n' + next(attempts) + '\n'))
    client = Mock()
    client.getresponse.side_effect = [Mock(status=403), Mock(status=200)]
    monkeypatch.setattr(desktop, 'HTTPConnection', Mock(return_value=client))
    assert desktop.wait_for_studio(link) == base + token
    assert client.request.call_count == 2
    assert client.request.call_args == call('POST', '/state', b'{}', {'Authorization': 'Bearer ' + token})
    assert client.close.call_count == 4


def test_desktop_times_out_when_service_is_unavailable(desktop, tmp_path):
    with pytest.raises(SystemExit, match='systemctl'):
        desktop.wait_for_studio(tmp_path / 'missing', timeout=0)
