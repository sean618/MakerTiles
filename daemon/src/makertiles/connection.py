'''
Copyright © 2024 - 2024 Sean Bremner. All rights reserved.>>
'''

import logging
import threading
import serial
import serial.tools.list_ports

from . import field_protocol

# The MakerTiles master node enumerates as a 10 Mbaud CDC serial device.
BAUD_RATE = 10000000

class Connection:
    def __init__(self):
        self.port = None
        self.saved_byte = None
        self.logger = None
        self._lock = threading.Lock()
        self._prev_read_data = bytes([])

    def set_logger(self, logger):
        self.logger = logger

    def open_port(self, port_name):
        if port_name == None:
            for port in serial.tools.list_ports.comports():
                if port.product and 'MakerTiles' in port.product:
                    if port_name != None:
                        raise ValueError("Multiple MakerTiles devices found. Specify port name.")
                    port_name = port.device
            if port_name == None:
                raise ConnectionError("No MakerTiles device found. Check it is plugged in.")

        try:
            self.port = serial.Serial(port_name, baudrate=BAUD_RATE, write_timeout=1.0, timeout=0.05)
            self._prev_read_data = b""
            return port_name
        except serial.SerialException as e:
            if self.logger is not None:
                self.logger.error("Failed to open %s: %s", port_name, e)
            return None


    def write(self, packet):
        try:
            self.last_packet = packet
            if self.port is None:
                raise Exception("Connection not open")
            with self._lock:
                num_written = self.port.write(packet)
                self.logger.debug("Tx: %d bytes", num_written)
            # print(f"Write data: {packet}")
            assert len(packet) == num_written
            return num_written
        except Exception:
            self.logger.exception("Write failed, closing port")
            self.close()
            return None

    # def write_test(self):
    #     self.port.write(self.last_packet)


    def read(self):
        """Return complete packets, an empty list on timeout, or None on disconnect."""
        port = self.port
        try:
            if port is None:
                return None

            # Block for the first byte, then drain only bytes already available.
            # Waiting for a large read to time out stalls the credit return path.
            data = port.read(port.in_waiting or 1)
            if not data:
                return []
            if len(data) == 1:
                waiting = port.in_waiting
                if waiting:
                    data += port.read(waiting)

            stream = self._prev_read_data + data
            prefix = field_protocol.PACKET_SIZE_PREFIX_LEN
            packets = []
            pos = 0
            while len(stream) - pos >= prefix:
                size = int.from_bytes(stream[pos:pos + prefix], "little")
                if not field_protocol.MASTER_DAEMON_HEADER_SIZE <= size <= field_protocol.MAX_FRAMED_PACKET_SIZE:
                    raise ValueError(f"Invalid FieldProtocol frame size {size}")
                if len(stream) - pos < size:
                    break
                packets.append(stream[pos + prefix:pos + size])
                pos += size
            self._prev_read_data = stream[pos:]
            return packets
        except Exception:
            # Closing the port from another thread can interrupt a blocking read.
            if self.port is not port:
                return None
            self.logger.exception("Read failed, closing port")
            self.close()
            return None

    def close(self):
        port, self.port = self.port, None
        if port is not None:
            self.logger.info("Port closed")
            port.close()
