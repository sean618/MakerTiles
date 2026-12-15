# Wireless v0.5

Build both images from the repository root with GNU Arm Embedded on PATH.
Wireless has its own STM32CubeIDE project, Wireless.ioc, HAL, startup and
linker script for the STM32G030F6 (32 KiB flash, 8 KiB SRAM). Import the
existing project or use the command line below. Both use size optimisation
and link-time optimisation. No Cube regeneration is needed.

```sh
make -C firmware/Boards/Wireless
make -C firmware/Boards/USB
```

Each build directory contains the ELF, binary and map. Use the USB image
on the wired master and the same Wireless image on every wireless board.
Ordinary tiles use their existing firmware. The USB master recognises the
controller from the unused assignment byte in its Microbus join request.
It exposes the tiles through FieldProtocol and hides the bridge itself.

## Firmware layout

* Cube starts the peripherals and calls `boardInit` and `boardLoop` in
  `Core/Src/board.cpp`. That file supplies the pins, handles, UID and diagnostics.
* `firmware/Libraries/wireless.cpp` runs the module and defines its agent
  fields. The system test compiles the same field implementation. The
  nRF24 driver owns SPI2 and the radio pins.
* `protocol/stm32/stm32Wireless.cpp` owns SPI1, DMA, PS and timer access.
  The PS interrupt handles wired slave slots. The foreground stops DMA
  before changing roles and owns local master slots and radio service.
* `protocol/wireless` owns detection and radio deadlines.
  The system test uses these classes with the board's buffer limits from
  `Core/Inc/wirelessConfig.hpp`. Microbus handles ACKs and retries on
  both links. The radio's automatic ACK and retry features are disabled.

## Memory budget

With Arm GCC 13.3.1, `-Os` and LTO the binary uses 25,928 of 32,768
bytes. Both roles run from one image and reuse the same RAM. The linked
image uses 6,208 bytes of static RAM plus 512 bytes reserved for heap and
1,024 bytes for stack. That leaves 448 bytes outside the reservations.
Measure stack use with nested interrupts on hardware.

Cube configures SPI and DMA. SPI1 samples DMA completion and hardware CRC
at the next PS edge. Keep the SPI1 and DMA transfer interrupts disabled.
SPI2 uses bounded byte transfers with the STM32 LL functions.

## Wiring and startup

The v0.5 PCB has SPI1 on PA5/6/7 and packet start (PS) on PA1. SPI2 uses
PB8/PA3/PA4, with radio CE on PA11, CSN on PC14 and IRQ on PA2.

* The board listens for external PS edges with MISO released. Three valid
  controller frames no more than 10 ms apart select wired slave / radio
  controller. Invalid traffic keeps the bus in listen mode.
* After 250 ms of quiet the board selects radio agent / local wired master.
  It waits for an RF assignment before starting its first local SPI clock.
  Once started, local scheduling continues through radio outages.
* External PS between local transactions releases the bus and restarts
  detection. The two roles share one storage area. Changing role discards
  outstanding traffic and causes fresh discovery.

Use one wireless board per wired bus and one controller within radio range.
All boards currently share channel 42 and a fixed address. There is no
pairing or network isolation. The small RAM profile allows two agents and
16 remote tile routes total. Keep within those limits. The USB master has
12 application TX credits and 14 physical TX buffers.

## Verification

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build -R 'microbus_|system_wireless' --output-on-failure
```

The system simulation connects one direct tile and two groups of two tiles
to a FieldProtocol daemon through the actual bridge classes. The simulated
links replace the electrical signalling and radio.

Before using physical boards, check the following on a bench with a logic
analyser. Power down before rearranging the buses until contention and
hot-plug behaviour have been verified.

1. Confirm a wired master produces PS and 96 words of 16 bits per packet.
   Verify the listening board receives CRC-valid packets and only drives
   MISO during its scheduled replies.
2. Check SPI2 configuration and the 32-byte RF payload at 1 Mbit/s. Measure
   controller slot start to agent RX IRQ. The initial estimate is 510 us in
   a 1 ms slot. Adjust the timestamp correction for measured latency.
3. Verify the agent's 50 us PS lead and 4 MHz SPI clock, then check tile
   discovery, simultaneous traffic, outages and reconnects. Measure stack
   high-water use with interrupts active. Linker reservations alone cannot
   establish the maximum runtime stack.

## Idle traffic and power removal

With no assigned agents, the controller listens for discovery requests.
An unassigned agent retries with random backoff. A request opens a 500 ms
discovery window. During normal communication the controller pauses after
eight quiet slots, starting on a controller turn. It resumes at most 500
slots later (500 ms on this board) to poll for agent data and maintain
membership. Queued downlink traffic breaks the pause once the previous
schedule has expired. Unsolicited tile events can wait for the next poll.
Both radios stay in receive mode between transmissions.

The agent exports diagnostics. For power control, write the
[Battery fields](../Battery/README.md). A power cut looks like a lost
connection. USB removes the routes on timeout and discovers them again on
return. Refresh discovery after a restart and identify boards by UID.
A quick restart may need to wait for the previous session to expire.
No sleep notice, reserved ID or cached command is required.
