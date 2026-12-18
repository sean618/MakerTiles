"""MakerTiles Studio: print all Temperature tiles and update 320x240 Screens."""
from datetime import datetime
import math
import time

INTERVAL = 30
ROWS = 6
BG, WHITE, CYAN, AMBER = 0x0843, 0xffff, 0x4efc, 0xfe46


def boards(tiles, name):
    group = getattr(tiles, name, [])
    return sorted(group if isinstance(group, list) else [group], key=lambda b: b._board.id)


def reading(sensor, name):
    try:
        if sensor.online:
            value = sensor.read_fresh(name, timeout=.5)
            if math.isfinite(value):
                return f'{value:.2f}', None
    except (ConnectionError, TimeoutError, KeyError):
        pass
    except AttributeError:
        return '--', None  # Older Temperature boards have no humidity field.
    try:
        sample = sensor.cached(name)
    except AttributeError:
        sample = None
    if sample and math.isfinite(sample[0]):
        return f'{sample[0]:.2f}', int(sample[1])
    return '--', None


def track(tiles, known):
    # A wireless sensor can wake for just six seconds between reports. Retain
    # its descriptor and confirmed samples for two minutes after it vanishes.
    now = time.monotonic()
    for sensor in boards(tiles, 'temperatureSensor'):
        known[sensor._board.full_name] = (sensor, now)
    for key, (_, seen) in list(known.items()):
        if now - seen > 120:
            del known[key]


def collect(known, stamp):
    rows = []
    for sensor, _ in sorted(known.values(), key=lambda pair: pair[0]._board.id):
        node = sensor._board.id
        temp, t_age = reading(sensor, 'temperature')
        humidity, h_age = reading(sensor, 'humidity')
        ages = [age for age in (t_age, h_age) if age is not None]
        note = f' (cached, oldest {max(ages)}s)' if ages else ''
        if not sensor.online:
            note += ' (asleep)' if sensor.sleeping else ' (offline)'
        print(f'{stamp}  #{node}  {temp} °C  {humidity} %RH{note}', flush=True)
        rows.append((node, temp, humidity, bool(note)))
    if not rows:
        print(f'{stamp}  Waiting for Temperature tiles', flush=True)
    return rows


def display(screen, stamp, rows, page, pages):
    screen.resolution_scaling = 1
    screen.draw_rectangle(0, 0, 320, 240, BG)
    screen.draw_text(9, 6, f'{stamp}   {page + 1}/{pages}', 2, WHITE, BG)
    screen.draw_text(9, 34, 'ID    TEMP C    RH %', 2, CYAN, BG)
    if not rows:
        screen.draw_text(9, 90, 'Waiting for sensors', 2, WHITE, BG)
    for i, (node, temp, humidity, cached) in enumerate(rows):
        mark = '*' if cached else ' '
        text = f'#{node:<2}{mark} {temp:>7} {humidity:>7}'
        screen.draw_text(9, 62 + i * 26, text, 2, AMBER if cached else WHITE, BG)
    screen.draw_text(9, 222, '* cached or offline    -- unavailable', 1, AMBER, BG)
    screen.wait_for_commands()


def monitor(tiles):
    known = {}
    deadline = time.monotonic()
    while True:
        stamp = datetime.now().strftime('%H:%M:%S')
        track(tiles, known)
        rows = collect(known, stamp)
        pages = max(1, math.ceil(len(rows) / ROWS))
        for page in range(pages):
            for screen in boards(tiles, 'screen'):
                # Preview and older firmware may lack the drawing commands.
                if screen.online and 'text' in screen._field_names:
                    try:
                        display(screen, stamp, rows[page * ROWS:(page + 1) * ROWS], page, pages)
                    except (ConnectionError, TimeoutError, KeyError, AttributeError, ValueError) as exc:
                        print(f'Screen #{screen._board.id} unavailable: {exc}', flush=True)
            target = deadline + INTERVAL * (page + 1) / pages
            while time.monotonic() < target:
                time.sleep(max(0, min(1, target - time.monotonic())))
                track(tiles, known)
        deadline += INTERVAL


if __name__ == '__main__':
    monitor(tiles)  # Studio supplies the live tiles object.
