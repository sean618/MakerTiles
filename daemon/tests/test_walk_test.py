from types import SimpleNamespace

import pytest

from tools import walk_test as walk


def test_payload_and_calibration():
    assert len(walk.pixels(0)) == 80
    assert walk.pixels(0) != walk.pixels(1)
    meter = walk.Meter(0)
    assert meter.report(1)['state'] == 'waiting'
    for second in range(1, 7):
        for i in range(15):
            meter.frame(second + (i + 1) / 15)
        meter.samples.extend(range(1, 21))
        row = meter.report(second + 1)
    assert row['fps'] == 15 and row['kbps'] == 307.2
    assert row['percent'] == 100
    assert (row['median_ms'], row['p95_ms'], row['max_ms']) == (10.5, 19, 20)
    for i in range(6):
        meter.frame(7 + (i + 1) / 6)
    row = meter.report(8)
    assert row['percent'] == 40 and row['median_ms'] == ''
    assert walk.colour(row['percent']) == walk.RED
    assert row['stalls'] == 6 and row['severe'] == 0


def test_one_outage_across_multiple_intervals_and_recovery():
    meter = walk.Meter(0)
    meter.frame(.25)
    meter.report(1)
    for second in range(3, 35):
        row = meter.report(second)
        assert row['state'] == 'offline' and row['fps'] == 0
        assert row['stalls'] == row['severe'] == row['outages'] == 1
    assert len(meter.history) == len(dict(meter.history)) == 30
    meter.frame(34.5)
    row = meter.report(34.55)
    assert row['state'] == 'online' and row['outages'] == 1
    assert row['recovery_s'] == 34.25 and row['stalls'] == 1
    assert meter.report(36)['recovery_s'] == ''


def test_screen_layout():
    class Screen:
        def draw_rectangle(self, x, y, width, height, colour):
            assert 0 <= x < x + width <= 320 and 0 <= y < y + height <= 240

        def draw_text(self, x, y, text, size, colour, bg):
            assert len(text) < 64 and text.isascii()
            assert x + len(text) * 7 * size < 320 and y + 11 * size <= 240

    screen = Screen()
    walk.initialise(SimpleNamespace(ui_board=screen))
    assert (screen.pixel_window_width, screen.pixel_window_height) == (80, 16)
    meter = walk.Meter(0)
    for i in range(1, 40):
        meter.frame(i)
        row = meter.report(i)
        walk.dashboard(screen, row, meter.history)


def test_reconnect_with_missing_descriptors_retries_before_drawing():
    tile = SimpleNamespace(num_fields=26, fields=dict.fromkeys(range(25)))
    with pytest.raises(ConnectionError, match='Incomplete screen discovery'):
        walk.stream(tile, None)
