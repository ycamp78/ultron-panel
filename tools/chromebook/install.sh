#!/bin/bash
# Altheon for Chromebook: installs into the Chromebook's Linux and adds an "Altheon" icon to the launcher.
set -e
cd "$(dirname "$0")"
echo "== Installing what Altheon needs (asks nothing, takes a minute) =="
sudo apt-get update -qq
sudo apt-get install -y -qq python3 python3-yaml python3-qrcode adb >/dev/null
dest="$HOME/altheon-app"
rm -rf "$dest"; mkdir -p "$dest"; cp -r app/. "$dest/"
mkdir -p "$HOME/.local/share/applications"
cat > "$HOME/.local/share/applications/altheon.desktop" <<DESK
[Desktop Entry]
Type=Application
Name=Altheon
Comment=Altheon, Buddy, Bob, Faye, Maya and Cassie
Exec=python3 $dest/altheon_windows.py
Icon=$dest/stage/icon.png
Terminal=false
Categories=Utility;
DESK
echo "== Done. Altheon is starting; next time open it from the launcher (Linux apps -> Altheon) =="
pkill -f altheon_windows.py || true; sleep 1
mkdir -p "$HOME/.config/Altheon"
nohup python3 "$dest/altheon_windows.py" >> "$HOME/.config/Altheon/altheon.log" 2>&1 &
sleep 4
