#!/bin/bash
# Konteyner içinde bir senaryoyu sanal ekranda çalıştırır.
Xvfb :9 -screen 0 1280x720x24 +extension GLX >/dev/null 2>&1 &
export DISPLAY=:9 LIBGL_ALWAYS_SOFTWARE=1 ASAN_OPTIONS=detect_leaks=0 BOREALIS_THEME=${2:-LIGHT}
sleep 1
DBUS_SESSION_BUS_ADDRESS=$(dbus-daemon --session --fork --print-address)
export DBUS_SESSION_BUS_ADDRESS DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS
cd /b && timeout 90 ./preview "$1" >"/shots/$1.log" 2>&1
r=$?
grep -E "^(HATA|==.*ERROR)|hata$" "/shots/$1.log"
exit $r
