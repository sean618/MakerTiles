"""Open the current Studio session from Raspberry Pi desktop autostart."""
from http.client import HTTPConnection, HTTPException
import os
from pathlib import Path
import re
import time


def wait_for_studio(link, timeout=60):
    # The desktop and the user's systemd manager can start in either order.
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        client = HTTPConnection('127.0.0.1', 8765, timeout=2)
        try:
            lines = link.read_text().splitlines()
            url = lines[-1] if lines else ''
            match = re.fullmatch(r'http://127\.0\.0\.1:8765/#([A-Za-z0-9_-]{32})', url)
            if match:
                client.request('POST', '/state', b'{}',
                               {'Authorization': 'Bearer ' + match[1]})
                if client.getresponse().status == 200:
                    return url
        except (OSError, HTTPException):
            pass
        finally:
            client.close()
        time.sleep(.5)
    raise SystemExit('Studio did not become ready. Check systemctl --user status makertiles-studio.')


def main():
    runtime = Path(os.environ['XDG_RUNTIME_DIR'])
    url = wait_for_studio(runtime / 'makertiles-studio.url')
    # Only a private local file path appears in Chromium's process arguments.
    os.umask(0o077)
    page = runtime / 'makertiles-studio.html'
    page.write_text(f'<!doctype html><script>location.replace("{url}")</script>')
    profile = Path.home() / '.local/share/makertiles-studio/browser'
    # Auto-login cannot unlock a desktop keyring. Keep this local app in its
    # own profile and avoid starting a keyring wizard on a fresh desktop.
    os.execlp('chromium', 'chromium', '--no-first-run', '--no-default-browser-check',
              '--disable-background-networking', '--disable-sync', '--password-store=basic',
              '--start-maximized',
              f'--user-data-dir={profile}', f'--app={page.as_uri()}')


if __name__ == '__main__':
    main()
