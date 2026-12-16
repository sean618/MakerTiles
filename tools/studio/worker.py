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


def connect(port):
    from makertiles.connection import Connection
    logger = logging.getLogger('studio')
    connection = Connection()
    connection.set_logger(logger)
    if not connection.open_port(port or None):
        raise ConnectionError('Cannot open USB port')
    manager = BoardManager(logger, connection, max_requests=4)
    if manager.start() is None:
        raise ConnectionError('USB discovery failed')
    return manager


def inspect_boards(manager, channel):
    while True:
        try:
            if manager.update_connected_tiles() is None:
                raise ConnectionError('USB discovery failed')
            channel.sendall(json.dumps(snapshot(manager)).encode() + b'\n')
        except Exception:
            traceback.print_exc()
            # Discard the daemon's threads and outstanding USB requests together.
            os._exit(2)
        time.sleep(1)


def main():
    fd, mode, port = sys.argv[1:]
    channel = socket.socket(fileno=int(fd))
    if mode == 'preview':
        from preview import PreviewBoardManager
        manager = PreviewBoardManager()
    else:
        manager = connect(port)
    threading.Thread(target=inspect_boards, args=(manager, channel), daemon=True).start()
    request = json.loads(sys.stdin.buffer.readline())
    name, code = request['name'], request['code']
    sys.argv = [name]
    linecache.cache[name] = (len(code), None, code.splitlines(True), name)
    exec(compile(code, name, 'exec'), {'__name__': '__main__', '__file__': name,
                                      'tiles': manager.ui_tiles})


if __name__ == '__main__':
    main()
