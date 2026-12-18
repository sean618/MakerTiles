"""Simulated boards and field readings for Studio's --preview mode."""
import logging
import math
import time

from makertiles.board import Board, Field
from makertiles.board_manager import BoardManager


class PreviewBoardManager(BoardManager):
    """Exercise the normal UIBoard descriptors without opening a serial port."""

    def __init__(self):
        super().__init__(logging.getLogger('preview'))
        self.started = time.monotonic()
        for node, (name, values) in enumerate([
            ('temperatureSensor', [('temperature', 22.4, 'degC'), ('humidity', 48.2, '%RH'),
                                   ('sample_count', 1248, ''), ('sensor_errors', 0, '')]),
            ('battery', [('level', 86, '%'), ('voltagemv', 4060, 'mV'),
                         ('currentma', 128, 'mA'), ('wake_count', 12, '')]),
            ('screen', [('resolution_scaling', 1, ''), ('pixel_window_width', 320, 'px'),
                        ('pixel_window_height', 240, 'px')]),
            ('wireless', [('assert_count', 0, '')]),
        ], 1):
            tile = Board(node, self.logger)
            tile.name, tile.full_name = name, f'{name}_demo{node}'
            self.tiles[node] = tile
            for index, (key, value, units) in enumerate(values):
                field = Field(index)
                field.name, field.units = key, units
                field.span, field.start_field = 1, index
                field.streaming, field.gettable = False, True
                field.settable = name == 'screen'
                field.data = [value]
                tile.fields[index] = field
        self._create_ui_tiles(self.tiles)

    def update_connected_tiles(self):
        return self.ui_tiles

    def send_get_fields_request(self, dst_node, field_index, num_fields, response_event=None):
        field = self.tiles[dst_node].fields[field_index]
        elapsed = time.monotonic() - self.started
        values = {'temperature': round(22.4 + .6 * math.sin(elapsed / 10), 2),
                  'humidity': round(48 + math.cos(elapsed / 8), 1),
                  'sample_count': 1248 + int(elapsed)}
        field.data[0] = values.get(field.name, field.data[0])
        field.samples[0] = (field.data[0], time.monotonic())
        if response_event:
            response_event.set()

    def set_fields(self, dst_node, field_index, num_fields, wait_time=0):
        if not self.tiles[dst_node].fields[field_index].settable:
            raise AttributeError('Read-only preview field')
