#!/bin/bash
# Altheon for Chromebook: get the latest version and restart it.
#   curl -fsSL https://raw.githubusercontent.com/ycamp78/ultron-panel/main/tools/chromebook/update.sh | bash
set -e
t=$(mktemp -d); cd "$t"
echo "== Downloading the latest Altheon =="
curl -fsSL https://codeload.github.com/ycamp78/ultron-panel/tar.gz/main | tar xz --wildcards 'ultron-panel-main/services/vision-service/*'
src=ultron-panel-main/services/vision-service; dest="$HOME/altheon-app"
mkdir -p "$dest"
cp "$src"/altheon_windows.py "$src"/desk_agent.py "$src"/vision_service.py "$src"/doorstep.py "$src"/hub.py "$src"/stage.py "$src"/personas.json "$dest"/
rm -rf "$dest/stage"; cp -r "$src/stage" "$dest/"
cd; rm -rf "$t"
pkill -f altheon_windows.py || true; sleep 1
mkdir -p "$HOME/.config/Altheon"
nohup python3 "$dest/altheon_windows.py" >> "$HOME/.config/Altheon/altheon.log" 2>&1 &
sleep 4
echo "== Altheon updated and restarted. If the old Altheon tab is still open, close it. =="
