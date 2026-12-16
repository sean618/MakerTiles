# Temperature v0.5

Import this directory as the existing **Temperature** project in STM32CubeIDE.
The launch profile selects ST-LINK 0669. Confirm the probe is wired to the
Temp tile before programming. For a command-line build with Arm GCC on PATH,
run `make -C firmware/Boards/Temperature` from the repository root. Flash
`build/Temperature.bin` at `0x08000000`.

The STM32G030F6 uses I2C1 on PB8 (SCL) and PB9 (SDA). The default driver
checks the [HDC1080](https://www.ti.com/lit/ds/symlink/hdc1080.pdf) at
address 0x40 and starts a paired 14-bit conversion once per second.
The earlier v0.1 PCB uses a TMP102. Define `TEMP_V01` for both C and C++
in a clean build to select that driver.

## Check a v0.5 board

Connect to a USB master and refresh discovery. Find `temperatureSensor`
and read the four consecutive fields together to get a consistent sample.

| Field | Expected result |
| --- | --- |
| `temperature` | Degrees Celsius |
| `humidity` | Relative humidity in percent |
| `sample_count` | Increments once per successful conversion |
| `sensor_errors` | Counts failed acquisitions and ID checks |

Before the first valid sample and following a failure both readings are
NaN. The tile keeps serving MicroBus requests and retries after one second.
Confirm that the sample count advances, the error and assertion counters
remain zero and both readings respond to a change in the environment.
