"""Generate a private WPA2 network once per pair of boards."""
import secrets
from pathlib import Path

path = Path("src/pair.h")
if not path.exists():
    with path.open("x") as config:
        config.write(f'#define PAIR_SSID "MakerTiles-{secrets.token_hex(5)}"\n')
        config.write(f'#define PAIR_KEY "{secrets.token_hex(24)}"\n')
    path.chmod(0o600)

# Compile the same endpoint and protocol as the other boards.
Import("env")
env.BuildSources("$BUILD_DIR/fields", "../../Libraries", src_filter=["+<wireless.cpp>"])
env.BuildSources("$BUILD_DIR/bus", "../../../protocol/microbus/src", src_filter=["+<microbus.cpp>"])
