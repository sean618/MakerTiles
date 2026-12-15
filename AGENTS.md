# MakerTiles engineering guidance

Omit references to ChatGPT or AI involvement from commit messages and descriptions unless Sean explicitly requests them.

## Before implementing

Sean wants changes designed around the existing system. Optimise for clear responsibilities, reuse, reliability and ease of maintenance. Diff size is a poor measure of any of these. When the right change involves extracting a shared component or improving an interface across several callers, do that within the task's scope. Keep unrelated cleanup separate.

1. Read a comparable end-to-end implementation before writing code. For firmware, follow startup, board setup, the device library, protocol integration and tests. Check the actual target MCU, PCB revision, pin assignments and memory limits.
2. Identify who owns each piece of state, who calls it and when, including interrupts. Trace one successful transaction and a failure or reset. For a new feature, explain where it fits and why before substantial edits.
3. Look for an existing driver, protocol mechanism or test harness. If it almost fits, identify the precise mismatch. Consider extracting the reusable part before adding another implementation. Explain significant departures and the evidence behind them.
4. Check repository boundaries with `git rev-parse --show-toplevel` and `git remote -v`. The standalone historical Microbus repository is at `~/Documents/PiPieces/microbus` on Sean's machine. The active C++ copy here is under `protocol/microbus`. Check both when investigating past design decisions.

## Firmware structure

Use `firmware/Boards/Temperature` as a simple reference, `firmware/Boards/IMU` for a device with several pins, and `firmware/Boards/USB` for the master. Compare with the closest current board if these examples change.

- Keep the board usable in STM32CubeIDE. Preserve the board's own CubeMX configuration, startup, linker settings and generated HAL setup. Keep hand edits in generated files inside the user-code regions. A command-line build should exercise the same target configuration.
- Keep `Core/Src/board.cpp` focused on composition. Follow the existing `extern "C"` hooks `boardInit()` and `boardLoop()`. Pass handles and pin assignments into modules here. Declare the board identity, field tables and diagnostics alongside the board wiring. Keep module enables and board-specific buffer sizes in `Core/Inc/project.h`.
- Put device behaviour and associated field tables in `firmware/Libraries`. Read `temperatureSensor.cpp` and its header for the init/loop interface, driver state and FieldProtocol conventions. Check where the board's Core symlinks point before editing shared files.
- Keep STM32 transport and peripheral details in drivers. Read `protocol/stm32/stm32Node.cpp` and `stm32F1SpiMaster.cpp` for SPI/DMA ownership, callback routing, high-impedance bus release, error recovery and diagnostics. Prefer the project's HAL conventions. Isolate any register-level fast path and document the timing, peripheral or memory constraint that justifies it.
- Keep portable state machines, packet handling, scheduling and policy under `protocol/`. Make them executable on the host with simulated time and I/O. Use the same logic in firmware and simulation. Keep application field definitions and board-specific RAM profiles out of generic Microbus.

## Implementation and verification

- Follow nearby naming, layout and error handling. Use descriptive names, explicit units and named hardware constants. Keep control flow easy to step through. Explain timing assumptions, ownership and invariants where they matter.
- For each shared buffer, account for DMA lifetime, interrupt preemption, queue saturation, cancellation and reconnect. Bound peripheral waits and define recovery. Check timer rollover, lost IRQs and stale state after a role change. Reuse the existing Microbus sequencing, ACKs and flow control unless a demonstrated requirement warrants a change.
- Measure flash and RAM on the actual ARM build. Count shared storage, packet pools, stack including interrupt nesting and any heap use. Distinguish linker reservations from measured runtime headroom.
- Add focused regression tests and exercise the real integration path in `tests/system` where applicable. Include failure and recovery, not just startup. Build affected boards and distinguish simulation results, linked firmware and evidence from physical hardware.

## Wireless

Follow the current Wireless Cube project and its own G030F6 linker script. The standalone main in dbbe90f is historical. For a change, trace Core/Src/board.cpp through Libraries/wireless.cpp and the relevant driver or portable state machine. Core/Inc/wirelessConfig.hpp is shared with tests/system/wireless.cpp. Keep role transitions outside interrupts and stop DMA before reusing the role storage. SPI1 must stay passive until master detection completes and an agent has a radio assignment.

Keep the module and field implementation in Libraries/wireless.cpp with declarations in wireless.h. The host test compiles that source directly. Use the board's CubeG0 RTC and PWR HAL support for timed sleep. Measure any proposed low-level alternative against the linked image first.

Check both ARM builds and the wireless system simulation. The linked target is close to 32 KiB flash. Verify timing, contention, clock recovery, RTC wake, sleep current and stack use on hardware before claiming bench results.
