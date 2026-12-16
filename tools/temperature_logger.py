"""Log one handheld Temp, Battery and Screen assembly through a USB tile."""
import argparse
import csv
from datetime import datetime, timezone
import logging
import math
import multiprocessing as mp
from pathlib import Path
import signal
from time import monotonic, sleep

from makertiles.board_manager import BoardManager

AWAKE = 6
ASLEEP = 54
DISPLAY = 2
HEADER = ('utc', 'temperature_c', 'battery_percent', 'battery_mv', 'wake_count',
          'sensor_uid', 'last_awake_ms', 'currentma', 'battery_uid')


def find(manager, name, uid=None):
    matches = [t for t in manager.tiles.values() if t.online and t.name == name
               and (uid is None or t.unique_id == uid)]
    if len(matches) > 1:
        raise ValueError(f'Multiple {name} tiles attached')
    if matches:
        tile = matches[0]
        if list(tile.fields) != list(range(tile.num_fields)):
            raise ConnectionError(f'Incomplete {name} descriptors')
        return tile


def configure(battery, disable):
    # Set the awake window before enabling the persistent sleep timer.
    # A tile already awake for six seconds can turn off immediately.
    settings = [('default_sleep_seconds', 0)] if disable else [
        ('awake_timeout_seconds', AWAKE), ('default_sleep_seconds', ASLEEP)]
    for name, value in settings:
        if battery.ui_board.read_fresh(name) != value:
            setattr(battery.ui_board, name, value)
            if battery.ui_board.read_fresh(name) != value:
                raise ConnectionError(f'Battery did not confirm {name}')


def discover(manager, pipe, uid, disable, identities):
    configured = None
    while True:
        battery = find(manager, 'battery', uid)
        if battery:
            key = (battery.unique_id, battery.epoch)
            if key != configured:
                configure(battery, disable)
                configured = key
                pipe.send(('configured', battery.unique_id))
                if disable:
                    return
            sensor = find(manager, 'temperatureSensor')
            screen = find(manager, 'screen')
            if sensor and screen:
                if identities and identities != (sensor.unique_id, screen.unique_id):
                    raise ValueError('Handheld changed. Restart to select the new tiles.')
                return sensor, battery, screen
        sleep(.2)
        if manager.update_connected_tiles() is None:
            raise ConnectionError('USB discovery failed')


def show(screen, temp, level):
    s = screen.ui_board
    bg, white, cyan = 0x0843, 0xffff, 0x4efc
    s.resolution_scaling = 1
    s.draw_rectangle(0, 0, 320, 240, bg)
    s.draw_text(20, 16, 'TEMPERATURE', 2, cyan, bg)
    s.draw_text(18, 55, f'{temp:.1f} C', 5, white, bg)
    s.draw_rectangle(20, 134, 280, 2, 0x3249)
    label = '--' if level is None else f'{level}%'
    tint = 0xfe46 if level is None or level <= 20 else 0x36d2
    s.draw_text(20, 154, 'BATTERY', 2, white, bg)
    s.draw_text(216, 146, label, 3, tint, bg)
    s.draw_rectangle(20, 198, 280, 12, 0x3249)
    if level:
        s.draw_rectangle(20, 198, round(2.8 * level), 12, tint)
    screen.ui_board.wait_for_commands()


def cycle(pipe, tiles):
    sensor, battery, screen = tiles
    temp = sensor.ui_board.read_fresh('temperature')
    if not math.isfinite(temp):
        raise ConnectionError('Temperature unavailable')
    stamp = datetime.now(timezone.utc).isoformat(timespec='milliseconds')
    mv = battery.ui_board.read_fresh('voltagemv')
    # Older tiles only expose voltage. Newer ones can reject an empty
    # socket even if the charger is holding it at a plausible voltage.
    present = 2000 <= mv <= 4500
    if present and any(f.name == 'battery_present' for f in battery.fields.values()):
        present = battery.ui_board.read_fresh('battery_present')
    level = battery.ui_board.read_fresh('level') if present else None
    if level is not None and not 0 <= level <= 100:
        level = None
    wakes = battery.ui_board.read_fresh('wake_count')
    previous = battery.ui_board.read_fresh('last_awake_ms')
    current = battery.ui_board.read_fresh('currentma')
    row = (stamp, f'{temp:.2f}', level, mv, wakes, hex(sensor.unique_id),
           previous, current, hex(battery.unique_id))
    pipe.send(('sample', (sensor.unique_id, screen.unique_id), row))
    show(screen, temp, level)
    sleep(DISPLAY)
    screen.ui_board.draw_rectangle(0, 0, 320, 240, 0)
    screen.ui_board.wait_for_commands()


def worker(pipe, port, uid, disable, identities):
    # A fresh daemon per wake discards outstanding request IDs and old routes.
    from makertiles.connection import Connection
    signal.signal(signal.SIGINT, signal.SIG_IGN)
    log = logging.getLogger('temperature')
    connection = Connection()
    connection.set_logger(log)
    try:
        if not connection.open_port(port):
            raise ConnectionError('USB port unavailable')
        manager = BoardManager(log, connection, max_requests=4)
        if manager.start() is None:
            raise ConnectionError('USB discovery failed')
        tiles = discover(manager, pipe, uid, disable, identities)
        if tiles:
            cycle(pipe, tiles)
            pipe.send(('done',))
    except (OSError, KeyError, AttributeError) as exc:
        pipe.send(('retry', str(exc) or 'Incomplete tile discovery'))
    except ValueError as exc:
        pipe.send(('fatal', str(exc)))
    finally:
        connection.close()
        pipe.close()


def run(port, output, uid, disable):
    ctx = mp.get_context('spawn')
    identities = None
    if not disable:
        output.seek(0)
        header = next(csv.reader(output), None)
        if header is not None and tuple(header) != HEADER:
            raise SystemExit('Different CSV layout. Choose a new --csv file.')
        output.seek(0, 2)
        writer = csv.writer(output)
        if header is None:
            writer.writerow(HEADER)
            output.flush()
    while True:
        receive, send = ctx.Pipe(duplex=False)
        process = ctx.Process(target=worker, args=(send, port, uid, disable, identities), daemon=True)
        process.start()
        send.close()
        deadline = monotonic() + 90
        sampled = False
        try:
            while receive.poll(max(0, deadline - monotonic())):
                msg = receive.recv()
                if msg[0] == 'configured':
                    uid = msg[1]
                    if disable:
                        print(f'Battery {uid:#x} automatic sleep disabled', flush=True)
                        return
                    print(f'Battery {uid:#x} verified {AWAKE}s awake / {ASLEEP}s asleep', flush=True)
                elif msg[0] == 'sample':
                    _, identities, row = msg
                    writer.writerow(row)
                    output.flush()
                    print(dict(zip(HEADER, row)), flush=True)
                    sampled = True
                    deadline = monotonic() + AWAKE
                elif msg[0] == 'done':
                    break
                elif msg[0] == 'fatal':
                    raise SystemExit(msg[1])
                else:
                    print(msg[1], flush=True)
                    break
            else:
                print('Timed out waiting for the handheld. Retrying.', flush=True)
        except EOFError:
            print('Connection closed. Retrying.', flush=True)
        finally:
            receive.close()
            process.join(1)
            if process.is_alive():
                process.terminate()
                process.join()
        # Start listening before the earliest expected rejoin. No PC timer
        # controls the rail, even if USB disconnects or the host suspends.
        sleep(ASLEEP - 10 if sampled else 1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', help='USB serial port (default: auto-detect)')
    parser.add_argument('--csv', type=Path, default=Path('temperature-auto.csv'))
    parser.add_argument('--battery-uid', type=lambda s: int(s, 0), required=True,
                        help='Battery hardware ID to configure, e.g. 0x3100474143500a')
    parser.add_argument('--disable-auto-sleep', action='store_true',
                        help='Wait for Battery, disable persistent cycling and exit')
    args = parser.parse_args()
    try:
        if args.disable_auto_sleep:
            run(args.port, None, args.battery_uid, True)
        else:
            print(f'Logging to {args.csv.resolve()}. Ctrl+C stops logging only.', flush=True)
            with args.csv.open('a+', newline='', encoding='utf-8') as output:
                run(args.port, output, args.battery_uid, False)
    except KeyboardInterrupt:
        print('Stopped.')


if __name__ == '__main__':
    main()
