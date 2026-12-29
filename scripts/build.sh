#!/bin/sh
# .nro'yu resmi devkitPro imajında derler. Çıktı: build/switch/toplu-yukleyici.nro
set -eu
cd "$(dirname "$0")/.."
./scripts/fetch-deps.sh
. scripts/sources.sh
docker run --rm -i -v "$PWD":/src -w /src devkitpro/devkita64:20260219 sh -ec "$wait_sources"'
    make -C third_party/libusbhsfs BUILD_TYPE=ISC release -j4 >build/usbhsfs.log 2>&1 &
    usb=$!
    cmake -S . -B build/switch -G Ninja
    wait $usb || { cat build/usbhsfs.log; exit 1; }
    cmake --build build/switch
' <build/kaynaklar.sha1
