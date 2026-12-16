# Battery v0.7

Prototype derived from [v0.6](../v0.6). Open Battery.kicad_pro in KiCad 9.
The STM32G030F6P6, connectors, board outline and mounting positions are unchanged.
J4 pin 1 remains INT_5V. Its name describes the awake rail, and its
voltage changes during battery sleep. Do not use it as a 3.3 V reference.

[KiCad schematic](Battery.kicad_sch) · [Firmware and sleep commands](../../../../firmware/Boards/Battery/README.md)

## Power paths

| Circuit | Change | Purpose |
| --- | --- | --- |
| U6 and C4 | Supply from switched 5V | Q6 removes current amplifier power when PA3 goes low. |
| U2 | ME6211C33M5G-N, fixed 3.3 V | Retain the v0.6 regulator and its quiescent current. |
| R14, R15 | 1 MΩ each, existing 100 nF C3 | 1.85 µA at 3.7 V. Allow 350 ms at startup for the 50 ms time constant. |
| R18 and PC15 | 470 kΩ to SWITCHED_VBAT and open-drain BOOST_EN | Default on for boot. PC15 sinks about 7.9 µA at 3.7 V when off. |
| D1 | BAT54WS from SWITCHED_VBAT to BOOST_5V | Supply U1 VIN2 through the diode with U5 disabled. Cathode on pad 1 towards U1. |
| R21 | 100 kΩ from PA3 to ground | Keep Q5 and both output switches off during reset. |
| R17 | 5.1 kΩ | Match v0.6 copper assembly data and BOM. Its schematic had 2.2 kΩ. |

With USB absent, U1 selects VIN2. In sleep the cell supplies D1, U1,
U2 and the MCU. INT_5V and BOOST_5V fall towards the cell voltage minus
D1's forward drop. VDD falls below 3.3 V in dropout. R20 biases PA0
from INT_5V. With USB present U1 can keep INT_5V at USB voltage.
The charger remains on the unswitched battery side of SW1.

D1 is a low-current bypass. Always open Q6 and Q2 before disabling U5.
On wake, release PC15 and wait for U5 before enabling PA3. The firmware
uses a 10 ms delay, not a power-good measurement. Confirm startup under
load and near cell depletion before relying on this delay. Older firmware
leaves U5 running and does not achieve the sleep savings.

At 3.7 V, R14/R15, R18 and R9/R10 alone draw about 15 µA in steady
battery sleep, assuming 3.5 V at BOOST_5V. Add MCU, RTC, protection,
charger, mux, regulator and leakage currents. The total has not been
measured. R20 adds current if an attached tile loads Interrupt5V.

## Assembly and first article

Production contains the Gerber and drill archive, the KiCad placement file,
the grouped parts list and JLCPCB BOM and placement files. The project
component table supplies order codes and rotation offsets. Check D1's band
faces right in the top view and U2 pin 1 is at the bottom right before
approving placement. J4 is a programming footprint without a fitted part.

KiCad 9.0.4 reported no ERC errors or warnings, no unrouted pads and no
schematic parity differences. H1 and H2 retain the v0.6 mounting-hole
keepouts and differ from the current shared footprint. The v0.6 courtyard
exceptions for J5 with U8 and L1 remain. Check connector fit on the first unit.

1. With the bus unloaded, check cold boot, reset and switch-off first.
   Check USB-only operation, USB insertion and removal and charging with SW1 off.
2. Run timed sleep with USB and SWD removed. Scope PA3, BOOST_EN, U1 OUT,
   VDD and the connector rail. Check the rail change does not reset U3,
   that U6 is unpowered and that PA0 stays high without a press.
3. Measure steady cell current after the output capacitors settle, first
   alone and then with the intended tiles. Repeat across the working cell
   voltage range. Check for a clean boost ramp before Q6 closes, including
   short sleeps, a held button and the lowest intended battery voltage.
4. Verify timer and button wakes, repeated discovery, current readings
   and voltage accuracy against a meter. Check the divider with SW1 both
   open and closed. Compare results with a v0.6 board on the same firmware.

Design references include [U5 startup and shutdown](https://www.ti.com/lit/ds/symlink/tps61230a.pdf),
[U1 source selection](https://www.ti.com/lit/ds/symlink/tps2116.pdf),
[U6 bias current](https://www.ti.com/lit/ds/symlink/ina180.pdf) and
[STM32G030 pin and Stop mode specifications](https://www.st.com/resource/en/datasheet/stm32g030f6.pdf).
