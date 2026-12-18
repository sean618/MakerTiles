'''
Copyright © 2024 - 2025 Sean Bremner. All rights reserved.>>
'''

import threading
import logging
import time

from . import board
# from .field_protocol import MAX_PACKET_SIZE, MAX_NODES, MASTER_NODE_ID, Command, FieldDataType, uuid_to_alphanumeric
from . import field_protocol
from . import tx_manager
from . import rx_manager
from . import ui

class BoardManager:
    def __init__(self, logger, connection=None, max_requests=250):
        self.tiles = {}
        self.logger = logger
        self.connection = connection
        self.tx = tx_manager.TxManager(self.connection, self.logger, max_requests)
        self.rx = rx_manager.RxManager(self.connection, self.logger, self.tx, self)
        self.connected_nodes = []
        self.sleeping_nodes = set()
        self.epochs = {}
        self.ui_tile_names =  {}
        self.ui_tiles = ui.UITiles(logger)
        # self.tx_timeout = 


    ########## Rx callbacks ##########

    def update_connected_nodes_from_packet(self, connected_nodes, sleeping=(), epochs=b""):
        self.sleeping_nodes = set(sleeping)
        self.epochs = dict(enumerate(epochs))
        self.connected_nodes = connected_nodes

    def update_tile_info_from_packet(self, src_node, data):
        if src_node in self.tiles:
            self.tiles[src_node].update_tile_info_from_packet(data)

    def update_field_info_from_packet(self, src_node, field_index, data):
        if src_node in self.tiles:
            self.tiles[src_node].update_field_info_from_packet(field_index, data)

    def update_field_data_from_packet(self, src_node, field_index, num_fields, data):
        if src_node in self.tiles:
            self.tiles[src_node].update_field_data_from_packet(field_index, num_fields, data)


    ########## Tx Requests ##########

    def send_get_credits_request(self, response_event=None):
        self.tx.send_request(field_protocol.MASTER_NODE_ID, field_protocol.Command.GET_MAX_BUFFER_CREDITS, 0, 0, response_event)
    
    def send_get_connected_nodes_request(self, response_event=None):
        self.tx.send_request(field_protocol.MASTER_NODE_ID, field_protocol.Command.GET_CONNECTED_NODES, 0, 1, response_event)

    def send_get_tile_info_request(self, dst_node: int, response_event=None):
        self.tx.send_request(dst_node, field_protocol.Command.GET_TILE_INFO, 0, 4, response_event)

    def send_get_field_info_request(self, dst_node: int, field_index: int, response_event=None):
        self.tx.send_request(dst_node, field_protocol.Command.GET_FIELD_INFO, field_index, 1, response_event)

    def send_get_fields_request(self, dst_node : int, field_index : int, num_fields : int, response_event=None):
        return self.tx.send_request(dst_node, field_protocol.Command.GET_FIELDS, field_index, num_fields, response_event)

    def send_set_fields_request(self, dst_node : int, field_index : int, num_fields : int, data : bytes, response_event=None):
        self.tx.send_request(dst_node, field_protocol.Command.SENDING_FIELDS, field_index, num_fields, response_event, data)


    ########## Main ##########

    def _create_board(self, node_id):
        self.tiles[node_id] = board.Board(node_id, self.logger)

    def _remove_board(self, node_id):
        self.tiles[node_id].online = False
        del self.tiles[node_id]

    def _create_ui_tiles(self, new_nodes):
        for node_id in new_nodes:
            board = self.tiles[node_id]
            # Create UI board object
            ui_board = ui.UIBoard(self, self.logger, board)
            # Add to board object
            board.ui_board = ui_board
            # Add to the UI tiles object under it's full name
            setattr(self.ui_tiles, board.full_name, ui_board)

            # Also expose it under the short name. If another board already uses
            # that name, group them into a (sorted) list.
            board_already_exists = board.name in self.ui_tiles.__dict__

            if board_already_exists:
                obj = getattr(self.ui_tiles, board.name)
                if type(obj) is list:
                    # Add to list
                    obj.append(ui_board)
                    obj.sort(key=lambda ui_board: ui_board._board.full_name)
                elif type(obj) is ui.UIBoard:
                    # Create list
                    ui_board_list = [obj, ui_board]
                    ui_board_list.sort(key=lambda ui_board: ui_board._board.full_name)
                    setattr(self.ui_tiles, board.name, ui_board_list)
                else:
                    raise ValueError("Unknown board attribute")
            else:
                # Add to the UI tiles object under the short name if it's the first
                setattr(self.ui_tiles, board.name, ui_board)


    def _remove_ui_board(self, tile):
        tile.online = tile.sleeping = False
        delattr(self.ui_tiles, tile.full_name)
        group = getattr(self.ui_tiles, tile.name)
        if isinstance(group, list):
            group.remove(tile.ui_board)
            if len(group) == 1:
                setattr(self.ui_tiles, tile.name, group[0])
        else:
            delattr(self.ui_tiles, tile.name)

    def _get_multi_tile_info(self, nodes):
        request_events = {}
        for node_id in nodes:
            event = threading.Event()
            request_events[node_id] = event
            self.send_get_tile_info_request(node_id, event)
        for node_id, event in request_events.items():
            response_received = event.wait(1.0)
            if not response_received:
                self.logger.error("Failed to get tile info: %d", node_id)
                self._remove_board(node_id)
                nodes.remove(node_id)
        return nodes

    def _get_multi_board_field_info(self, nodes):
        request_events = {}
        for node_id in nodes:
            for field_idx in range(0, self.tiles[node_id].num_fields):
                event = threading.Event()
                request_events[node_id, field_idx] = event
                self.send_get_field_info_request(node_id, field_idx, event)
        for (node_id, field_idx), event in request_events.items():
            response_received = event.wait(1.0)
            if not response_received:
                self.logger.error(f"Failed to get field info: {node_id}, field {field_idx}")


    def _get_multi_board_field_data(self, nodes):
        request_events = {}
        for node_id in nodes:
            for field_idx in range(0, self.tiles[node_id].num_fields):
                field = self.tiles[node_id].fields[field_idx]
                if not field.gettable or field.streaming:
                    continue
                event = threading.Event()
                request = self.send_get_fields_request(node_id, field.start_field, field.span, event)
                request_events[node_id, field_idx] = event, request
        for (node_id, field_idx), (event, request) in request_events.items():
            if not event.wait(1.0):
                if request is not None:
                    self.tx.cancel_read(request)
                self.logger.error(f"Failed to get field data: {node_id}, field {field_idx}")

    def update_connected_tiles(self):
        # Get a list of connected nodes from the master
        event = threading.Event()
        self.send_get_connected_nodes_request(event)
        if not event.wait(1.0):
            self.logger.error("Failed to get connected tiles")
            return

        connected = set(self.connected_nodes)
        # Preserve descriptors and confirmed samples while the USB master
        # reserves this slot. Recheck identity after any binding change.
        previous = {}
        for node_id, tile in list(self.tiles.items()):
            if node_id in self.sleeping_nodes:
                tile.online, tile.sleeping = False, True
            elif node_id not in connected or tile.sleeping or tile.epoch != self.epochs.get(node_id):
                previous[tile.unique_id] = tile
                self._remove_board(node_id)

        new_nodes = connected - self.tiles.keys()
        for node_id in new_nodes:
            self._create_board(node_id)
        new_nodes = self._get_multi_tile_info(new_nodes)
        for node_id in list(new_nodes):
            fresh = self.tiles[node_id]
            old = previous.get(fresh.unique_id)
            if old and old.num_fields == fresh.num_fields and old.name == fresh.name:
                previous.pop(fresh.unique_id)
                old.id = node_id
                old.custom_name = fresh.custom_name
                old.sleeping, old.online = False, True
                self.tiles[node_id] = old
                new_nodes.remove(node_id)
            self.tiles[node_id].epoch = self.epochs.get(node_id)
        for tile in previous.values():
            self._remove_ui_board(tile)

        self._get_multi_board_field_info(new_nodes)
        # A partial descriptor table cannot safely map flat field indices.
        # Leave the node undiscovered so the next scan retries it.
        for node_id in list(new_nodes):
            tile = self.tiles[node_id]
            if any(index not in tile.fields for index in range(tile.num_fields)):
                self._remove_board(node_id)
                new_nodes.remove(node_id)
        self._get_multi_board_field_data(new_nodes)

        # Create UI objects for new nodes
        self._create_ui_tiles(new_nodes)
        return self.ui_tiles

    def start(self):
        time.sleep(1)

        # Start Tx and Rx threads
        self.tx.start_process_tx_thread()
        self.rx.start_process_rx_thread()

        # First get the credits
        event = threading.Event()
        self.send_get_credits_request(event)
        response_received = event.wait(2.0)
        if not response_received:
            self.logger.error("Failed to get credits")
            return
        
        # Create all the tiles and field objects
        return self.update_connected_tiles()

    # def get_stream(self, dst_node, field_index):
    #     return self.tiles[dst_node].read_stream(field_index)

    def get_fields(self, dst_node, field_index, num_fields, wait_time=0.0):
        if not self.tiles[dst_node].online:
            raise ConnectionError("Board is offline")
        # try:
        self.logger.info(f"get_fields dst_node:{dst_node}, field_index:{field_index}, num_fields:{num_fields}")
        response_event = None
        if wait_time > 0.0:
            response_event = threading.Event()
        request = self.send_get_fields_request(dst_node, field_index, num_fields, response_event)
        if wait_time > 0.0:
            response_received = response_event.wait(wait_time)
            if not response_received:
                if request is not None:
                    self.tx.cancel_read(request)
                tmp_board = self.tiles[dst_node]
                field = tmp_board.get_field_from_flat_index(field_index)
                self.logger.error("%s:%s - Get fields timed-out!", tmp_board.name, field.name)
        # except Exception as e:
        #     self.logger.exception("An error occurred {e}")
    
    def set_fields(self, dst_node, field_index, num_fields, wait_time=0.0):
        if not self.tiles[dst_node].online:
            raise ConnectionError("Board is offline")
        # try:
        self.logger.debug("set_fields dst_node:%s, field_index:%s, num_fields:%s", dst_node, field_index, num_fields)
        response_events = []
        packets = self.tiles[dst_node].convert_field_data_to_packets(field_index, num_fields)
        for packet_start_field, packet_num_fields, packet in packets:
            if len(packets) > 1:
                self.logger.info(f"Multiple packets {packet_start_field}, {packet_num_fields}")
            assert(packet_num_fields > 0)
            response_event = None
            if wait_time > 0.0:
                response_event = threading.Event()
                response_events.append(response_event)
            self.send_set_fields_request(dst_node, packet_start_field, packet_num_fields, packet, response_event)
        
        if wait_time > 0.0:
            for response_event in response_events:
                response_received = response_event.wait(wait_time)
                if not response_received:
                    tmp_board = self.tiles[dst_node]
                    field = tmp_board.get_field_from_flat_index(field_index)
                    self.logger.error("%s:%s - Set fields timed-out!", tmp_board.name, field.name)
        # except Exception as e:
        #     self.logger.exception("An error occurred {e}")


    def print_tiles(self):
        print("Tiles:")
        for name, ui_board in self.ui_tiles.__dict__.items():
            if type(ui_board) is ui.UIBoard:
                if name is not ui_board._board.full_name:
                    print(name)
            elif type(ui_board) is list:
                if type(ui_board[0]) is ui.UIBoard:
                    print(f"{name}[{len(ui_board)}]")

    def print_tiles_and_fields(self):
        for node_id in self.tiles:
            self.tiles[node_id].print()


