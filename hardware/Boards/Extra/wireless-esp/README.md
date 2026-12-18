# Wireless ESP tile

Open [wireless-esp.kicad_pro](wireless-esp.kicad_pro) in KiCad 9. See the [schematic PDF](wireless-esp.pdf), [layout](Layout.svg), [parts worksheet](Parts.csv) and [C3 firmware](../../../../firmware/Boards/wireless-esp/README.md).

The 25 mm square body retains the existing mounting holes, two six-way headers and both FFC sockets. The printed antenna sits on a 15.8 mm wide tab projecting 5.325 mm beyond the top edge, the same projection as Wireless v0.5. The tab spans x = 2.9 to 18.7 mm from the left body edge when viewed from the front. Allow 27 × 30.325 mm overall including connector edges. U4 is an ESP32-C3FH4 with 4 MB in-package flash. It handles both Microbus roles and 2.4 GHz Wi-Fi. U1 supplies 3.3 V from the tile's 5 V rail. Y2 is the 40 MHz reference.

| Signal | GPIO | Connection |
| --- | --- | --- |
| PS | 3 | Rising-edge input or agent pulse output |
| CLK | 4 | SPI2 clock |
| MISO | 5 | Tri-state reply or agent input |
| MOSI | 10 | Master data |
| USB D− | 18 | J4 pin 3 through R11 |
| USB D+ | 19 | J4 pin 4 through R12 |

The four Microbus lines have 120 Ω series resistors. Keep JTAG on USB because GPIO4 and GPIO5 serve the bus.

## Programming fixture

Viewed from the front with J4 at the bottom, the four contacts run left to right at 2 mm pitch. Leave them accessible for a USB pogo fixture.

| J4 pin | 1 | 2 | 3 | 4 |
| --- | --- | --- | --- | --- |
| USB | 5 V | GND | D− | D+ |

TP1 (GND), TP2 (EN), TP3 (GPIO9 / BOOT) follow to the right at 1.5 mm pitch. Use a single supply to avoid backfeeding the tile bus. Ground BOOT while resetting EN, release EN, then release BOOT. Follow the [upload instructions](../../../../firmware/Boards/wireless-esp/README.md#build-and-flash).

## Fabrication and bring-up

* Four copper layers with In1 as the ground reference. In2 carries power and signal escapes. Ground stitching flanks the RF feed. Retain the all-layer antenna keepout on the projecting tab. Keep neighbouring metal and cabling clear of AE1.
* All 76 vias have 0.30 mm drills. There are 67 with 0.50 mm lands and nine with 0.60 mm lands. Via copper clears the surface-mount lands by at least 0.10 mm. No filled or capped vias are specified.
* U4 uses a custom footprint. Eight corner terminals are shortened at their inner ends to allow four 0.16 mm diagonal ground traces from the 3.45 mm exposed pad to external copper. Review solder paste, wetting, thermal performance and RF grounding with the assembler before ordering.
* Front-side SMT uses 0402 or larger passives. Fit J1 and J2 by hand on the rear. Check [JLCPCB fabrication](https://jlcpcb.com/capabilities/Capabilities) and [assembly capabilities](https://jlcpcb.com/capabilities/pcb-assembly-capabilities) against the actual quote. Parts.csv still needs component selection and stock verification. Economy service eligibility and price are unconfirmed.
* Confirm the stackup and check the feed for 50 Ω and USB for 90 Ω differential impedance. Tune the matching network on assembled boards in their intended tile arrangement. Review [Espressif's hardware checklist](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32c3/schematic-checklist.html). Measure 3.3 V droop and regulator temperature during Wi-Fi transmission before qualifying the design.
