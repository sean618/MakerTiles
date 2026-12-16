# Battery v0.6, v0.7 and v0.10

Build with `make -C firmware/Boards/Battery` from the repository root.
The G030F6 uses 30 KiB for firmware and the final 2 KiB at 0x08007800
for settings. Start with an erased settings page if the previous image
occupied it. Mass erase clears the automatic policy.

Battery must be the only supply feeding the shared 5 V rail. PA3 switches
the entire output including any Wireless agent. Battery stays powered
from INT_5V. Wireless cannot receive commands while off. Attached boards
cold boot when power returns.

On [v0.7](../../../hardware/Boards/Battery/v0.7/README.md) PC15 controls
the boost converter. Configure it open drain with no internal pull. R18
pulls it to the switched cell voltage, which can exceed VDD. Leave PC15
released at boot and during normal operation. It is unconnected on v0.6
and v0.10, where the boost converter always runs with the switch on.
The first voltage sample waits 350 ms for the v0.7 divider to settle.

## Battery estimate

The gauge assumes a single 4.2 V Li-ion cell. It needs no capacity, part
number or saved charge history. It estimates charge from terminal voltage
and cannot measure remaining mAh. It does not control the charger.

The ADC takes a sample every 40 ms while awake. Each new sample contributes
one eighth of the filtered voltage and current. The display interpolates
between the voltage points in `firmware/Libraries/batteryGauge.h` and
suppresses one-point fluctuations. During charging the estimate tops out
at 95%. Stable standby for 2.2 seconds with at least 4050 mV qualifies as
charge complete. With both charger signals inactive, 4200 mV maps to 100%.

| Read-only field | Meaning |
| --- | --- |
| `battery_present` | A plausible switched voltage with no detected empty-socket pulses or conflicting charger signals. Initially false while active charger signals settle. An open switch can look like a missing cell. |
| `level` | Estimated percent. Ignore when `battery_present` is false, even if voltage looks valid. |
| `charging`, `charged` | Qualified charger states. Both are false when presence is unconfirmed. |
| `voltagemv`, `currentma` | Filtered readings before compensation. |
| `wake_mv` | Voltage before PA3 restores the downstream load. Zero at cold boot or on sampling failure. The Battery tile itself still draws power. |
| `sag_mv` | Voltage correction currently added for the percentage estimate only. |

After sleep, the gauge compares the wake reading with the filtered reading
after 400 ms under load. It requires at least 25 mA and a drop of at most
200 mV. It scales the correction with current, limited to 1 ohm and 200 mV.
It discards the estimate on charger transitions, implausible voltage or
after 15 seconds. This short-lived estimate includes wiring losses.

## FieldProtocol

The host addresses Battery like any other tile. One-shot requests clear on
wake or reset. Timed sleep always permits early button wake.

| Field | Meaning |
| --- | --- |
| `sleep_seconds` | Request 1–65,535 seconds off. Larger values clamp. Zero cancels a pending timed request. |
| `sleep_until_button` | True requests button-only sleep, taking priority over timers. False cancels it before shutdown. |
| `default_sleep_seconds` | Automatic sleep duration, capped at 65,535 seconds. Zero disables cycling by default. |
| `awake_timeout_seconds` | Awake window from startup or wake, including discovery. Defaults to 30 seconds, clamped to 1–3,600. |
| `wake_reason` | Read-only. 0 cold boot, 1 timer, 2 button, 3 sleep failure. |
| `wake_count` | Successful wakes since cold boot. |
| `last_awake_ms` | Last awake interval before shutdown, including response grace. |

For a one-shot test write `battery.sleep_seconds = 60`. For automatic
cycling set `battery.awake_timeout_seconds = 30` first, then
`battery.default_sleep_seconds = 600`. Only these two policy fields
persist across reset. Setting the default after an already elapsed awake
window starts shutdown immediately. Allow enough time for radio discovery
and a host write to disable cycling. Automatic cycling works without a host.

Battery gives responses 250 ms to leave, extending to two seconds while
local Microbus TX remains queued. This cannot guarantee remote delivery.
It stops protocol and ADC DMA, arms PA0 falling-edge detection and switches
PA3 low. R20 holds Interrupt5V high until a passive button pulls it low.
After 50 ms for rail discharge, PC15 pulls U5 EN low. The MCU enters
Stop 1 with the ADC regulator off and the bus and charger pins in analog
mode. A held button or an edge during the delay counts as a wake.
On wake the driver releases PC15, waits 10 ms, restores and calibrates
the ADC, then samples the cell before asserting PA3 and restarting the bus.
A wake conversion timeout records an assertion and allows power to return.
The shared line cannot identify the button. Power cycling Battery manually
also recovers from button-only sleep if there is no working switch.

## Bench checks

1. Start with a timed request and scope PA3, PA0 and the connector supply.
   Check that 5 V falls far enough for a clean reboot and PA0 stays high
   without a press. Check for leakage or back-power through the bus.
2. Press and release during sleep, hold through shutdown, then let a timer
   expire. Refresh discovery and check the reason, counter, ADC readings,
   protocol communication and radio rejoin each time. Verify button-only
   operation after confirming the physical interrupt path.
3. Disconnect the controller and test repeated automatic cycles. Check
   current at the cell, LSI timer drift, stack high-water and clock recovery.
   The command-line image reserves 512 bytes for heap and 1,024 for stack.
   Static RAM including alignment uses 4,176 of 8,192 bytes.
