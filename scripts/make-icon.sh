#!/bin/sh
# assets/icon.jpg'yi çizer (256x256, HOS'un istediği düz JPEG). Önce scripts/preview.sh imajı kurulmalı.
set -eu
cd "$(dirname "$0")/.."
docker run --rm -v "$PWD/assets":/a toplu-onizleme convert -size 1024x1024 gradient:'#6C9BFF'-'#2F5BE0' \
    -fill white -draw 'roundrectangle 470,210 554,520 24,24' \
    -draw 'polygon 340,470 684,470 512,660' \
    -draw 'path "M 250,600 L 250,760 Q 250,814 304,814 L 720,814 Q 774,814 774,760 L 774,600 L 690,600 L 690,730 L 334,730 L 334,600 Z"' \
    -resize 256x256 -strip -interlace none -sampling-factor 4:2:0 -quality 92 /a/icon.jpg
