#!/bin/bash
# Host syntax/type check of every firmware C file against stub ESP-IDF headers.
HERE="$(dirname "$(readlink -f "$0")")"; FW="$(readlink -f "$HERE/../..")"; cd "$HERE"
INC="-I stubs"; for d in $FW/components/*/include; do INC="$INC -I $d"; done
mkdir -p logs; : > logs/summary.txt
for f in $FW/components/*/*.c $FW/main/*.c; do
  n=$(basename $f .c)
  gcc -std=gnu11 -fsyntax-only -Wall -Wno-unused-function -Wno-unused-variable $INC "$f" > logs/$n.log 2>&1
  e=$(grep -c " error: " logs/$n.log); w=$(grep -c "warning:" logs/$n.log)
  echo "$n errors=$e warnings=$w" >> logs/summary.txt
done
cat logs/summary.txt
