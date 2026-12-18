# MakerTiles engineering guidance

Omit references to ChatGPT or AI involvement from commit messages and descriptions unless Sean explicitly requests them.

## Before implementing

Sean wants changes designed around the existing system. Optimise for clear responsibilities, reuse, reliability and ease of maintenance. Diff size is a poor measure of any of these. When the right change involves extracting a shared component or improving an interface across several callers, do that within the task's scope. Keep unrelated cleanup separate.

1. Read a comparable end-to-end implementation before writing code. For firmware, follow startup, board setup, the device library, protocol integration and tests. Check the actual target MCU, PCB revision, pin assignments and memory limits.
2. Identify who owns each piece of state, who calls it and when, including interrupts. Trace one successful transaction and a failure or reset. For a new feature, explain where it fits and why before substantial edits.
3. Look for an existing driver, protocol mechanism or test harness. If it almost fits, identify the precise mismatch. Consider extracting the reusable part before adding another implementation. Explain significant departures and the evidence behind them.
4. Check repository boundaries with `git rev-parse --show-toplevel` and `git remote -v`. The standalone historical Microbus repository is at `~/Documents/MakerTiles/Archive/PiPieces/microbus` on Sean's machine. The active C++ copy here is under `protocol/microbus`. Check both when investigating past design decisions.

## Repository layout and documentation

- Keep the root README a high-level guide to the architecture, directory layout, build and test entry points. Link to detailed guides from there. Put script commands, equipment setups, CSV formats and run procedures in `tools/README.md`. Put board-specific wiring, settings and bench checks in the relevant board directory. Keep test harness instructions beside that harness.
- Check PCB schematics and revisions under `hardware/Boards/` and shared components under `hardware/Libraries/`. Match them to the project in `firmware/Boards/`. Check symlinks before treating files in separate board projects as independent copies.
- Keep standalone PC scripts under `tools/`. Run them from the repository root with `PYTHONPATH=daemon/src python3 tools/<script>.py`. Put reusable device operations in `daemon/src/makertiles/`. Follow `ui.py` for field access and `ui_methods.py` for screen operations. Keep experiment-specific timing, metrics and CSV handling in the script.
- Keep Python tests for the daemon and its tools together in `daemon/tests/` using `daemon/pyproject.toml`. Use the existing `python_unit` and `python_integration` targets. Avoid a second pytest configuration under tools.
- Keep Microbus and FieldProtocol component tests alongside their implementations under `protocol/`. Use `tests/firmware/` for host board tests and `tests/system/` for cross-component simulations. Register suites with the root CMake/CTest build.

## Firmware structure

Use `firmware/Boards/Temperature` as a simple reference, `firmware/Boards/IMU` for a device with several pins, and `firmware/Boards/USB` for the master. Compare with the closest current board if these examples change.

- Use STM32CubeIDE managed builds for all boards, including headless command-line builds. Only add a board-specific Makefile if the managed build cannot meet a concrete requirement.
- Preserve the board's own CubeMX configuration, startup, linker settings and generated HAL setup. Keep hand edits in generated files inside the user-code regions.
- Keep `Core/Src/board.cpp` focused on composition. Follow the existing `extern "C"` hooks `boardInit()` and `boardLoop()`. Pass handles and pin assignments into modules here. Declare the board identity and register module and diagnostic tables alongside the board wiring. Keep module enables and board-specific buffer sizes in `Core/Inc/project.h`.
- Define each device’s FieldProtocol entries and tables in its implementation file in `firmware/Libraries/`, beside the state they expose. For example, Battery fields belong in `battery.cpp`. Follow `imu.cpp`, `screen.cpp` and `temperatureSensor.cpp`. Declare the exported tables and init/loop interface in the matching header. The board’s `board.cpp` registers table pointers in wire order. Preserve existing field indices, including diagnostics.
- Do not create a separate fields header for a test. Compile the production module into the host test as Wireless and Battery do. Keep peripheral dependencies isolated so the same field definitions and permissions run on both targets.
- Keep STM32 transport and peripheral details in drivers. Read `protocol/stm32/stm32Node.cpp` and `stm32F1SpiMaster.cpp` for SPI/DMA ownership, callback routing, high-impedance bus release, error recovery and diagnostics. Prefer the project's HAL conventions. Isolate any register-level fast path and document the timing, peripheral or memory constraint that justifies it.
- Reserve `protocol/` for communication. This includes framing, routing, discovery, link scheduling and transport recovery. `protocol/stm32/` binds those protocols to STM32 peripherals. A transport exposes generic operations such as suspend and resume without depending on a particular device enable flag.
- Keep sensor drivers, board power policy, device-specific STM32 operations and field tables in `firmware/Libraries/`, including code that also runs on the host. Select the sensor driver in the board's `project.h` and expose a consistent module interface across PCB revisions. An ordinary new device should require no protocol changes.

## Implementation and verification

- Follow nearby naming, layout and error handling. Use descriptive names, explicit units and named hardware constants. Keep control flow easy to step through. Explain timing assumptions, ownership and invariants where they matter.
- For each shared buffer, account for DMA lifetime, interrupt preemption, queue saturation, cancellation and reconnect. Bound peripheral waits and define recovery. Check timer rollover, lost IRQs and stale state after a role change. Reuse the existing Microbus sequencing, ACKs and flow control unless a demonstrated requirement warrants a change.
- Measure flash and RAM on the actual ARM build. Count shared storage, packet pools, stack including interrupt nesting and any heap use. Distinguish linker reservations from measured runtime headroom.
- Add board tests in `tests/firmware/` using `add_board_test`. Compile the real board wiring, project configuration and production modules. Use small host substitutes for hardware and time in `tests/firmware/support/`. Keep shared transport and end-to-end scenarios in `tests/system/`. Include failure and recovery, not just startup. Build affected boards and distinguish simulation results, linked firmware and evidence from physical hardware.

## Wireless

Follow the current Wireless Cube project and its own G030F6 linker script. The standalone main in dbbe90f is historical. For a change, trace Core/Src/board.cpp through Libraries/wireless.cpp and the relevant driver or portable state machine. Core/Inc/wirelessConfig.hpp is shared with tests/system/wireless.cpp. Keep role transitions outside interrupts and stop DMA before reusing the role storage. SPI1 must stay passive until master detection completes and an agent has a radio assignment.

Keep the module and field implementation in Libraries/wireless.cpp with declarations in wireless.h. The host test compiles that source directly. Use the board's CubeG0 RTC and PWR HAL support for timed sleep. Measure any proposed low-level alternative against the linked image first.

Check both ARM builds and the wireless system simulation. The linked target is close to 32 KiB flash. Verify timing, contention, clock recovery, RTC wake, sleep current and stack use on hardware before claiming bench results.
