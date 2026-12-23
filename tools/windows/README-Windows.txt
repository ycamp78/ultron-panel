ALTHEON FOR WINDOWS
===================

START
1. Unzip this folder anywhere (for example Documents\Altheon).
2. Double-click Altheon.exe.
   - Windows may say "Windows protected your PC": click "More info" -> "Run anyway"
     (the app isn't signed with a paid certificate).
   - Windows Firewall may ask: tick "Private networks" and Allow
     (so the TV Cube, projector and phones at home can reach Altheon).
3. The first time a page asks for your keys (OpenAI, ElevenLabs). Paste them and Save.
   They stay on this PC only (in %APPDATA%\Altheon).
4. Allow the camera and the microphone when the window asks (only once).

TALK TO HIM
- Just say a name: "Altheon, what's the weather?", "Faye, ..." (hands-free).
- Or hold the space bar / the microphone button and talk, or type.
- "Buddy, do you agree with Altheon?" -> both appear and talk to each other.
- Buttons at the bottom: Listening on/off, Camera on/off, Phone.
- Closing the window closes Altheon.

ON THE TV CUBE / PROJECTOR
- Say "show yourself on the TV Cube" (the TV Cube needs ADB debugging on, which you did).

ON YOUR PHONE (Android and iPhone, at home and away)
1. Install Tailscale (free) on this PC and on the phone (App Store / Play Store),
   sign in with the same account on both.
2. Close and reopen Altheon.
3. Press "Phone" in the Altheon window: scan the QR code with the phone.
4. iPhone: Safari -> Share -> "Add to Home Screen".
   Android: Chrome -> menu -> "Install app".
   Altheon is now an app icon on the phone. The PC must be on.

LETTING IT CONTROL THIS PC (OPTIONAL, OFF BY DEFAULT)
- Settings -> "PC control (Freefall)". Needs one free program: Python (python.org,
  tick "Add python.exe to PATH" when installing). Altheon finds it and sets the rest up
  itself the first time you use this.
- Three modes, pick one:
  "Describe only" - it looks at the screen and tells you what it would do. Nothing moves.
  "Point at things" - it draws circles/arrows on a see-through overlay to show you where
  it means, but never clicks or types anything itself.
  "Actually act" - it really moves the mouse and types, one task at a time.
- In every mode it always refuses to send a message, delete something, pay, or type in a
  password by itself - there is no one here to ask it "are you sure", so it says no on its own.
- Press Esc twice to stop it immediately, any time, in any mode.

Problems: the log is in %APPDATA%\Altheon\altheon.log
