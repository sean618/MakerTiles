# Firmware tests

Each executable links one board so the production globals and HAL callbacks
have the same owners as on the MCU. Run from the repository root.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build -L firmware --output-on-failure
```

To add a board, create a lowercase test source with a main function, then
register it in CMake. For example, `add_board_test(Temperature temperatureSensor hdc1080)`
uses the Temperature project's Core directory and both named library sources.
The board's own `project.h` selects the modules. A test-only definition such
as `TEST_BATTERY` can select peripheral substitutes in the support headers.

Call `boardInit()` once and use `advanceTime(ms)` to run one foreground loop
at the new tick. Drive asynchronous events such as ADC completion explicitly.
The fake transport captures the tables registered by `protocolInit()`.
Use `readField<T>` and `writeField<T>` for scalar fields backed by storage.
They check permissions and sizes. Tests that need packet encoding, field
callbacks or wireless routing belong in the system suite.

The Temperature test responds to actual I2C transactions. The Battery test
checks output pins and supplies a wake event at the STOP entry point.
This verifies the code's decisions and sequencing. Electrical behaviour,
actual STOP current, RTC drift and interrupt timing require hardware tests.
