# MakerTiles tools

## MakerTiles Studio

Run from the repository root with Python 3.9+ on macOS or Linux. Install
CodeMirror once per checkout using npm. Studio serves the installed files
locally and works offline after setup. No Node.js process runs with Studio.

```sh
npm --prefix tools/studio ci
```

To try the editor on a laptop without any boards, run

```sh
PYTHONPATH=daemon/src python3 tools/studio.py --preview --open
```

Click **Run** to see the starter script print temperatures, then **Stop**.
Preview simulates a selection of Temperature, Battery and Screen fields.
Python itself runs locally with your account's permissions. Only run trusted
scripts. CodeMirror’s MIT license is available at `/vendor/LICENSE` in Studio.

### Install on Raspberry Pi OS Desktop

From the repository root on the Pi, run this as the desktop user.

```sh
./tools/install_studio.sh
```

The installer requests sudo only for missing system packages, serial group
membership or enabling the user service at boot. It installs Chromium and
pyserial if needed. If the CodeMirror files are missing, it installs npm if
needed and runs the locked install. For offline installation, prepare the
checkout with `npm --prefix tools/studio ci`, include the ignored
`tools/studio/node_modules/codemirror` directory when copying it, and have
Chromium and python3-serial already installed on the Pi.

The server starts immediately and at each boot, even before desktop login.
The desktop opens Studio in a dedicated Chromium window at login. To have it
appear without typing a password, the Pi must already be configured to log
in to the desktop automatically. The installer leaves login settings alone.
Anyone with access to an unlocked desktop can run scripts as that user.

The launcher waits up to 60 seconds for the authenticated server to respond.
Its separate Chromium profile uses the basic password store to avoid a keyring
prompt on automatic login. Use this window only for Studio. To reopen it
from a terminal on the Pi desktop, run

```sh
python3 ~/.local/share/makertiles-studio/tools/studio/open_desktop.py
```

Re-run the installer to update the installed copy. Stop any running script
first because a changed service or application restarts Studio and changes
the private URL. Saved scripts stay in `~/MakerTilesScripts`. If the installer
added your account to `dialout`, reboot before using the serial port.

To check startup, use

```sh
systemctl --user status makertiles-studio
journalctl --user -u makertiles-studio -b
```

To disable desktop auto-open and stop automatic server startup, run

```sh
rm -f "${XDG_CONFIG_HOME:-$HOME/.config}/autostart/makertiles-studio.desktop"
systemctl --user disable --now makertiles-studio
```

### Use the Pi from your laptop

Connect the USB master to the Pi. Stop any other program using that port.
End your laptop preview with Ctrl+C to free port 8765. From your laptop,
open an SSH tunnel, substituting your SSH username and Pi hostname.

```sh
ssh -L 8765:127.0.0.1:8765 pi@raspberrypi.local
```

For the installed service, print the current link in the SSH session.

```sh
tail -n 1 "$XDG_RUNTIME_DIR/makertiles-studio.url"
```

Open the complete private URL in your laptop browser. Keep SSH running.
The server binds to loopback and generates a fresh access token each time
it starts. Anyone with the link and access to the port can execute Python
as that user. Keep the link private and the port off the public network.

For manual development without the service, install python3-serial and the
editor dependencies and run `PYTHONPATH=daemon/src python3 tools/studio.py`
from the repository root. Use `--port /dev/ttyACM0` to choose a specific
serial device or `--http-port` to change the web port and adjust the SSH
tunnel accordingly.

### Temperature and humidity monitor

The Pi installer adds [climate.py](studio/examples/climate.py) to **Load script**
if that name is free. Choose it and press **Run**. Studio supplies `tiles`.
Every 30 seconds it prints the node number, temperature and relative humidity
of each Temperature tile and redraws all online 320 × 240 Screen tiles.
It cycles through pages of six sensors. A dash means unavailable. An asterisk
marks cached or offline data, with the oldest sample age in the console.
A wireless tile that vanishes between reports stays listed for two minutes
after it was last seen. The monitor leaves sleep settings unchanged.

### Tile names and Wireless assignments

Use the pencil on a board to set its display name. Clear it to restore the
default. Studio saves these settings by hardware ID in `.studio-tiles.json`
in the scripts folder, shared by all browsers. Preview uses a separate
`.preview-tiles.json`. Names leave Python expressions and firmware unchanged.

For a sensor, screen or battery, select a Wireless tile in the same dialog.
This is a manual label. Discovery reports presence and sleep state but omits
the radio route. Update the assignment when you move a tile. Search for the
Wireless name to see its assigned boards, or choose **Unassigned** to clear it.

### Field graphs

Use the chart icon beside any field to expand or collapse its history.
Hover or drag over a chart to inspect individual timestamps. You can open
several graphs together. Studio keeps up to 600 snapshots per board in memory
on the host, independent of the monitor's 30-second print interval. Sleeping
and disconnected boards stay greyed out with their last values and graphs.
When the same board returns, its graph resumes after a gap, even if its node
number changed. Restarting Studio clears the readings and board history.

Boolean values plot as 0 and 1. For arrays choose an element in the selector.
The inspector reads at most one packet of elements per array per scan.
Text plots its character count and raw data plots its byte count. Stream
graphs use the most recent confirmed samples without consuming the script's
stream. Write-only fields explain why no readings are available.

### Working with scripts

- Drag the divider above Console or beside Boards to resize the panels.
  On narrow screens, Boards sits below the editor and its divider moves
  vertically. Focus a divider and use the arrow keys for keyboard control.
  Double-click or press Enter to reset it. The browser remembers panel sizes.

- The editor starts with an example for one Temperature board. Scripts
  already have `tiles` from the daemon. Avoid calling `makertiles.start()`
  again. Click a field to insert its Python expression. For duplicate boards,
  Studio inserts the unique name. To require a confirmed scalar sample,
  use e.g. `tiles.battery.read_fresh("level")`.
- The inspector refreshes discovery and readable scalar values about once
  per second, plus device response time. A dash indicates no fresh reading.
  It labels streams, arrays and write-only fields. Sleeping boards retain
  their field names. Hover a field for its Python path and write access.
- **Run** (Ctrl/⌘ + Enter) executes the editor contents without saving.
  Studio requires at least one online board, even for plain Python. If none
  are online, it prints a message in Console and keeps scanning. Connect or
  wake a board and press Run again. Preview provides simulated boards.
  One script runs at a time. The console shows the last 32,000 characters of
  stdout and stderr. Interactive stdin is unavailable. Closing the browser
  leaves the script running. **Stop** kills the worker immediately, so Python
  cleanup handlers may not run and hardware settings may persist. Studio
  reconnects after each run or USB loss. It never restarts a script automatically.
- **Save script** (Ctrl/⌘ + S) and **Load script** use `~/MakerTilesScripts`
  on the host running Studio. Use `--scripts PATH` to pick a different directory.
  Copy any laptop preview scripts you want on the Pi into its scripts directory.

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
