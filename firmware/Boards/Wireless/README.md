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

## Radio framing

Update the controller and all agents together. The 2 Mbit/s compact radio
format is incompatible with older wireless firmware. USB and ordinary
wired tiles keep the existing MicroBus format.

The controller alternates its slots with agent or join opportunities.
At the default rate a full turn lasts 1,550 µs. Its owner can send up to six 32-byte packets
during the first 1,400 µs. The last 150 µs are reserved for turnaround
and clock error. Admission uses time remaining to the scheduled boundary,
including SPI loading and time for queued packets to drain. A late start
can shorten the burst. The driver refills the three-entry TX FIFO while CE
is high and returns to receive mode when it drains.

Only the lead packet synchronises the receiver, delivers acknowledgements
and advances the slot schedule. Later packets have their own sequence
numbers and CRCs. A receiver that misses the lead ignores the remainder.
The normal cumulative ACK and retry logic recovers gaps. The radio has a
six-packet window at the default rate. The wired bus retains its four-packet window.

A controller data lead can grant a 750 µs reply when the scheduled
agent has no known backlog. All listeners shorten that turn. Its owner
sends one ACK with its current queue depth, even if new data has arrived
since the grant. A nonzero depth requests a full turn on the next
opportunity for that agent. An agent missing the lead skips its scheduled
reply. Join opportunities and replies to empty polls stay full length.

The controller prepares radio fragments between wired PS service windows.
With one agent it can stage two extra fragments in the eight-entry queue.
The transmit window still limits unacknowledged packets to six.

| Byte | Controller | Agent |
| --- | --- | --- |
| 0 | Packet type in bits 7–5, size in bits 4–0 | Same |
| 1 | Sequence number | Same |
| 2 | Agent ID in bits 7–6, lead flag in bit 5, local route in bits 4–0 | Same |
| 3 | Four two-bit slot owners, earliest in bits 1–0 | ACK |
| 4 | ACK for agent 1 | Queue depth |
| 5 | ACK for agent 2 | Reserved |
| 6–31 | Up to 26 bytes | Up to 26 bytes |

In a controller data lead only, address codes 00 and 11 select destinations
1 and 2 with a short reply turn. Codes 01 and 10 select destinations 1 and
2 with a full reply turn. The previously announced schedule determines who
replies, independently of the data destination.

Slot owners 0, 1, 2 and 3 mean controller, agent 1, agent 2 and join
opportunity. Route 31 represents the control channel. An ordinary fragment
uses two bytes for offset and total length, leaving 24 bytes for data.
A 160-byte pixel block plus its six-byte FieldProtocol header needs seven
transmissions before ACKs and retries. With a continuous stream to one
agent, six packets per 2,300 µs cycle give a screen payload ceiling of
`6 × 160 × 8 / (7 × 0.00230)`, or 477 kbit/s. This assumes every reply
is short, ignores join opportunities and allows a burst to span writes.

For a hardware comparison use the Python daemon to stream 320 × 240
RGB565 pixels in 80-pixel writes. Time from the start command through
the stop command and a read confirming the screen command queue is
empty. Expect 962 writes per frame. Divide 1,228,800 bits per frame by
elapsed seconds and check the USB, SPI and radio counters. This measures
application throughput through the screen queue, excluding display scanout.

## Memory budget

With Arm GCC 13.3.1, `-Os` and LTO the binary uses 28,732 of 32,768
bytes. Both roles run from one image and reuse the same RAM. The linked
image uses 6,408 bytes of static RAM plus 512 bytes reserved for heap and
1,024 bytes for stack. That leaves 248 bytes outside the reservations.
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
All boards share a fixed address and default to channel 42. There is no
pairing or network isolation. The small RAM profile allows two agents and
16 remote tile routes total. Keep within those limits. The USB master has
12 application TX credits and 14 physical TX buffers.

## Testing radio settings

Set `WirelessBuffers::rateKbps` and `channel` in
[wirelessConfig.hpp](Core/Inc/wirelessConfig.hpp) and rebuild both ends.
All wireless tiles must match. Rate and channel stay fixed until reflashed.
The firmware accepts channels 2 through 80.

| Rate (kbit/s) | Packets per full turn | Full turn (µs) | Short reply (µs) |
| ---: | ---: | ---: | ---: |
| 2000 (default) | 6 | 1550 | 750 |
| 1000 | 6 | 2500 | 975 |
| 250 | 2 | 3400 | 2000 |

The 250 kbit/s profile needs a radio that supports that rate. It limits
bursts to two packets to stay within the [nRF24L01+ TX timing limit](https://docs-be.nordicsemi.com/bundle/nRF24L01P_PS_v1.0/raw/resource/enus/nRF24L01P_PS_v1.0.pdf).
Compare profiles at the same locations using the same workload. A nearby
pair can establish throughput and timing but cannot establish range.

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
2. Check SPI2 configuration and the 32-byte RF payload at 2 Mbit/s. Measure
   controller slot start to agent RX IRQ. The firmware estimates this delay
   with `WirelessBuffers::rxDelayUs`. Inspect `radioTiming` via SWD for TX
   burst completions, cumulative and peak duration in µs, guard overruns,
   controller window restarts, packet count, late starts skipped and full
   bursts. The last four words contain the minimum gap, short ACK count,
   minimum short ACK gap and packets read from the RX FIFO before MicroBus
   validation. Take differences of unsigned counters over a test interval.
   Minima cover the entire run since boot.
   The controller's slot state counts assigned reply turns, missing or
   invalid replies and extensions of the normal polling interval. A missed
   turn can also mean the agent never heard its grant. Join opportunities
   and passive listening are excluded from these counts.
   The signed minimum gap measures time from the RX mode command to the
   next scheduled boundary. Verify actual RF silence independently.
3. Verify the agent's 50 us PS lead and 4 MHz SPI clock, then check tile
   discovery, simultaneous traffic, outages and reconnects. Measure stack
   high-water use with interrupts active. Linker reservations alone cannot
   establish the maximum runtime stack.

## Idle traffic and power removal

With no assigned agents, the controller listens for discovery requests.
An unassigned agent retries with random backoff. A request opens a 500 ms
discovery window. During normal communication the controller pauses after
eight quiet slots, starting on a controller turn. A missed assigned reply
during the quiet period following data traffic extends that period to
24 slots (up to 37.2 ms at the default rate). Missing replies alone
cannot renew the extension. A normal pause lasts 322 slots (499.1 ms).

If the last assigned reply is still missing after the extension, the
controller splits that pause. It waits 12, 24, 48 and 96 slots in turn,
polling for eight slots after each wait. If all four polls go unanswered,
it waits the remaining 110 slots. A successful final reply in a polling
window ends the retry sequence. Data or a reported backlog restarts
active scheduling. Ordinary idle polls cannot start a retry sequence.

Queued downlink traffic breaks the pause once the previous
schedule has expired. Unsolicited tile events can wait for the next poll.
Both radios stay in receive mode between transmissions.

The agent exports diagnostics. For power control, write the
[Battery fields](../Battery/README.md). A power cut looks like a lost
connection. USB removes the routes on timeout and discovers them again on
return. Refresh discovery after a restart and identify boards by UID.
A quick restart may need to wait for the previous session to expire.
No sleep notice, reserved ID or cached command is required.
