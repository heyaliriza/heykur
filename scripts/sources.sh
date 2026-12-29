# build.sh ve preview.sh içinden okunur; proje kökünde çalışır.
# OrbStack/Docker yeni kaydedilen dosyayı konteynere kısa süre eski gösterebilir.
# Özetler konteynere stdin'den gider ($wait_sources), derleme iki taraf aynı olunca başlar.
mkdir -p build
find CMakeLists.txt cmake main.cpp core install mtp platform shortcut ui resources assets patches tests/preview tests/fake_target.hpp tests/fake_ncz.hpp tests/fake_pc.hpp \
    third_party/borealis/library/lib/views third_party/borealis/library/lib/core third_party/zstd/lib/common third_party/zstd/lib/compress \
    third_party/zstd/lib/decompress -type f ! -name .DS_Store \
    -exec shasum {} + >build/kaynaklar.sha1
wait_sources='
cat >/tmp/kaynaklar.sha1
n=0
until sha1sum -c --quiet /tmp/kaynaklar.sha1 >/dev/null 2>&1; do
    n=$((n + 1))
    [ $n -lt 15 ] || { echo "kaynak dosyalar konteynerde güncel değil" >&2; exit 1; }
    sleep 1
done
'
