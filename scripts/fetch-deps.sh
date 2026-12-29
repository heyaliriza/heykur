#!/bin/sh
# Bağımlılıkları sabit commit'lerden third_party/ altına indirir.
set -eu
cd "$(dirname "$0")/.."
mkdir -p third_party

fetch() { # ad, adres, commit
    dir="third_party/$1"
    if [ "$(git -C "$dir" rev-parse HEAD 2>/dev/null || true)" = "$3" ] && [ -f "$dir/README.md" ]; then
        echo "$1: hazır"
        return
    fi
    mkdir -p "$dir"
    [ -d "$dir/.git" ] || git -C "$dir" init -q
    git -C "$dir" fetch -q --depth 1 "$2" "$3"
    git -C "$dir" checkout -q FETCH_HEAD
    echo "$1: indirildi"
}

fetch borealis   https://github.com/xfangfang/borealis.git       8eb473b0fe179c4987152b6748ab4365968d9b10 &
b=$!
fetch libusbhsfs https://github.com/DarkMatterCore/libusbhsfs.git 3b897ed6a79c910aa3f13693f17b80afb802b3b5 &
u=$!
fetch zstd       https://github.com/facebook/zstd.git            f8745da6ff1ad1e7bab384bd1f9d742439278e99 & # v1.5.7
z=$!
wait $b
wait $u
wait $z

# borealis: ilk yerleşimde genişliği zaten son hâlinde olan listeyi hiç yüklemiyor.
# libusbhsfs: klasörleri sektör sektör okuyor (tarama dakikalar sürüyor) ve salt
# okunur bağlı diskte boş alanı 0 gösteriyor.
for name in borealis libusbhsfs; do
    patch="$PWD/patches/$name.patch"
    if git -C "third_party/$name" apply --check "$patch" 2>/dev/null; then
        git -C "third_party/$name" apply "$patch"
        echo "$name: yama uygulandı"
    elif ! git -C "third_party/$name" apply --check -R "$patch" 2>/dev/null; then
        echo "$name yaması uygulanamadı: $patch" >&2
        exit 1
    fi
done
