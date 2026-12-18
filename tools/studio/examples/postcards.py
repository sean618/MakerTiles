"""MakerTiles Studio animated gallery for 320 x 240 Screens. Press Stop to freeze a scene."""
import math
import random
import time

SCENE_SECONDS = 12
FPS = 10


class Canvas:
    """Compose a frame locally so moving objects leave no trails."""

    def __init__(self):
        self.rows = [[0] * 80 for _ in range(60)]

    def box(self, x, y, w, h, colour):
        for row in self.rows[y:y + h]:
            row[x:x + w] = [colour] * w

    def changes(self, previous):
        # Merge matching horizontal runs on consecutive rows.
        active = {}
        for y, row in enumerate(self.rows):
            old = previous.rows[y] if previous else [None] * 80
            current = {}
            x = 0
            while x < 80:
                if row[x] == old[x]:
                    x += 1
                    continue
                start = x
                colour = row[x]
                while x < 80 and row[x] == colour and row[x] != old[x]:
                    x += 1
                key = (start, x - start, colour)
                current[key] = active.pop(key, y)
            for (left, width, colour), top in active.items():
                yield left, top, width, y - top, colour
            active = current
        for (left, width, colour), top in active.items():
            yield left, top, width, 60 - top, colour

    def show(self, screen, previous):
        if previous is None:
            screen.resolution_scaling = 1
        pending = 0
        for x, y, w, h, colour in self.changes(previous):
            # Four LCD pixels per grid step, with RGB565 colours.
            rgb = ((colour >> 8) & 0xf800) | ((colour >> 5) & 0x7e0) | ((colour >> 3) & 31)
            screen.draw_rectangle(x * 4, y * 4, w * 4, h * 4, rgb)
            pending += 1
            if pending == 64:
                screen.wait_for_commands()
                pending = 0
        if pending:
            screen.wait_for_commands()

    def disc(self, x, y, radius, colour):
        for dy in range(-radius, radius + 1):
            dx = math.isqrt(radius * radius - dy * dy)
            self.box(x - dx, y + dy, 2 * dx + 1, 1, colour)


def afterglow(c, t):
    rng = random.Random(27)
    for i, colour in enumerate((0x35215e, 0x642872, 0xa73576, 0xe34c70, 0xff7655, 0xffaa60)):
        c.box(0, i * 7, 80, 7, colour)
    c.disc(49, 26, 13, 0xffec94)
    for y in (22, 25, 29, 34):
        c.box(36, y, 27, 1, 0xe34c70 if y < 28 else 0xff7655)

    # Two rows of towers, with the tallest buildings framing the sun.
    for colour in (0x632459, 0x201539):
        for x in range(0, 80, 5):
            h = rng.randint(4, 9 + abs(x - 49) // 3)
            c.box(x, 42 - h, 5, h, colour)
            if h > 12:
                c.box(x + 2, 38 - h, 1, 4, colour)
            if colour == 0x201539:
                for y in range(44 - h, 41, 3):
                    c.box(x + rng.choice((1, 3)), y, 1, 1, rng.choice((0xffbb62, 0xf85d89)))
    c.box(0, 42, 80, 18, 0x341e60)
    for _ in range(40):
        c.box(rng.randrange(74), rng.randrange(42, 60), rng.randint(2, 7), 1, 0x753078)
    for y in range(42, 60, 2):
        w = 62 - y
        c.box(49 - w // 2 + round(3 * math.sin(y + t * 3)), y, w, 1, 0xffae68 if y < 50 else 0xff5782)

    # A little sailing boat crossing the sun's reflection.
    x = 5 + round(69 * t / SCENE_SECONDS)
    y = 49 + round(math.sin(3 * t))
    for i in range(1, 6):
        c.box(x - i + 1, y - 6 + i, i, 1, 0xfff2be)
    c.box(x + 2, y - 3, 1, 3, 0xff8764)
    c.box(x + 3, y - 2, 1, 2, 0xff8764)
    c.box(x - 5, y, 11, 1, 0x140e31)
    c.box(x - 4, y + 1, 9, 1, 0x140e31)


def orbit(c, t):
    rng = random.Random(8)
    c.box(0, 0, 80, 60, 0x0c0b28)
    for i in range(74):
        x, y = rng.randrange(1, 79), rng.randrange(1, 59)
        if i % 10 == 0:
            c.box(x - 1, y, 3, 1, 0x7992ff)
            c.box(x, y - 1, 1, 3, 0x7992ff)
        c.box(x, y, 1, 1, 0xfff3cd)
    c.disc(68, 9, 4, 0xff9469)
    c.disc(70, 8, 4, 0x61235e)

    # Draw the far side of the tilted rings before the planet.
    for side in (-1, 1):
        for dx in range(-32, 33):
            y = 30 - dx // 3 + side * round(8 * math.sqrt(1 - (dx / 32) ** 2))
            c.box(40 + dx, y, 1, 3, 0xb258b4)
            c.box(40 + dx, y, 1, 1, 0xffdbac)
        # The moon disappears behind the planet on the far half of its orbit.
        angle = math.tau * t / 6
        if (math.sin(angle) < 0) == (side == -1):
            dx = round(33 * math.cos(angle))
            y = 30 - dx // 3 + round(15 * math.sin(angle))
            c.disc(40 + dx, y, 3, 0xb44992)
            c.disc(39 + dx, y - 1, 2, 0xff9366)
        if side == -1:
            c.disc(40, 30, 17, 0x36206c)
            c.disc(38, 28, 15, 0x385ac6)
            c.disc(36, 26, 12, 0x239fe1)
            c.disc(34, 23, 8, 0x46e6e6)
            c.box(30, 20, 5, 2, 0xdffff7)


def jellyfish(c, t):
    rng = random.Random(33)
    for i, colour in enumerate((0x006579, 0x00516c, 0x063e60, 0x09284f, 0x0e1840, 0x100f30)):
        c.box(0, i * 10, 80, 10, colour)
    for _ in range(48):
        c.box(rng.randrange(80), rng.randrange(60), 1, 1, 0x4696af)

    swimmers = ((14, 27, 1, 0x2bdad6, 0xacffed),
                (67, 14, 1, 0xff805f, 0xffde84),
                (41, 22, 2, 0xf560ae, 0xffc1dc))
    # Stagger the swimmers so only one changes per tick at the target FPS.
    tick = int(t * FPS)
    for offset, (x, y, s, rim, glow) in enumerate(swimmers):
        step = (tick + offset) // len(swimmers)
        phase = 1.5 * step * len(swimmers) / FPS + x
        y += round(2 * math.sin(phase))
        for arm in range(-4, 5, 2):
            for i in range(16 - abs(arm)):
                wave = round(1.3 * math.sin(i * .55 + arm - phase * .6))
                c.box(x + (arm + wave) * s, y + i * s, s, s, glow if arm % 4 else rim)
        for row, width in enumerate((3, 5, 6, 7, 7, 7)):
            c.box(x - width * s, y + (row - 6) * s, (2 * width + 1) * s, s, rim)
        for dx in range(-6, 7, 3):
            c.box(x + dx * s, y - s, 2 * s, 2 * s, glow)
        c.box(x - 3 * s, y - 5 * s, 4 * s, s, glow)
        c.box(x - 5 * s, y - 4 * s, 2 * s, s, glow)
        for dx in (-3, 3):
            c.box(x + dx * s, y - 3 * s, s, 2 * s, 0x201345)


def gallery(tiles):
    scenes = (afterglow, orbit, jellyfish)
    previous = {}
    started = None
    index = 0
    while True:
        now = time.monotonic()
        if started is not None and now - started >= SCENE_SECONDS:
            index = (index + 1) % len(scenes)
            started = None
        frame = Canvas()
        scenes[index](frame, now - started if started is not None else 0)
        screens = getattr(tiles, 'screen', [])
        if not isinstance(screens, list):
            screens = [screens]
        displayed = {}
        for screen in screens:
            if not screen.online or 'rectangle_draw' not in screen._field_names:
                continue
            try:
                frame.show(screen, previous.get(screen))
                displayed[screen] = frame
            except (ConnectionError, TimeoutError, KeyError) as exc:
                print(f'Screen unavailable: {exc}', flush=True)
        previous = displayed
        if not displayed:
            print('Waiting for a Screen tile with rectangle drawing', flush=True)
            started = None
            time.sleep(3)
            continue
        if started is None:
            print(scenes[index].__name__, flush=True)
            started = time.monotonic()
        # Skip missed frames on slower links instead of queuing stale motion.
        time.sleep(max(0, now + 1 / FPS - time.monotonic()))


if __name__ == '__main__':
    gallery(tiles)  # Studio supplies the live tiles object.
