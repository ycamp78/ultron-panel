# Altheon for Windows
One program (Go, standard library only) that serves its window to Edge or Chrome on
this computer (`localhost:47615`) and talks to Gemini and xiaozhi.
Build: `python3 resources.py 1.0 && GOOS=windows GOARCH=amd64 go build -trimpath -ldflags "-s -w -X main.version=1.0 -H windowsgui" -o Altheon.exe .`
Keys are stored with DPAPI in `%APPDATA%\Altheon`. `agents.json` comes from `altheon_persona.c`.
Tested in Chrome with stand-in services and the .exe in Wine; never on a real Windows PC or against the real services.
