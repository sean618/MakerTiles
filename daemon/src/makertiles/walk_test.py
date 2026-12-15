"""Measure end-to-end MakerTiles screen performance while walking around."""
import argparse
import csv
from datetime import datetime, timezone
import logging
import math
import multiprocessing as mp
import signal
from pathlib import Path
from statistics import median
import threading
from time import monotonic, sleep

from .board_manager import BoardManager

WIDTH, HEIGHT = 80, 16
FRAME_BITS = WIDTH * HEIGHT * 16
QUEUE_EMPTY = 2300  # bytes on the 320x240 screen
TIMEOUT = 2.0
BG, TRACK, WHITE, CYAN = 0x0843, 0x1927, 0xFFFF, 0x4EFC
GREEN, AMBER, RED = 0x36D2, 0xFE46, 0xFAAA


def colour(percent):
    return GREEN if percent >= 80 else AMBER if percent >= 50 else RED


def pixels(frame):
    """A bright moving stripe with a trailing gradient, one RGB565 row."""
    trail = (WHITE, WHITE, CYAN, CYAN, 0x2535, 0x1B51, 0x122B)
    return [(trail[d] if d < len(trail) else TRACK)
            for d in ((frame * 3 - x) % WIDTH for x in range(WIDTH))]


def read_space(manager, tile, field, deadline):
    # UI reads can return a cached value on timeout. Require both completion
    # of this request and a sample decoded after it started.
    done = threading.Event()
    start = monotonic()
    manager.send_get_fields_request(tile.id, field.start_field, 1, done)
    if not done.wait(max(0, deadline - monotonic())):
        raise TimeoutError("screen read timed out")
    value, when = field.samples.get(0, (None, -1))
    if when < start:
        raise ConnectionError("missing fresh queue sample")
    return value, (monotonic() - start) * 1000


def drain(manager, tile, field):
    deadline = monotonic() + TIMEOUT
    while read_space(manager, tile, field, deadline)[0] != QUEUE_EMPTY:
        if monotonic() >= deadline:
            raise TimeoutError("screen queue did not drain")
        sleep(.002)


def initialise(tile):
    s = tile.ui_board
    s.stop_pixel_streaming = True
    s.resolution_scaling = 1
    s.draw_rectangle(0, 0, 320, 240, BG)
    s.draw_text(10, 8, 'WIRELESS WALK', 2, CYAN, BG)
    s.draw_text(10, 38, '----', 4, WHITE, BG)
    s.draw_text(132, 54, 'FPS', 2, WHITE, BG)
    s.draw_text(10, 190, 'FPS HISTORY                      30 SEC', 1, CYAN, BG)
    s.pixel_window_x, s.pixel_window_y = 230, 10
    s.pixel_window_width, s.pixel_window_height = WIDTH, HEIGHT


def dashboard(s, row, history):
    pct = row['percent']
    tint = colour(pct) if pct != '' else CYAN
    label = f"{min(999, pct):3d}%" if pct != '' else 'CAL '
    s.draw_text(10, 38, f"{min(99.9, row['fps']):4.1f}", 4, tint, BG)
    s.draw_text(220, 44, label, 3, tint, BG)
    fill = min(300, 3 * pct) if pct != '' else 0
    if fill:
        s.draw_rectangle(10, 86, fill, 6, tint)
    if fill < 300:
        s.draw_rectangle(10 + fill, 86, 300 - fill, 6, TRACK)

    def ms(key):
        value = row[key]
        return f'{min(9999, round(value)):4d}' if value != '' else '  --'
    lines = [f"{row['kbps']:3.0f} kbps   RTT {ms('median_ms')}ms",
             f"P95 {ms('p95_ms')}   MAX {ms('max_ms')}ms",
             f"STALL {min(9999, row['stalls']):4d}  LOST {min(9999, row['outages']):4d}"]
    for i, line in enumerate(lines):
        s.draw_text(10, 100 + i * 29, line, 2, WHITE, BG)
    # A sweep graph avoids retransmitting thirty drawing commands per second.
    # Restore the whole history on reconnection.
    for index, level in history:
        x = 10 + index * 10
        s.draw_rectangle(x, 205, 10, 26, TRACK)
        if level != '':
            h = min(26, max(2, round(level * .23)))
            s.draw_rectangle(x, 231 - h, 8, h, colour(level))
    s.draw_rectangle(10, 233, 300, 2, BG)
    s.draw_rectangle(10 + history[-1][0] * 10, 233, 8, 2, WHITE)


def stream(manager, tile, pipe):
    # Discovery can time out partway through a weak-link reconnect. Never
    # draw with incomplete or out-of-order field descriptions.
    if list(tile.fields) != list(range(tile.num_fields)):
        raise ConnectionError('Incomplete screen discovery, requesting fresh descriptors')
    fields = {f.name: f for f in tile.fields.values()}
    field = fields['cmd_space_remaining']
    if fields['pixel_data_stream'].span != WIDTH or fields['text'].span != 64:
        raise ValueError("expected 80-pixel stream and 64-character text fields")
    s = tile.ui_board
    initialise(tile)
    drain(manager, tile, field)
    pipe.send(('ready', tile.unique_id))
    frame = 0
    probe_at = 0
    while True:
        if pipe.poll():
            update = pipe.recv()
            if update is None:
                return
            dashboard(s, *update)
        row = pixels(frame)
        s.start_pixel_streaming = True
        for _ in range(HEIGHT):
            s.pixel_data_stream[:WIDTH] = row
        s.stop_pixel_streaming = True
        drain(manager, tile, field)
        frame += 1
        pipe.send(('frame', monotonic()))
        if monotonic() >= probe_at:
            _, latency = read_space(manager, tile, field, monotonic() + TIMEOUT)
            pipe.send(('probe', latency))
            probe_at = monotonic() + .15


def worker(pipe, port, uid):
    # Scope the daemon's background threads and outstanding request IDs to
    # one connection. A blocked discovery or exhausted credits cannot stop CSV.
    try:
        from .connection import Connection
    except ImportError as exc:
        pipe.send(('fatal', f'Cannot load the serial driver ({exc}). Install pyserial.'))
        return
    signal.signal(signal.SIGINT, signal.SIG_IGN)
    log = logging.getLogger('walk')
    connection = Connection()
    connection.set_logger(log)
    try:
        if not connection.open_port(port):
            raise ConnectionError('USB unavailable')
        manager = BoardManager(log, connection)
        if manager.start() is None:
            raise ConnectionError('USB discovery failed')
        while True:
            screens = [t for t in manager.tiles.values() if t.online and t.name == 'screen'
                       and (uid is None or t.unique_id == uid)]
            if len(screens) > 1:
                pipe.send(('fatal', 'Multiple screens. Specify --uid from ' +
                           ', '.join(hex(t.unique_id) for t in screens)))
                return
            if screens:
                stream(manager, screens[0], pipe)
                return
            online = tuple(f'{t.name} {t.unique_id:#x}' for t in manager.tiles.values() if t.online)
            pipe.send(('waiting', online))
            sleep(.5)
            if manager.update_connected_tiles() is None:
                raise ConnectionError('USB discovery timed out')
    except (KeyError, OSError) as exc:
        pipe.send(('retry', str(exc)))
    except Exception as exc:
        pipe.send(('fatal', repr(exc)))
    finally:
        connection.close()


class Meter:
    def __init__(self, now):
        self.start = self.previous = now
        self.last = self.baseline = None
        self.first = None
        self.frames = self.stalls = self.severe = self.outages = 0
        self.samples, self.calibration = [], []
        self.recovery = ''
        self.lost = False
        self.history = []
        self.column = 0

    def check_gap(self, now):
        if self.last is not None and not self.lost and now - self.last >= TIMEOUT:
            self.lost = True
            self.outages += 1

    def frame(self, now):
        self.check_gap(now)
        if self.last is not None:
            gap = now - self.last
            self.stalls += gap >= .1
            self.severe += gap >= .5
            if self.lost:
                self.recovery = round(gap, 3)
        else:
            self.first = now
        self.lost = False
        self.last = now
        self.frames += 1

    def report(self, now):
        self.check_gap(now)
        elapsed = now - self.previous
        fps = self.frames / elapsed
        # Exclude the partial first second and all outage/recovery intervals.
        if (not self.baseline and self.frames and self.first <= self.previous
                and not self.lost and self.recovery == ''):
            self.calibration.append(fps)
            if len(self.calibration) == 5:
                self.baseline = median(self.calibration)
        pct = round(100 * fps / self.baseline) if self.baseline else ''
        if self.last is not None:
            self.history.append((self.column, pct))
            self.column = (self.column + 1) % 30
            self.history = self.history[-30:]
        samples = sorted(self.samples)
        gap = now - self.last if self.last is not None else 0
        result = dict(elapsed_s=round(now - self.start, 3),
                      state=('waiting' if self.last is None else 'offline' if self.lost
                             else 'stalled' if gap >= .5 else 'online'),
                      frames=self.frames, fps=round(fps, 2), kbps=round(fps * FRAME_BITS / 1000, 1),
                      baseline_fps=round(self.baseline, 2) if self.baseline else '', percent=pct,
                      probes=len(samples), median_ms=round(median(samples), 2) if samples else '',
                      p95_ms=round(samples[math.ceil(.95 * len(samples)) - 1], 2) if samples else '',
                      max_ms=round(samples[-1], 2) if samples else '',
                      stalls=self.stalls + int(gap >= .1), severe=self.severe + int(gap >= .5),
                      outages=self.outages, gap_s=round(gap, 3), recovery_s=self.recovery)
        self.previous, self.frames, self.recovery = now, 0, ''
        self.samples.clear()
        return result


def run(args, output):
    context = mp.get_context('spawn')
    meter = Meter(monotonic())
    uid = args.uid
    writer = None
    while True:
        pipe, child = context.Pipe()
        proc = context.Process(target=worker, args=(child, args.port, uid), daemon=True)
        proc.start()
        child.close()
        visible = None
        ready = False
        restore = True
        watchdog = monotonic() + 12
        try:
            while True:
                if pipe.poll(.05):
                    kind, value = pipe.recv()
                    if kind == 'fatal':
                        raise SystemExit(value)
                    if kind == 'retry':
                        print('Retrying:', value, flush=True)
                        sleep(.5)
                        break
                    if kind == 'waiting' and visible != value:
                        visible = value
                        print('Waiting for screen. Online tiles:', ', '.join(visible) or 'none', flush=True)
                    if kind == 'ready':
                        uid, ready = value, True
                        print(f'Screen {uid:#x} connected', flush=True)
                    if kind == 'frame':
                        meter.frame(value)
                    if kind == 'probe':
                        meter.samples.append(value)
                    watchdog = monotonic() + (TIMEOUT + .5 if ready else 12)
                now = monotonic()
                if now - meter.previous >= 1:
                    row = meter.report(now)
                    record = dict(utc=datetime.now(timezone.utc).isoformat(),
                                  screen_uid=hex(uid) if uid else '', **row)
                    if writer is None:
                        writer = csv.DictWriter(output, fieldnames=list(record))
                        writer.writeheader()
                    writer.writerow(record)
                    output.flush()
                    print(f"{row['elapsed_s']:6.1f}s  {row['state']:7}  {row['fps']:5.1f} fps  "
                          f"{row['kbps']:5.1f} kbps  RTT {row['median_ms'] or '--'} ms  "
                          f"stalls {row['stalls']}  outages {row['outages']}", flush=True)
                    if ready and row['frames']:
                        pipe.send((row, meter.history if restore else meter.history[-1:]))
                        restore = False
                if args.duration and now - meter.start >= args.duration:
                    return
                if now >= watchdog:
                    print('Discovery or transfer stalled, reopening USB', flush=True)
                    break
        except (EOFError, BrokenPipeError, ConnectionResetError):
            pass
        finally:
            if ready and proc.is_alive():
                try:
                    pipe.send(None)  # stop between frames
                except OSError:
                    pass
                proc.join(.4)
            pipe.close()
            if proc.is_alive():
                proc.terminate()
            proc.join()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', help='USB serial device (default auto-detect)')
    parser.add_argument('--uid', type=lambda x: int(x, 0), help='screen UID, e.g. 0x48001c58315008')
    parser.add_argument('--csv', type=Path, help='new log filename (default walk-<timestamp>.csv)',
                        default=Path(datetime.now().strftime('walk-%Y%m%d-%H%M%S.csv')))
    parser.add_argument('--duration', type=int, help='stop after this many seconds including discovery')
    args = parser.parse_args()
    if args.duration is not None and args.duration <= 0:
        parser.error('--duration must be positive')
    print(f'Logging to {args.csv.resolve()}\nStay close until CAL changes to a percentage. Ctrl+C stops.', flush=True)
    try:
        with args.csv.open('x', newline='') as output:
            run(args, output)
    except FileExistsError:
        parser.error('CSV already exists, choose a new filename')
    except KeyboardInterrupt:
        print('Walk test stopped.')


if __name__ == '__main__':
    main()
