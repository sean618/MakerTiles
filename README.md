# MakerTiles

MakerTiles is a system of modular, snap-together electronic tiles. Each tile is a
small STM32-based board with a single job — a strip of LEDs, a joystick, a motor,
a distance sensor, a screen, a speaker, and so on. Tiles connect on a shared bus,
a USB tile bridges the bus to a PC, and a Python daemon on the PC discovers every
connected tile and lets you read its inputs and drive its outputs.

This repository holds the whole stack: the **hardware** (KiCad board designs), the
**firmware** (STM32 board projects + shared driver libraries), the **protocols**
that move data over the bus, and the **daemon** that talks to it all from a PC.

```
    [ tile ]──[ tile ]──[ tile ]── … ──[ USB tile ]──USB──▶ [ PC / Python daemon ]
       └───────────────────────────────────┘
          shared SPI bus  (MicroBus + Field Protocol)
```

## How it fits together

Two protocols stacked on top of each other carry everything:

- **MicroBus** — the transport. A master/multi-node protocol over a shared
  SPI-style link between microcontrollers, built for speed and very low RAM:
  fixed-size packets, a time-slotted schedule the master broadcasts in every
  packet, and a small per-node sliding window that gives reliable, in-order
  delivery with no dynamic allocation.
- **Field Protocol** — the application layer. Rides inside a MicroBus packet and
  describes each tile as a set of named, typed **fields** (e.g. a LED strip's
  colour, a dial's position). The daemon enumerates tiles, reads their field
  tables, and gets/sets field values without knowing the tile type in advance.

One tile acts as the **master** (the USB tile, which also bridges the bus to a
host PC). Every other tile is a **node**. On the PC, the daemon opens the USB
serial port, discovers the attached tiles, and exposes each one as an object you
can interact with.

## Repository layout

```
hardware/        KiCad designs for every tile (Boards/) + shared symbol/footprint
                 libraries, 3D models and BOMs (Libraries/). Old/ holds retired
                 prototype boards.

firmware/        STM32 firmware.
  Boards/          One STM32CubeIDE project per tile (Button, LedStrip, Motor,
                   Joystick, Screen, USB, …). Mostly STM32G030 nodes; the USB
                   master is an STM32F103.
  Libraries/       Shared C/C++ drivers used across boards (ledStrip, screen,
                   imu, speaker, servos, …) plus helpers (myAssert, fonts).
  Documents/       NewBoardSetup.txt — the checklist for bringing up a new tile
                   (CubeMX peripheral config + firmware wiring).

protocol/        The shared protocol code, host-buildable and testable.
  microbus/        MicroBus transport (C++). Leaf component.
  fieldprotocol/   Field Protocol (C++), depends on microbus. Also built as the
                   masterNodeSystem shared library the Python daemon loads.
  stm32/           STM32 glue binding the protocols to real SPI hardware
                   (stm32F1SpiMaster, stm32Node). Boards reach this via a
                   Core/stm32 symlink.

daemon/          Python daemon (the PC side). Opens the USB serial port, runs
                   board discovery, and drives tiles over the Field Protocol.
                   src/makertiles/ is the package; tests/ holds its test suites.

tests/system/    Full C stack (node + master) over the real MicroBus, in-process.

tools/           Helper scripts (e.g. logparser.py).
```

## The PC daemon

The daemon is a Python package (`makertiles`, src-layout under `daemon/`). At a
high level you point it at a serial port and it hands you back the discovered
tiles:

```python
import makertiles

tiles, manager = makertiles.start(port_name="/dev/ttyUSB0")

tiles.led_strip.colour = makertiles.red   # set an output field
position = tiles.dial.position             # read an input field
```

It can drive the C protocol two ways: over **serial** to real hardware in
production, or — in tests — by loading the `masterNodeSystem` shared library
directly via `ctypes`, so the real Python daemon exercises the real C protocol
without any hardware attached. That same library is what catches drift between
the C and Python sides of the wire contract.

Optional extras: `Pillow` (`images`) for the screen image-drawing helpers.

### Wireless screen walk test

Leave USB and the controller at the computer. Power the agent and its
320 × 240 screen from the Battery tile with automatic sleep disabled.
Close any other program using the USB tile. From this repository root
with Python 3.9+ and pyserial installed, run

```sh
PYTHONPATH=daemon/src python3 -m makertiles.walk_test
```

Use `--port DEVICE` to select a USB tile or `--uid 0x48001c58315008` to
select a particular screen. The test takes over the screen, sets scaling
to 1 and uses its 80-pixel stream and 2,300-byte command queue. Check the
screen is on the agent before starting. A directly wired screen would
measure the wired path instead.

1. Stay close until CAL changes to a percentage. The reference is the
   median of five full sampling intervals. Green means at least 80% of
   that frame rate, amber 50–79%, red below 50%. This measures application
   performance, not signal strength.
2. Walk the route, pausing for 20–30 seconds at each location. Note the
   time for comparison with the log. Try turning your body between the
   tiles, then return to the start.
3. Watch the moving stripe. A frozen stripe means updates stopped, so the
   figures on screen may be stale. The graph sweeps across 30 one-second
   samples with a white marker at the newest value. The computer keeps
   logging and retries the same screen UID after a timeout.
4. Stop with Ctrl+C or use `--duration 180` for a timed run including
   discovery. Each run creates `walk-YYYYMMDD-HHMMSS.csv` in the current
   directory. Use `--csv PATH` to choose a new file.

Each frame carries 80 × 16 RGB565 pixels. FPS counts updates confirmed
by a fresh empty-queue read. It does not measure LCD scanout. The kbps
figure counts only those pixels, with time for dashboard updates and
readbacks included. RTT, P95 and MAX use separate GET requests after
the queue drains. Each CSV row covers about a second and includes the
probe count. Missing latency samples are blank.

STALL counts gaps of at least 100 ms between confirmed frames. The CSV
also counts the subset reaching 500 ms as `severe`. LOST counts gaps
reaching two seconds, including host or USB interruptions. Each gap
counts once per threshold. On recovery, `recovery_s` gives the full gap
between successful frames, including rediscovery. All counts persist
across reconnects.

## Building and testing

The C components and the Python daemon build in one CMake tree, and every test
suite runs from a single command:

```bash
./build_and_test.sh
```

This configures, builds (MicroBus, the Field Protocol + its shared library, and
the system test), then runs `ctest`. Python test deps (`pytest`, `pyserial`) are
installed automatically if missing.

To re-run only the failures, verbosely:

```bash
ctest --test-dir build --rerun-failed --output-on-failure
```

### Test suites

| CTest name           | What it covers                                              |
|----------------------|-------------------------------------------------------------|
| `microbus_unit` | Queue capacity, packet validation, sequence wraparound, acknowledgements and retries. |
| `microbus_interrupts` | Cortex-M interrupt mask restoration and resets during packet reads and writes using simulated CMSIS calls. |
| `fieldprotocol_unit` | Fragmentation, permissions, malformed frames, flow control and request cleanup with a mock bus. |
| `system_integration` | Node and master protocol stacks over simulated links with up to 49 nodes. |
| `system_recovery` | Packet loss, CRC errors, duplicate write detection and reconnects with one and four scheduled slots. |
| `system_outages` | Nine boards disconnect and rejoin in groups while the remaining boards exchange data. |
| `python_unit` | Wire formats, numeric limits, raw bytes and native reply handling. |
| `python_integration` | The Python daemon driving the native protocol through the shared library. |

To reproduce a system test failure, use the seed printed by the failing test
in place of 123 and run the following command from the project root.

```bash
FP_TEST_SEED=123 ctest --test-dir build -L system --output-on-failure
```

The system tests simulate packet transfers on the host. Verifying interrupt
timing and DMA behaviour on the STM32 requires hardware.

The firmware board projects under `firmware/Boards/` are separate
STM32CubeIDE/CMake projects and are **not** part of the host build above — they
are flashed to real tiles. See `firmware/Documents/NewBoardSetup.txt` for the
per-board hardware and firmware bring-up checklist.

## Building firmware for a tile

Each `firmware/Boards/<Tile>/` directory is its own STM32 project (`.ioc` for
CubeMX, a linker script for the target part, and CubeIDE debug launch configs).
Nodes are generally STM32G030; the USB master is an STM32F103. The protocol
sources are shared into each board via symlinks (`Core/stm32`,
`Core/Libraries`, etc.) rather than copied — see the setup checklist for the
exact links and the required SPI/timer/interrupt peripheral configuration.

## License

Released under the [MIT License](LICENSE).

