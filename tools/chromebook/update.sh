#!/bin/bash
# Altheon for Chromebook: installs or updates everything, adds the launcher icon, and starts it.
#   curl -fsSL https://raw.githubusercontent.com/ycamp78/ultron-panel/main/tools/chromebook/update.sh | bash
# Phone app too (installs Tailscale, asks you to sign in once):
#   curl -fsSL https://raw.githubusercontent.com/ycamp78/ultron-panel/main/tools/chromebook/update.sh | bash -s phone
set -e
need=""
for p in python3 python3-yaml python3-qrcode adb curl; do dpkg -s "$p" >/dev/null 2>&1 || need="$need $p"; done
if [ -n "$need" ]; then
  echo "== Installing what Altheon needs:$need =="
  sudo apt-get update -qq && sudo apt-get install -y -qq $need >/dev/null
fi
t=$(mktemp -d); cd "$t"
echo "== Downloading the latest Altheon =="
curl -fsSL https://codeload.github.com/ycamp78/ultron-panel/tar.gz/main | tar xz --wildcards 'ultron-panel-main/services/vision-service/*'
src=ultron-panel-main/services/vision-service; dest="$HOME/altheon-app"
mkdir -p "$dest"
cp "$src"/*.py "$src"/personas.json "$dest"/
rm -rf "$dest/stage"; cp -r "$src/stage" "$dest/"
cd; rm -rf "$t"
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
if [ "$1" = "phone" ]; then
  if ! command -v tailscale >/dev/null; then
    echo "== Installing Tailscale (for the phone app) =="
    curl -fsSL https://tailscale.com/install.sh | sh
  fi
  echo "== Sign in to Tailscale: open the link below (same account as on your phone) =="
  sudo tailscale up --operator="$USER" --hostname=altheon || true
fi
pkill -f altheon_windows.py || true; sleep 1
mkdir -p "$HOME/.config/Altheon"
nohup python3 "$dest/altheon_windows.py" >> "$HOME/.config/Altheon/altheon.log" 2>&1 &
sleep 4
echo "== Altheon is ready. Open it from the Launcher (Linux apps -> Altheon). Close any old Altheon tab. =="
