# MakerTiles tools

## Handheld temperature logger

Connect USB and the controller to the PC. Use one wireless agent with Temp
v0.5, a 320 × 240 Screen and Battery. From the repository root with Python
3.9+ and pyserial installed, set BATTERY_UID to your Battery tile’s hexadecimal hardware ID.

```sh
PYTHONPATH=daemon/src python3 tools/temperature_logger.py --battery-uid "$BATTERY_UID" --csv ../temperature-auto.csv
```

The logger configures Battery to stay awake for six seconds and sleep for
54 seconds. The settings persist through power cycles. The first setup
may cut short the initial display if Battery has already been on for six
seconds. Battery also allows 250 ms for responses, up to two seconds for
pending traffic. RTC drift and discovery time affect the sampling interval.

Keep the PC awake to capture each wake. A missed connection leaves a gap
in the CSV and Battery continues cycling. The logger clears the temperature
and level after two seconds when the remaining awake window allows it.
The CSV includes UTC time, temperature in Celsius, battery percentage and
millivolts, wake count, sensor and Battery IDs, previous awake duration
(`last_awake_ms`, zero on cold boot) and the awake current reported by the
tile (`currentma`). This current sample cannot measure sleep consumption.
An unconfirmed battery leaves the percentage blank. Use a new file for
this format and `--port DEVICE` if more than one USB tile is present.

Ctrl+C stops logging only. To stop automatic cycling, stop the logger
and run the following command. Leave the handheld powered until the
command confirms that the setting has been cleared.

```sh
PYTHONPATH=daemon/src python3 tools/temperature_logger.py --battery-uid "$BATTERY_UID" --disable-auto-sleep
```

## Wireless screen walk test

Leave USB and the controller at the computer. Power the agent and its
320 × 240 screen from the Battery tile with automatic sleep disabled.
Close any other program using the USB tile. From this repository root
with Python 3.9+ and pyserial installed, run

```sh
PYTHONPATH=daemon/src python3 tools/walk_test.py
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
