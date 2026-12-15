# Battery v0.10

Build with `make -C firmware/Boards/Battery` from the repository root.
The G030F6 uses 30 KiB for firmware and the final 2 KiB at 0x08007800
for settings. Start with an erased settings page if the previous image
occupied it. Mass erase clears the automatic policy.

Battery must be the only supply feeding the shared 5 V rail. PA3 switches
the entire output including any Wireless agent. Battery stays powered
from INT_5V. The boost converter stays enabled. Wireless cannot receive
commands while off. Attached boards cold boot when power returns.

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
A held button or an edge during the 50 ms discharge delay counts as a wake.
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
   Static RAM including alignment uses 3,920 of 8,192 bytes.
