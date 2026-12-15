# Wireless v0.5

Build both images from the repository root with GNU Arm Embedded on PATH.
The Wireless target shares the Button project's G030F6 CMSIS files, startup
and 32 KiB flash / 8 KiB RAM linker script. No Cube regeneration is needed.

```sh
make -C firmware/Boards/Wireless
make -C firmware/Boards/USB
```

Each build directory contains the ELF, binary and map. Use the USB image
on the wired master and the same Wireless image on every wireless board.
Ordinary tiles use their existing firmware. The USB master recognises the
controller from the unused assignment byte in its Microbus join request.
It exposes the tiles through FieldProtocol and hides the bridge itself.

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

1. Confirm a wired master produces PS and 96 clocks of 16 bits per packet.
   Verify the listening board receives CRC-valid packets and only drives
   MISO during its scheduled replies.
2. Check SPI2 configuration and the 32-byte RF payload at 1 Mbit/s. Measure
   controller slot start to agent RX IRQ. The initial estimate is 510 us in
   a 1 ms slot. Adjust the timestamp correction for measured latency.
3. Verify the agent's 50 us PS lead and 4 MHz SPI clock, then check tile
   discovery, simultaneous traffic, outages and reconnects. Measure stack
   high-water use with interrupts active. Linker reservations alone cannot
   establish the maximum runtime stack.
