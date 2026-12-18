#!/bin/bash
# Run from a MakerTiles checkout as the Raspberry Pi desktop user.
set -euo pipefail

if (( EUID == 0 )); then
    echo "Run this installer as the desktop user without sudo." >&2
    exit 1
fi
cd "$(dirname "$0")/.."
systemctl --user show-environment >/dev/null
app="$HOME/.local/share/makertiles-studio"
config="${XDG_CONFIG_HOME:-$HOME/.config}"
unit="$config/systemd/user/makertiles-studio.service"
editor=tools/studio/node_modules/codemirror
assets=(LICENSE lib/codemirror.css lib/codemirror.js mode/python/python.js)

# A prepared checkout can be installed without npm or Internet access.
prepared=true
for file in "${assets[@]}"; do
    if [[ ! -s "$editor/$file" ]]; then prepared=false; fi
done
packages=()
if ! /usr/bin/python3 -c 'import serial' 2>/dev/null; then packages+=(python3-serial); fi
if ! command -v chromium >/dev/null; then packages+=(chromium); fi
if [[ $prepared == false ]] && ! command -v npm >/dev/null; then packages+=(npm); fi
if (( ${#packages[@]} )); then
    sudo apt-get update
    sudo apt-get install -y --no-install-recommends "${packages[@]}"
fi
if [[ $prepared == false ]]; then
    npm --prefix tools/studio ci --ignore-scripts --no-audit --no-fund
fi
if ! id -nG "$USER" | grep -qw dialout; then
    sudo usermod -aG dialout "$USER"
    echo "Reboot to apply serial port access."
fi
if [[ $(loginctl show-user "$USER" -p Linger --value) != yes ]]; then
    sudo loginctl enable-linger "$USER"
fi

umask 077
changed=false
copy_file() {
    if ! cmp -s "$1" "$2"; then
        install -Dm600 "$1" "$2"
        changed=true
    fi
}

for file in daemon/src/makertiles/*.py tools/studio.py tools/studio/{worker.py,preview.py,*.html,*.css,*.js,*.png,*.json}; do
    copy_file "$file" "$app/$file"
done
for file in "${assets[@]}"; do
    copy_file "$editor/$file" "$app/$editor/$file"
done
mkdir -p "$HOME/MakerTilesScripts"
# Keep edits to the example when upgrading Studio.
if [[ ! -e "$HOME/MakerTilesScripts/climate.py" ]]; then
    install -m600 tools/studio/examples/climate.py "$HOME/MakerTilesScripts/climate.py"
fi
copy_file tools/studio/makertiles-studio.service "$unit"
# Updating the desktop launcher alone should leave running scripts alone.
install -Dm600 tools/studio/open_desktop.py "$app/tools/studio/open_desktop.py"
mkdir -p "$config/autostart"
cat > "$config/autostart/makertiles-studio.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=MakerTiles Studio
Exec=/usr/bin/python3 "$app/tools/studio/open_desktop.py"
Terminal=false
EOF

systemctl --user daemon-reload
systemctl --user enable makertiles-studio.service
if [[ $changed == true ]]; then
    systemctl --user restart makertiles-studio.service
else
    systemctl --user start makertiles-studio.service
fi
echo "Studio starts at boot and opens on desktop login."
