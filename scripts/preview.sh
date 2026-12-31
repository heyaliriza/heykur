#!/bin/sh
# Arayüzü sanal ekranda sahte diskle dener ve sonucu denetler; görüntüler build/onizleme/ altına yazılır.
# USB, konsol servisleri ve deko3d burada denenmez.
# Ad verilirse yalnız o senaryolar çalışır: ./scripts/preview.sh kuyruk devam
set -eu
cd "$(dirname "$0")/.."
./scripts/fetch-deps.sh
glfw=third_party/glfw
sha=$(git -C third_party/borealis rev-parse HEAD:library/lib/extern/glfw)
if [ "$(git -C $glfw rev-parse HEAD 2>/dev/null || true)" != "$sha" ]; then
    mkdir -p $glfw && git -C $glfw init -q
    git -C $glfw fetch -q --depth 1 https://github.com/xfangfang/glfw.git "$sha"
    git -C $glfw checkout -q FETCH_HEAD
fi
docker build -q -t toplu-onizleme tests/preview
mkdir -p build/preview build/onizleme
. scripts/sources.sh
docker run --rm -i -v "$PWD":/src:ro -v "$PWD/$glfw":/src/third_party/borealis/library/lib/extern/glfw:ro \
    -v "$PWD/build/preview":/b toplu-onizleme \
    sh -ec "cd /src; $wait_sources"'cmake -S /src/tests/preview -B /b -G Ninja -DCMAKE_BUILD_TYPE=Release -DGLFW_BUILD_WAYLAND=OFF && cmake --build /b' \
    <build/kaynaklar.sha1 >build/preview.log 2>&1 || { tail -30 build/preview.log; exit 1; }
# Senaryolar birbirinden bağımsızdır, aynı anda çalışır. Her biri ~250 MB ister: 4 GB'lık
# Docker'da 14'ü birden açılınca bellek yetmeyip biri öldürülüyordu.
only=" $* "
list() {
    while read -r name theme; do
        [ "$only" = "  " ] || case "$only" in *" $name "*) ;; *) continue ;; esac
        rm -f build/onizleme/"$name"-[0-9]*.png # eski turdan kalan görüntü yanıltmasın
        echo "$name $theme"
    done
}
list <<'LIST' | xargs -P 8 -L 1 sh -c 'docker run --rm -v "$PWD/build/preview":/b:ro \
    -v "$PWD/tests/preview/scenario.sh":/s.sh:ro -v "$PWD/build/onizleme":/shots toplu-onizleme bash /s.sh "$1" "$2"' run \
    && echo "görüntüler: build/onizleme/" || { echo "önizlemede hata var, bak: build/onizleme/*.log" >&2; exit 1; }
pc LIGHT
pc-yukle DARK
kuyruk DARK
dosyalar LIGHT
liste LIGHT
yukleme DARK
devam LIGHT
bicimler DARK
applet DARK
yamalar LIGHT
oyunlar LIGHT
dolu DARK
toplu LIGHT
iki-disk LIGHT
sorunlar DARK
kolaylik LIGHT
secim LIGHT
arama DARK
bildirim DARK
cok LIGHT
cok-uzun DARK
cok-kapandi LIGHT
LIST
