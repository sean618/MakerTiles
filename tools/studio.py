"""MakerTiles Studio. Use --preview to run without USB hardware."""
import argparse
import codecs
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import mimetypes
import os
from pathlib import Path
import re
import secrets
import signal
import socket
import subprocess
import sys
import tempfile
import threading

ASSETS = Path(__file__).resolve().with_suffix('')
CODEMIRROR = ASSETS / 'node_modules' / 'codemirror'
STATIC = {
    '/': ASSETS / 'index.html',
    '/makertiles.png': ASSETS / 'makertiles.png',
    '/studio.css': ASSETS / 'studio.css',
    '/studio.js': ASSETS / 'studio.js',
    '/vendor/codemirror.css': CODEMIRROR / 'lib/codemirror.css',
    '/vendor/codemirror.js': CODEMIRROR / 'lib/codemirror.js',
    '/vendor/python.js': CODEMIRROR / 'mode/python/python.js',
    '/vendor/LICENSE': CODEMIRROR / 'LICENSE',
}
MAX_REQUEST = 512 * 1024
MAX_OUTPUT = 32000


def valid_name(name):
    return isinstance(name, str) and re.fullmatch(r'[a-zA-Z0-9_][a-zA-Z0-9_. -]{0,95}\.py', name)


class ScriptStore:
    """Keep filesystem operations separate from the worker lifecycle."""

    def __init__(self, folder):
        self.folder = folder
        self.lock = threading.Lock()

    def names(self):
        return sorted(p.name for p in self.folder.glob('*.py')
                      if valid_name(p.name) and not p.is_symlink() and p.is_file())

    def save(self, name, code, overwrite):
        path = self.folder / name
        with self.lock:
            if path.exists() and not overwrite:
                return {'exists': True}
            with tempfile.TemporaryDirectory(dir=self.folder) as staging:
                temp = Path(staging) / name
                temp.write_text(code, encoding='utf8')
                os.replace(temp, path)
        return {}

    def load(self, name):
        path = self.folder / name
        if path.is_symlink() or not path.is_file() or path.stat().st_size > MAX_REQUEST:
            raise ValueError('Script unavailable or too large')
        return path.read_text(encoding='utf8')


class Studio:
    def __init__(self, folder, preview, port=None):
        self.scripts = ScriptStore(folder)
        self.preview = preview
        self.port = port
        self.lock = threading.Lock()
        self.closed = threading.Event()
        self.process = None
        self.boards = None
        self.message = 'Connecting…'
        self.output = ''
        self.status = 'Ready'
        self.thread = threading.Thread(target=self.supervise, daemon=True)
        self.thread.start()

    def supervise(self):
        while not self.closed.is_set():
            # Only one worker may hold the serial port. Recreate the daemon and
            # its I/O threads after each script, stop or disconnect.
            parent, child = socket.socketpair()
            with parent, child:
                command = [sys.executable, '-u', str(ASSETS / 'worker.py'), str(child.fileno()),
                           'preview' if self.preview else 'usb', self.port or '']
                with subprocess.Popen(command, pass_fds=(child.fileno(),), start_new_session=True,
                                      stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT) as process:
                    child.close()
                    connected = self.monitor(process, parent)
            if not connected:
                self.closed.wait(3)

    def monitor(self, process, channel):
        with self.lock:
            self.process = process
            if self.closed.is_set():
                self.stop()
                return
        readers = [threading.Thread(target=self.read_output, args=(process,)),
                   threading.Thread(target=self.read_boards, args=(channel,))]
        for reader in readers:
            reader.start()
        result = process.wait()
        # A subprocess left behind by the script could keep stdout open.
        kill_group(process.pid)
        for reader in readers:
            reader.join()
        with self.lock:
            if self.status == 'Running':
                self.status = f'Exited ({result})' if result else 'Finished'
            elif self.status == 'Stopping':
                self.status = 'Stopped'
            connected = self.boards is not None
            if not connected:
                self.message = self.message.removesuffix(' · retrying') + ' · retrying'
            else:
                self.message = 'Reconnecting…'
            self.boards = self.process = None
            return connected

    def read_boards(self, channel):
        with channel.makefile(encoding='utf8') as stream:
            for line in stream:
                with self.lock:
                    self.boards = json.loads(line)
                    self.message = '' if self.boards else 'No boards connected. Waiting for USB…'

    def read_output(self, process):
        decoder = codecs.getincrementaldecoder('utf8')('replace')
        while True:
            chunk = process.stdout.read1(8192)
            content = decoder.decode(chunk, final=not chunk)
            with self.lock:
                if self.boards is None:
                    if content:
                        self.message = content.strip().split('\n')[-1]
                else:
                    self.output = (self.output + content)[-MAX_OUTPUT:]
            if not chunk:
                return

    def stop(self):
        if self.process:
            kill_group(self.process.pid)
            if self.status == 'Running':
                self.status = 'Stopping'

    def close(self):
        self.closed.set()
        with self.lock:
            self.stop()
        self.thread.join(3)

    def run(self, name, code):
        # Called under the state lock. Reject a second run before touching the
        # console or the one-shot worker, even if the boards just went offline.
        if self.status in ('Running', 'Stopping'):
            raise ValueError('Wait for the current script to finish')
        if self.boards is None or self.process.stdin.closed or self.process.poll() is not None:
            self.output = 'Studio is reconnecting. Wait for discovery, then press Run again.\n'
            return
        if not any(board['online'] for board in self.boards):
            self.output = ('All boards are asleep. Wake a board, then press Run again.\n'
                           if self.boards else
                           'No boards connected. Connect a MakerTiles board, then press Run again.\n')
            self.status = 'Ready'
            return

        request = json.dumps(dict(name=name, code=code), ensure_ascii=False).encode() + b'\n'
        try:
            self.process.stdin.write(request)
            self.process.stdin.close()
        except BrokenPipeError:
            self.output = 'Lost the connection to the worker. Reconnect and press Run again.\n'
            return
        self.output = ''
        self.status = 'Running'

    def action(self, action, data):
        name = data.get('name')
        code = data.get('code')
        if action in ('run', 'save', 'load') and not valid_name(name):
            raise ValueError('Use a simple .py filename starting with a letter, number or underscore.')
        if action in ('save', 'run') and not isinstance(code, str):
            raise ValueError('Missing Python code')
        if action == 'list':
            return self.scripts.names()
        if action == 'save':
            return self.scripts.save(name, code, data.get('overwrite') is True)
        if action == 'load':
            return self.scripts.load(name)
        with self.lock:
            if action == 'state':
                return dict(preview=self.preview, boards=self.boards, message=self.message,
                            output=self.output, status=self.status)
            if action == 'run':
                self.run(name, code)
            elif action == 'stop':
                if self.status == 'Running':
                    self.stop()
            elif action == 'clear':
                self.output = ''
            else:
                raise ValueError('Unknown action')
            return {}


def kill_group(pid):
    try:
        os.killpg(pid, signal.SIGKILL)
    except ProcessLookupError:
        pass


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def respond(self, content, mime='application/json', status=200):
        self.send_response(status)
        self.send_header('Content-Type', mime if mime.startswith('image/') else mime + '; charset=utf-8')
        self.send_header('Content-Length', str(len(content)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Security-Policy', "default-src 'self'; style-src 'self' 'unsafe-inline'; frame-ancestors 'none'")
        self.end_headers()
        self.wfile.write(content)

    def do_GET(self):
        asset = STATIC.get(self.path)
        if asset is None:
            return self.send_error(404)
        self.respond(asset.read_bytes(), mimetypes.guess_type(str(asset))[0] or 'text/plain')

    def do_POST(self):
        if not secrets.compare_digest(self.headers.get('Authorization', '').encode(),
                                      ('Bearer ' + self.server.token).encode()):
            return self.send_error(403)
        try:
            length = int(self.headers.get('Content-Length', '0'))
            if not 0 < length <= MAX_REQUEST:
                raise ValueError('Request must be between 1 byte and 512 KiB')
            data = json.loads(self.rfile.read(length))
            if not isinstance(data, dict):
                raise ValueError('Expected an object')
            result = self.server.studio.action(self.path.lstrip('/'), data)
        except (ValueError, OSError) as exc:
            return self.respond(json.dumps(str(exc)).encode(), status=400)
        self.respond(json.dumps(result).encode())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--open', action='store_true', help='Open a local browser')
    parser.add_argument('--preview', action='store_true')
    parser.add_argument('--port', help='USB serial port (default auto-detect)')
    parser.add_argument('--http-port', type=int, default=8765)
    parser.add_argument('--scripts', type=Path, default=Path.home() / 'MakerTilesScripts')
    args = parser.parse_args()
    if any(not path.is_file() for path in STATIC.values() if CODEMIRROR in path.parents):
        parser.error('Install CodeMirror from the repository root with: npm --prefix tools/studio ci')
    if not args.preview:
        import importlib.util
        if importlib.util.find_spec('serial') is None:
            parser.error('Hardware mode requires pyserial (python3-serial on Raspberry Pi OS)')
    args.scripts.mkdir(parents=True, exist_ok=True)
    with ThreadingHTTPServer(('127.0.0.1', args.http_port), Handler) as server:
        server.token = secrets.token_urlsafe(24)
        server.studio = Studio(args.scripts, args.preview, args.port)
        print('Keep this link private. Scripts run as your user.')
        url = f'http://127.0.0.1:{server.server_port}/#{server.token}'
        print(url, flush=True)
        if args.open:
            import webbrowser
            webbrowser.open(url)
        signal.signal(signal.SIGTERM, lambda *_: sys.exit())
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
        finally:
            server.studio.close()


if __name__ == '__main__':
    main()
