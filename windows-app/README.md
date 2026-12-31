# Altheon for Windows
One program (Go, standard library only) that serves its window to Edge or Chrome on
this computer (`localhost:47615`) and talks to Gemini and xiaozhi.
Build: `python3 resources.py 1.0 && GOOS=windows GOARCH=amd64 go build -trimpath -ldflags "-s -w -X main.version=1.0 -H windowsgui" -o Altheon.exe .`
Keys are stored with DPAPI in `%APPDATA%\Altheon`. `agents.json` comes from `altheon_persona.c`.
Tested in Chrome with stand-in services and the .exe in Wine; never on a real Windows PC or against the real services.

## Who thinks (Settings, "Who thinks")
- `grok.go`: Grok 4.7 through xAI's Responses API. One key and one daily limit for the whole app; then Gemini, then the offline model.
- `claude.go`, `fast.go`: OmniRoute with free models, or Claude. `both.go`: Gemini with the offline model as backup. `local.go`: Ollama.
- Questions said "in private", and email, calendar and messages, are answered by the offline model only.
- `hearing.go`, `jarvis.go`, `jarvis/jarvis_look.py`: listening and voices, on this computer or with Gemini. Never Grok.

## Mercuvane
`web/mercuvane.html` is the practice-money market desk. Inside Altheon it asks its AI brains through `mercuvane.go` and never sees a key.

Keys, passwords and faces are never part of this repository: they are typed into the app and stored encrypted on the PC.
Tests: `go test .`
