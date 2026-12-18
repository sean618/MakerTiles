"""Share a board manager between the Studio inspector and one Python script."""
import json
import linecache
import logging
import math
import os
import socket
import sys
import threading
import time
import traceback

from makertiles.board_manager import BoardManager
from makertiles import field_protocol as fp


def numeric(value):
    if isinstance(value, bool):
        return int(value)
    if isinstance(value, (float, int)) and math.isfinite(value):
        return value
    return None


def inspect_field(tile, field, since, poll=True):
    """Take one confirmed reading. Never drain a stream or plot optimistic writes."""
    result = dict(name=field.name, value=None, units=field.units, writable=field.settable,
                  count=1, metric='', sample=None)
    if not field.gettable and not field.streaming:
        result.update(value='Write only', count=0)
        return result

    # Bound history memory and keep each array request within one data packet.
    count = min(field.span, fp.MAX_PACKET_DATA_SIZE // max(1, field.size))
    text = field.type in (fp.FIELD_DATA_TYPE_UTF8_CHAR, fp.FIELD_DATA_TYPE_UTF8_STRING)
    if text:
        result['metric'] = 'Text length (characters)'
    elif field.span > 1:
        result.update(count=count, value=f'Array [{field.span}]')
    if field.streaming:
        result['value'] = 'Stream'
    if not tile.online or not poll:
        return result

    try:
        if field.span == 1 and not field.streaming:
            values = [tile.ui_board.read_fresh(field.name, timeout=.25)]
        else:
            if not field.streaming:
                since = time.monotonic()
                done = threading.Event()
                manager = tile.ui_board._board_manager
                request = manager.send_get_fields_request(
                    tile.id, field.start_field, count, done)
                if not done.wait(.25):
                    if request is not None:
                        manager.tx.cancel_read(request)
                    raise TimeoutError
            values = []
            for index in range(count):
                value, when = field.samples.get(index, (None, -1))
                values.append(value if when >= since else None)
    except (ConnectionError, TimeoutError):
        result["unavailable"] = True
        return result

    if text:
        if all(isinstance(v, str) for v in values):
            string = ''.join(values).split('\0', 1)[0]
            result.update(sample=len(string), value=string or '—')
    elif field.type == fp.FIELD_DATA_TYPE_RAW:
        result['metric'] = 'Bytes'
        if values[0] is not None:
            result.update(value=f'{len(values[0])} bytes', sample=len(values[0]))
    elif field.span > 1:
        result['sample'] = [numeric(v) for v in values]
    elif values[0] is not None:
        value = values[0]
        result.update(sample=numeric(value), value=f'{value:.6g}' if isinstance(value, float) else str(value))
    return result


def snapshot(manager, since=0):
    boards = []
    for tile in manager.tiles.values():
        fields = []
        poll = True
        for field in tile.fields.values():
            reading = inspect_field(tile, field, since, poll)
            # A battery can sleep partway through a scan. Do not send all
            # remaining reads to that node before rechecking the topology.
            if reading.pop('unavailable', False):
                poll = False
            fields.append(reading)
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
        since = time.monotonic()
        while True:
            started = time.monotonic()
            if manager.update_connected_tiles() is None:
                raise ConnectionError('USB discovery failed')
            channel.sendall(json.dumps(snapshot(manager, since), allow_nan=False).encode() + b'\n')
            since = started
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
