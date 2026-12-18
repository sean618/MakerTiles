# Wireless ESP Fast

Use this project on every [ESP32-C3FH4 wireless tile](../../../hardware/Boards/Extra/wireless-esp/README.md) in a group. A single firmware image handles either role. Independent builds work together. No router, password entry, generated pair file or change to the USB master is required. The Wi-Fi protocol differs from the original wireless-esp and the nRF24 radio.

## Flash and connect

From this directory with PlatformIO installed, run

```sh
pio run -e c3
pio device list
pio run -e c3 -t upload --upload-port /dev/cu.usbmodemXXXX
```

Use the detected port for each tile. Disconnect other supplies and connect a USB data fixture to J4 (5 V, GND, D−, D+). To enter the bootloader, hold TP3 to TP1, pulse TP2 to TP1, then release TP3. After flashing, pulse TP2 with TP3 released.

1. Connect one C3 to the USB master's bus. Three valid master frames make it the controller.
2. Power one or two C3s on separate remote buses. After 250 ms of quiet each scans channel 6 and joins the single compatible controller. The remote bus stays passive until the controller replies.
3. Use the existing MakerTiles discovery flow. There are 16 shared routes, including one diagnostic endpoint per remote group. With two groups, up to 14 additional tiles can be exported in total.

If a scan sees multiple compatible controllers, the agent waits and scans again. Power only the intended controller during discovery. The agent scans again after disconnection. It does not remember a permanent pairing.

**Trust boundary.** All builds share a public WPA2 compatibility key. Anyone with the firmware can join or impersonate a controller. The handshake separates sessions and rejects stale packets but cannot authenticate ownership. Use this version in a trusted environment. Keep unrelated controllers out of range when automatic reconnection could select the wrong one.

## Transport

[Discovery and sockets](src/discovery.cpp) use an access point named MakerTiles-F1- followed by the controller ID. Agents use DHCP. Both sides use UDP port 38413. The controller is 192.168.47.1. Agent Wi-Fi power saving is disabled for latency.

[The UDP bridge](../../../protocol/wireless/udpBridge.hpp) reuses the wired Microbus controller, agent, membership changes and route confirmations. Each direction has a 32-message window per agent. A datagram holds up to seven messages (1,320 bytes maximum). A cumulative acknowledgement releases consumed records. A 32-bit bitmap suppresses retries of records already buffered, even behind a gap. A missing record becomes eligible for retransmission after 12 ms. Active links can send every 1.1 ms, with idle heartbeats every 100 ms. A second without valid traffic expires the session. Outstanding work can be discarded across a reset or session loss.

[build.py](build.py) compiles the existing C3 SPI/DMA driver against this project's buffer configuration. Keep the sibling wireless-esp directory in the checkout. No Arduino Wi-Fi operations run inside the PS interrupt.

## Verification

From the repository root run

```sh
cmake -S . -B build
cmake --build build --target wireless_esp_tests wireless_esp_fast_tests
ctest --test-dir build -V -R system_wireless_esp
```

The [simulation](../../../tests/system/wirelessEspFast.cpp) uses 500 µs wired slots and 3 ms one-way UDP delay. It checks selection, two agent sessions, full queues, reordered and duplicate packets, selective retries, timer rollover, route recovery and payload integrity. Throughput counts 176-byte payloads delivered to simulated endpoints. It excludes real Wi-Fi contention, CPU scheduling, USB host overhead and display processing.

On hardware check separate builds, ambiguous scans, two remote groups, power cycles and hot-plugging. Scope PS to first clock and MISO release under sustained traffic. Watch late_slots, invalid_rx and dma_errors, and measure heap and stack headroom with both agents connected. For a screen comparison use the [same RGB565 transfer procedure](../Wireless/README.md) on each system.
