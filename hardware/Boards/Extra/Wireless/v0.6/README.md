# Wireless v0.6 prototype

Open [Wireless.kicad_pro](Wireless.kicad_pro) in KiCad 9 with the stock footprint libraries installed. Keep the two library tables, Wireless.kicad_sym and Tile.pretty with the project. The local libraries include derivatives of the MakerTiles v0.5 parts and [KiCad library](https://www.kicad.org/libraries/license/) parts.

[Board layout](Layout.svg) · [Schematic PDF](Wireless.pdf) · [Parts for review](Parts.csv)

The board retains the v0.5 25 × 25 mm body, 1 mm connector extensions on either side, two M2.5 holes, both FFCs, both six-way headers and J4. The antenna fits inside the body. J1 and J2 mount on the back. All other fitted parts mount on the front. The drawing approximates component bodies. Connector and crystal models are omitted and the QFN 3D body is an approximation. Check connector engagement and fixture access with actual parts.

## Electrical interface

U3 keeps SPI1 on PA5/6/7 and packet start on PA1. Preserve the existing passive listening and MISO release rules. The bus carries 5 V and uses 3.3 V logic. The shared Interrupt5V net passes between the FFC connectors. U1 powers the ESP only, U2 powers the STM32. Both are enabled from the switched 5 V input.

| Net | STM32G030F6P6 | ESP8684H4X | Direction |
| --- | --- | --- | --- |
| W_SCK | PB8, pad 1 | GPIO6, pad 12 | STM32 to ESP |
| W_MOSI | PA4, pad 11 | GPIO7, pad 13 | STM32 to ESP |
| W_MISO | PA3, pad 10 | GPIO2, pad 6 | ESP to STM32 |
| W_CSN | PC14, pad 2 | GPIO10, pad 16 | Active low, R10 pulls high |
| READY | PA2, pad 9 | GPIO3, pad 8 | ESP to STM32, active high |
| ESP_EN | PA11, pad 16 | CHIP_EN, pad 7 | STM32 open drain, release for boot |

New firmware is required on **both** processors. The v0.5 nRF24 driver uses different control semantics. Configure PA2 with an internal pull-down, keep CS deasserted until the ESP has queued a transfer, and leave PA11 high impedance during programming. R6 and C18 delay startup. Avoid driving SPI into an unpowered peer. Check both rails during cold boot and repeated Battery wake cycles. The Wi-Fi or ESP-NOW choice is in firmware.

## Programming

Use J4 for SWD. Pin 1 carries **5 V**, pin 2 GND, pin 3 SWDIO and pin 4 SWCLK. Use a 3.3 V logic UART for the ESP. Power the board through the tile rail and connect a common ground.

| Pad | Side | Signal | Board coordinates in mm |
| --- | --- | --- | --- |
| TP1 | Front | GND | 13.48, 24.05 |
| TP2 | Front | CHIP_EN | 14.98, 24.05 |
| TP3 | Front | GPIO9 boot strap | 16.48, 24.05 |
| TP4 | Back | ESP TX to adapter RX | 14.47, 10.35 |
| TP5 | Back | ESP RX from adapter TX | 13.10, 12.82 |

Coordinates use the front view. Hold TP3 low, pulse TP2 low and release TP2 with GPIO8 pulled high by R9. Release TP3 after entering the ROM downloader. Reset again with TP3 released for normal flash boot. Plan for a two-sided fixture or temporary leads.

## Before fabrication

1. Review [Espressif's package and pin tables](https://documentation.espressif.com/esp8684_datasheet_en.pdf) and [hardware checklist](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32c2/schematic-checklist.html). Check the QFN land pattern, exposed pad, paste windows and four ground vias with the assembler. Specify filled, capped vias in the exposed pad or revise the stencil and via layout with the assembler. Check the cost of this process and 0201 assembly before ordering.
2. Confirm the fabricator's four-layer stack. Front copper references In1 ground across 0.10 mm nominal dielectric. In2 carries the 5 V and ESP supply pours and signal escapes. Keep the antenna clearance on every layer. Confirm the 0.16 mm RF feed geometry for 50 Ω with the actual copper, dielectric and mask. The [TI SWRA117D](https://www.ti.com/lit/an/swra117d/swra117d.pdf) printed antenna has an intentional shorting arm. Its response depends on the tile ground plane, cables, headers and enclosure.
3. Select the open BOM lines and verify all order codes and rotations. Use a 40 MHz, 8 pF load, ±10 ppm or better 2016 crystal. Check ESR, drive level and effective load before locking C5, C6 and L3. Use RF-grade C0G matching capacitors and high-Q inductors. Check L2 current rating of at least 500 mA. Check effective MLCC capacitance at operating bias and U1 stability with the routed supply network.
4. Treat C3, L1 and C4 as initial tuning values. This compact prototype has one CLC network. It omits the additional matching stages and harmonic stub suggested by Espressif. Allow for a layout revision after conducted and radiated measurements.

## First article

- Check for power shorts with the supply disconnected. On a current-limited supply check both 3.3 V rails, reset timing, UART boot and SWD before enabling radio transmission.
- Scope voltage at U4 during maximum TX bursts and Battery wake. Check the regulator's thermal margin and the remote 5 V supply under load. Compare charge per successful temperature sample against v0.5, including discovery and retries.
- Verify CS, READY, packet integrity, idle MISO, resets mid-transfer and controller/agent changes. Test the full chain with both Wireless tiles updated.
- Measure crystal frequency, antenna match, harmonics, packet loss and range in assembled stacks. Verify applicable radio compliance before release.

KiCad 9.0.4 reported zero ERC and DRC violations, zero unconnected pads and zero schematic parity issues. The checks cover design data only. No physical board, radio link or production process has been validated.
