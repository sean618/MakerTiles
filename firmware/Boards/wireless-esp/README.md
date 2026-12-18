# Wireless ESP firmware

One ESP32-C3FH4 runs Microbus and Wi-Fi. Build the same image for both ends of a link. The [PCB and programming pads](../../../hardware/Boards/Extra/wireless-esp/README.md) are specific to this project. PlatformIO uses the DevKitM-1 build profile for the 4 MB C3.

## Build and flash

Run from this directory with PlatformIO Core installed.

```sh
pio run -e c3
pio device list
pio run -e c3 -t upload --upload-port /dev/cu.usbmodemXXXX
```

1. Build once. [pair.py](pair.py) generates a random SSID and WPA2 key in the ignored file `src/pair.h`. Retain this file privately for updates. Both boards need the same credentials. The compiled image contains the key too.
2. Disconnect the tile from other power sources. Use a USB data cable and pogo fixture on J4. Connect 5 V, GND, D− and D+ in pin order. The C3 has a [native USB Serial/JTAG interface](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c3/api-guides/usb-serial-jtag-console.html).
3. For first programming or recovery, hold TP3 (GPIO9) at TP1 (GND). Briefly ground TP2 (EN), release TP2, then release TP3. See [ROM boot selection](https://docs.espressif.com/projects/esptool/en/latest/esp32c3/advanced-topics/boot-mode-selection.html).
4. List ports and substitute the detected USB port in the upload command. Pulse EN low with TP3 released to run. Repeat on the other tile using this same project directory.

## Operation

Attach one tile to the USB master's bus and the other to a separate group of tiles. [main.cpp](src/main.cpp) listens before selecting a role. Three valid master frames select controller mode. After 250 ms of silence the agent can join. It waits for an assignment before driving its local bus and backs off on external PS activity.

The controller hosts a private access point on channel 6 at 192.168.47.1. One agent at 192.168.47.2 exchanges UDP packets on port 38412. No router is needed. The configuration reserves one of 16 routes for diagnostics and allows up to 15 remote tiles. Agent Wi-Fi power saving is disabled for latency.

[The driver](src/tileBus.cpp) uses a rising GPIO3 interrupt for PS. It releases MISO, ends the preceding SPI2 transaction through the internal GPIO matrix, checks DMA and CRC, and patches the ACK in a prepared reply. It enables MISO only for a grant. A second buffer holds the next candidate while the current 192 bytes shift. The controller learns the wired CRC seed and forwards it to the agent. The agent generates a 50 µs PS pulse and a 4 MHz clock, with at least 500 µs between scheduled starts. Keep the C3 at 160 MHz. The register helpers depend on the SDK pinned in platformio.ini.

## Prototype checks

The [host tests](../../../tests/system/wirelessEsp.cpp) exercise encoding, scheduling, discovery, bidirectional traffic and recovery. They simulate the link. They cannot establish interrupt latency, DMA behaviour or Wi-Fi throughput.

* Scope PS, CLK, MOSI and MISO with the USB master at 4.5 MHz. Verify readiness before the first clock after the 40 µs PS pulse, including during association and sustained traffic. Check that MISO floats on other nodes' grants.
* Inspect `late_slots`, `invalid_rx`, `dma_errors` and `max_setup_cycles`. Divide cycles by 160 for µs. This measures from ISR entry to the setup check and excludes interrupt latency. Use a scope for the full interval.
* Test discovery, sustained echo, loss and restoration of Wi-Fi, and insertion of a wired master on the agent side. Record current and throughput on the real pair.
