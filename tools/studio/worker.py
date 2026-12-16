"""Share a board manager between the Studio inspector and one Python script."""
import json
import linecache
import logging
import os
import socket
import sys
import threading
import time
import traceback

from makertiles.board_manager import BoardManager


def snapshot(manager):
    boards = []
    for tile in manager.tiles.values():
        fields = []
        for field in tile.fields.values():
            value = None
            if field.streaming:
                value = 'Stream'
            elif field.span != 1:
                value = f'Array [{field.span}]'
            elif not field.gettable:
                value = 'Write only'
            elif tile.online:
                try:
                    sample = tile.ui_board.read_fresh(field.name, timeout=.25)
                    value = f'{sample:.6g}' if isinstance(sample, float) else str(sample)
                except (ConnectionError, TimeoutError):
                    pass
            fields.append(dict(name=field.name, value=value, units=field.units,
                               writable=field.settable))
        boards.append(dict(name=tile.name, key=tile.full_name, node=tile.id,
                           online=tile.online, fields=fields))
    return boards


def start_usb(manager, port, channel):
    # An empty snapshot lets Studio report missing hardware while discovery retries.
    while True:
        try:
            opened = manager.connection.open_port(port or None)
        except ConnectionError:
            channel.sendall(b'[]\n')
            time.sleep(3)
            continue
        if not opened:
            raise ConnectionError('Cannot open USB port')
        break
    if manager.start() is None:
        raise ConnectionError('USB discovery failed')


def inspect_boards(manager, channel, port):
    try:
        if manager.connection is not None:
            start_usb(manager, port, channel)
        while True:
            if manager.update_connected_tiles() is None:
                raise ConnectionError('USB discovery failed')
            channel.sendall(json.dumps(snapshot(manager)).encode() + b'\n')
            time.sleep(1)
    except (ConnectionError, ValueError) as exc:
        print(f'Board connection failed: {exc}', file=sys.stderr, flush=True)
        os._exit(2)
    except Exception:
        traceback.print_exc()
        # Discard the daemon's threads and outstanding USB requests together.
        os._exit(2)


def run_script(request, tiles):
    name, code = request['name'], request['code']
    sys.argv = [name]
    linecache.cache[name] = (len(code), None, code.splitlines(True), name)
    try:
        exec(compile(code, name, 'exec'), {'__name__': '__main__', '__file__': name,
                                          'tiles': tiles})
    except Exception as exc:
        # Keep the user's traceback, including the original source line, without
        # the worker's launch and exec frames.
        traceback.print_exception(type(exc), exc, exc.__traceback__.tb_next)
        raise SystemExit(1) from None


def main():
    fd, mode, port = sys.argv[1:]
    channel = socket.socket(fileno=int(fd))
    if mode == 'preview':
        from preview import PreviewBoardManager
        manager = PreviewBoardManager()
    else:
        from makertiles.connection import Connection
        logger = logging.getLogger('studio')
        connection = Connection()
        connection.set_logger(logger)
        manager = BoardManager(logger, connection, max_requests=4)
    threading.Thread(target=inspect_boards, args=(manager, channel, port), daemon=True).start()
    request = json.loads(sys.stdin.buffer.readline())
    run_script(request, manager.ui_tiles)


if __name__ == '__main__':
    main()
