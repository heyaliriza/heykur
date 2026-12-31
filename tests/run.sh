#!/bin/sh
# Birim testlerini bu bilgisayarda derler ve çalıştırır (devkitPro gerekmez).
set -eu
cd "$(dirname "$0")/.."
# JSON okuyucu ve zstd oradan gelir.
{ [ -f third_party/borealis/README.md ] && [ -f third_party/zstd/README.md ] && [ -d third_party/libusbhsfs/source ]; } || ./scripts/fetch-deps.sh
make -s -j6 -f tests/Makefile CXX="${CXX:-clang++}" CC="${CC:-clang}"
# USB sürücüsünün exFAT katmanı, boş bir görüntünün kopyasında.
u=third_party/libusbhsfs
f=$u/source/fatfs
if [ ! -x build/tests/usb_driver ] || [ -n "$(find tests/usb_driver $u/source $u/include -newer build/tests/usb_driver -type f | head -1)" ]; then
    "${CC:-clang}" -O1 -g -fsanitize=address,undefined -w -Itests/usb_driver/stub -I$u/include -I$u/source \
        tests/usb_driver/test_driver.c $f/ff.c $f/diskio.c $f/ffsystem.c $f/ffunicode.c -o build/tests/usb_driver
fi
gunzip -c tests/usb_driver/exfat.img.gz >build/tests/exfat.img
# Gruplar birbirinden bağımsızdır, aynı anda çalışır.
pids=
for group in listing library shortcut lists installer formats queue mtp receiver; do
    ./build/tests/core_tests "$group" &
    pids="$pids $!"
done
./build/tests/usb_driver build/tests/exfat.img &
pids="$pids $!"
r=0
for p in $pids; do wait "$p" || r=1; done
exit $r
