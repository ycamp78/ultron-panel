#!/bin/bash
# Altheon firmware — full host test suite
set -u -o pipefail; HERE="$(dirname "$(readlink -f "$0")")"; FW="$(readlink -f "$HERE/../..")"; cd "$HERE"; FAIL=0
INC="-I stubs"; for d in $FW/components/*/include; do INC="$INC -I $d"; done
echo "### 1. Compile check: all firmware C sources vs ESP-IDF stub headers"
./run_compile.sh > /dev/null
E=$(awk -F'errors=' '{split($2,a," "); s+=a[1]} END{print s}' logs/summary.txt); N=$(wc -l < logs/summary.txt)
API=$(grep -h "implicit declaration of function '\(altheon\|tool\|my\|net\|try\)_\|incompatible-pointer" logs/*.log | wc -l)
echo "   $N files, $E errors, $API cross-component API mismatches"; [ "$E" = 0 ] && [ "$API" = 0 ] || FAIL=1
python3 $(dirname "$(readlink -f "$0")")/extract.py
cd unit
echo "### 2. Persona + languages (incl. automatic language)"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_persona.c -o tp && ./tp | tail -1 || FAIL=1
echo "### 3. Network auto-switch + free hotspot fallback";   gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_net.c -o tn && ./tn | tail -1 || FAIL=1
echo "### 4. Voice tools from main.c";                     gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_tools.c mini_cjson.c -o tt && ./tt | tail -1 || FAIL=1
echo "### 5. Career assistant (profile, job search, CV rules)"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_career.c mini_cjson.c -o tc && ./tc | tail -1 || FAIL=1
echo "### 5b. Settings store + setup page"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_config.c -o tcf && ./tcf | tail -1 || FAIL=1
echo "### 5c. Realtime voices (per-character, natural speech)"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_voice.c mini_cjson.c -o tv && ./tv | tail -1 || FAIL=1
echo "### 5d. Speech recognition (gpt-transcribe + whisper-1 fallback)"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_stt.c mini_cjson.c -o ts && ./ts | tail -1 || FAIL=1
echo "### 5e. Living avatars (skins, frame pack, blinking, mouth)"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_avatar.c mini_cjson.c -o ta && ./ta | tail -1 || FAIL=1
echo "### 5f. Altheon chamber effect"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_fx.c mini_cjson.c -lm -o tfx && ./tfx | tail -1 || FAIL=1
echo "### 5g. Altheon designed voice (ElevenLabs)"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_el.c mini_cjson.c -lm -o tel && ./tel | tail -1 || FAIL=1
echo "### 5h. Flight tracking (adsb.lol)"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_flight.c mini_cjson.c -o tfl && ./tfl | tail -1 || FAIL=1
echo "### 5i. Home page devices (heaters, Wi-Fi, Bluetooth)"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_home.c mini_cjson.c -lm -o tho && ./tho | tail -1 || FAIL=1
echo "### 5l. Timers, alarms, reminders, lists, routines"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_daily.c mini_cjson.c -o tda && ./tda | tail -1 || FAIL=1
echo "### 5k. Lessons: plans, parsing, quiz"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_lesson.c mini_cjson.c -o tle && ./tle | tail -1 || FAIL=1
echo "### 5j. Front door: intruder warning + visitor greeting (12 languages)"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_doorstep.c -o tdo && ./tdo | tail -1 || FAIL=1
echo "### 6. Emergency: region policy + 10-person circle + assisted calls"; gcc -std=gnu11 -fsanitize=address,undefined -w ${INC//-I stubs/-I ..\/stubs} test_emergency.c mini_cjson.c -o te && ./te | tail -1 || FAIL=1
cd ../integ
echo "### 7. Relay server (live HTTP)"; timeout 120 python3 -I test_relay.py | tail -1 || FAIL=1
echo "### 7d. Stage: projectors, TVs, tablets, lessons"; timeout 60 python3 -I test_stage.py | tail -1 || FAIL=1
echo "### 7e. Altheon for Windows + phone app"; timeout 90 python3 -I test_desk.py | tail -1 || FAIL=1
echo "### 7c. Home hub: cameras, announcements, Bluetooth speakers"; timeout 60 python3 -I test_hub.py | tail -1 || FAIL=1
echo "### 7b. Doorstep voice (vision service)"; timeout 60 python3 -I test_doorstep.py | tail -1 || FAIL=1
echo "### 8. Python services syntax"
for f in $FW/services/*/*.py; do python3 -I -c "import py_compile;py_compile.compile('$f',doraise=True)" && echo "   OK $(basename $f)" || FAIL=1; done
echo; [ $FAIL = 0 ] && echo "ALL SUITES PASSED" || echo "SOME SUITES FAILED"; exit $FAIL
