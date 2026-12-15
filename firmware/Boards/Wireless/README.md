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
  Cube initialises the LSI and RTC. `stm32WirelessSleep.cpp` uses the HAL
  wake-up timer and Stop 0. Keep RTC_TAMP disabled at startup. The sleep
  driver enables it only while interrupts are masked around WFI, then
  checks the wake flag and disarms the timer after restoring the clock.
* `protocol/wireless` owns detection, radio deadlines and sleep policy.
  The system test uses these classes with the board's buffer limits from
  `Core/Inc/wirelessConfig.hpp`. Microbus handles ACKs and retries on
  both links. The radio's automatic ACK and retry features are disabled.

## Memory budget

With Arm GCC 13.3.1, `-Os` and LTO the image uses 31,844 of 32,768 flash
bytes, leaving 924 bytes. Both roles run from one image. The union saves RAM, but flash still
contains master and node code for both the 190-byte SPI frame and 32-byte
radio frame. Keep membership algorithms independent of peer table capacity.
Use unsigned arithmetic for counts and indices to avoid linking a second
software division routine on Cortex-M0+.

Check `build/Wireless.bin` for flash size and `build/Wireless.map` for
RAM. The current static allocation including alignment is 6,288 bytes.
The linker reserves another 512 bytes for heap and 1,024 bytes for stack,
leaving 368 bytes. Measure stack usage with nested interrupts on hardware.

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

## Agent sleep

An agent exposes a FieldProtocol board named `wireless` with its own UID.
Each agent uses one of the controller's 16 route entries, leaving 14 for
ordinary remote tiles when two agents are connected. The USB-side wireless
controller remains hidden.

| Field | Access | Behaviour |
| --- | --- | --- |
| `sleep_seconds` | Read/write | Request one sleep interval, capped at 65,535 seconds |
| `default_sleep_seconds` | Read/write | Fallback if the host fails to request sleep. Zero disables automatic sleep |
| `awake_timeout_seconds` | Read/write | Maximum awake interval before fallback, initially 30 seconds, clamped to 1–3,600 |
| `wake_count` | Read | Completed timed wakes since boot |

For an already discovered Python board reference:

```python
wireless.awake_timeout_seconds = 30
wireless.default_sleep_seconds = 600
# Read sensors and send changes before the final write.
wireless.sleep_seconds = 600
```

The awake timer starts on entry to agent mode, including connection time.
Configure fallback early in the wake window. Settings survive timed sleep
in RAM and clear at reset. Fallback is disabled at cold start. The board
allows at least 100 ms for pending transfers, with a two-second limit.
It releases the local bus, powers down the radio and enters STM32 Stop 0.
The RTC wake timer uses the internal low-speed oscillator, so timing is
approximate. Attached tiles remain powered and receive no sleep command.

The controller continues scheduling until the last agent times out (about
1.6 seconds), then listens without transmitting. Unjoined agents use
randomised wake requests after radio silence. Use intervals longer than
the link timeout. An awake interactive agent keeps scheduling active.
Sleeping agents and their tiles currently disappear from discovery. Refresh
discovery and reacquire board references by UID when they return. There is
no host-side write queue or sleeping-board cache yet.

Bench checks still needed include RTC recovery, RF silence after timeout,
current at the battery and drift over repeated 60, 300 and 600 second cycles.
