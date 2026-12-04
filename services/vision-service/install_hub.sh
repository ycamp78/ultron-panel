#!/usr/bin/env bash
# Altheon home hub: one-command setup on a Raspberry Pi (Raspberry Pi OS 64-bit)
# or any Debian/Ubuntu computer. Run from this folder:   bash install_hub.sh
# It installs what the hub needs, then starts it now and at every boot.
set -euo pipefail
DIR="$(cd "$(dirname "$0")" && pwd)"
echo "== Altheon hub setup in $DIR =="

sudo apt-get update
sudo apt-get install -y python3 python3-venv python3-pip ffmpeg adb bluez pulseaudio-utils \
    cmake build-essential libopenblas-dev || true
sudo apt-get install -y chromium || sudo apt-get install -y chromium-browser || true

python3 -m venv "$DIR/.venv"
"$DIR/.venv/bin/pip" install --upgrade pip
"$DIR/.venv/bin/pip" install pyyaml numpy opencv-python-headless
"$DIR/.venv/bin/pip" install face_recognition || echo "(face recognition skipped: it can be added later)"
"$DIR/.venv/bin/pip" install pychromecast blinkpy aiohttp || true

# Keys and the panel token: kept in a file only this user can read.
ENVF="$DIR/.env"
if [ ! -f "$ENVF" ]; then
  read -rp "Token for the panel (the same one you type on the panel setup page): " TOK
  read -rp "OpenAI API key (optional, Enter to skip): " OAI
  read -rp "ElevenLabs API key (optional, Enter to skip): " ELK
  umask 077
  printf 'ALTHEON_VISION_TOKEN=%s\nOPENAI_API_KEY=%s\nELEVENLABS_API_KEY=%s\n' "$TOK" "$OAI" "$ELK" > "$ENVF"
fi

IP="$(hostname -I | awk '{print $1}')"
sed -i "s#public_url: http://[0-9.]*:8099#public_url: http://$IP:8099#" "$DIR/config.yaml" || true

sudo tee /etc/systemd/system/altheon-hub.service >/dev/null <<EOF
[Unit]
Description=Altheon home hub (cameras, speakers, projector stage)
After=network-online.target bluetooth.target
Wants=network-online.target

[Service]
User=$USER
WorkingDirectory=$DIR
EnvironmentFile=$ENVF
Environment=DISPLAY=:0
ExecStart=$DIR/.venv/bin/python $DIR/vision_service.py
Restart=always
RestartSec=5

[Install]
WantedBy=multi-user.target
EOF
sudo systemctl daemon-reload
sudo systemctl enable --now altheon-hub
sleep 3
echo
echo "== Done. On the panel setup page, set the vision service address to: http://$IP:8099"
echo "== The stage link for projectors and tablets:"
sudo journalctl -u altheon-hub -n 50 --no-pager | grep -o "http://[^ ]*/stage?k=[^ ]*" | tail -1 || true
echo "== Edit cameras in $DIR/config.yaml, then: sudo systemctl restart altheon-hub"
