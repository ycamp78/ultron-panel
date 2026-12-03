#!/usr/bin/env python3
"""Turn an ESP-IDF build into the two one-click installers.

usage: make_release.py <build dir> <dist dir> <version>

dist/web/      install page (ESP Web Tools) + manifest.json + firmware parts
dist/windows/  Install Altheon.bat + flash_args + firmware parts (+ esptool.exe, added by CI)

Settings (Wi-Fi, keys, people) live in the nvs partition, which is never written,
so reinstalling or updating keeps them.
"""
import csv, json, shutil, sys
from pathlib import Path

build, dist, version = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
root = Path(__file__).resolve().parents[2]

fa = json.loads((build / "flasher_args.json").read_text())
parts = {int(off, 16): rel for off, rel in fa["flash_files"].items()}

# The avatar art partition is flashed by `idf.py flash`; make sure it is included.
avatars = root / "components/altheon_avatar/assets/avatars.bin"
table = build / "partition-table.csv"
if table.exists() and avatars.exists() and not any("avatars" in r for r in parts.values()):
    for row in csv.reader(l for l in table.read_text().splitlines() if l.strip() and not l.startswith("#")):
        if row and row[0].strip() == "avatars":
            off = int(row[3].strip(), 0)
            (build / "avatars").mkdir(exist_ok=True)
            shutil.copy(avatars, build / "avatars/avatars.bin")
            parts[off] = "avatars/avatars.bin"

# Never touch settings: refuse anything that overlaps the nvs partition (0x9000-0xF000).
for off in parts:
    assert not (0x9000 <= off < 0xF000), f"refusing to write over settings at {off:#x}"

fs = fa.get("flash_settings", {})
web, win = dist / "web", dist / "windows"
for d in (web / "firmware", win):
    d.mkdir(parents=True, exist_ok=True)

manifest = {"name": "Altheon", "version": version, "new_install_prompt_erase": False,
            "builds": [{"chipFamily": "ESP32-S3", "parts": []}]}
lines = [f"--flash_mode {fs.get('flash_mode','dio')} --flash_freq {fs.get('flash_freq','80m')} "
         f"--flash_size {fs.get('flash_size','16MB')}"]
for off in sorted(parts):
    src = build / parts[off]
    name = src.name
    shutil.copy(src, web / "firmware" / name)
    shutil.copy(src, win / name)
    manifest["builds"][0]["parts"].append({"path": f"firmware/{name}", "offset": off})
    lines.append(f"{off:#x} {name}")
    print(f"  {off:#08x}  {name}  ({src.stat().st_size // 1024} KB)")

(web / "manifest.json").write_text(json.dumps(manifest, indent=2))
page = (root / "tools/web/index.html").read_text().replace("{{VERSION}}", version)
(web / "index.html").write_text(page)
(win / "flash_args").write_text("\n".join(lines) + "\n")
bat = (root / "tools/windows/Install Altheon.bat").read_text().replace("{{VERSION}}", version)
(win / "Install Altheon.bat").write_bytes(bat.replace("\r\n", "\n").replace("\n", "\r\n").encode())
print(f"Altheon {version}: {len(parts)} parts packaged")
