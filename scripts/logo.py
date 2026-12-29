#!/usr/bin/env python3
"""assets/logo/kaynak.png'den ekranda kullanılan parçaları üretir (yalnız standart kitaplık).

Logo değişince elle çalıştırılır: python3 scripts/logo.py
Özgün logo koyu zemine göredir; açık temada "hey" ve alt yazı koyulaştırılır.
Destek satırının geri kalanı ("destek için" ve numara) logoda yoktur: aynı köşeli harf
biçiminde, aynı ölçülerle ve aynı neon parıltıyla burada çizilir. Numara değişirse: SUPPORT.
"""
import pathlib
import struct
import zlib

FOLDER = pathlib.Path(__file__).resolve().parent.parent / "assets/logo"
# ad: (sol, üst, sağ, alt), çıktı genişliği (ekrandakinin iki katı)
PARTS = {
    "yazi": ((225, 30, 1845, 480), 432),      # heyaliriza ve el
    "destek": ((225, 150, 1737, 480), 242),   # yalnız heyaliriza (el silinir, bak: main)
    "alt": ((215, 560, 1695, 675), 600),      # SWITCH SATIM • ÇİPLEME
}
BLUE = (0, 188, 255)
SUPPORT = "destek için 0541 938 3941"

# Harflerin orta çizgileri, logonun kendi koordinatlarında: taban 400, küçük harf üstü 250,
# uzun harf ve rakam üstü 185. Dikey çizgi 40, yatay çizgi 32 kalınlıktadır.
# ad: (genişlik, [(noktalar, kalınlık)])
STROKE, FLAT = 40, 0.8
_BOWL = [(124, 266), (46, 266), (20, 292), (20, 358), (46, 384), (124, 384)]
_TAIL = [(124, 358), (98, 384), (46, 384), (20, 358), (20, 344)]  # 3, 5 ve 9'un altı
_DOT = [(25, 185), (25, 232)]
GLYPHS = {
    "d": (144, [([(124, 185), (124, 400)], STROKE), (_BOWL, STROKE)]),
    "e": (144, [([(124, 349), (124, 358), (98, 384), (46, 384), (20, 358), (20, 292), (46, 266), (98, 266),
                  (124, 292), (124, 325), (20, 325)], STROKE)]),
    "s": (144, [([(124, 299), (124, 288), (98, 266), (46, 266), (20, 288), (20, 303), (46, 325), (98, 325),
                  (124, 347), (124, 362), (98, 384), (46, 384), (20, 362), (20, 351)], STROKE)]),
    "t": (116, [([(44, 205), (44, 358), (70, 384), (116, 384)], STROKE), ([(0, 266), (116, 266)], STROKE)]),
    "k": (144, [([(20, 185), (20, 400)], STROKE), ([(20, 325), (62, 325), (124, 263), (124, 250)], STROKE),
                ([(20, 325), (62, 325), (124, 387), (124, 400)], STROKE)]),
    "i": (49, [([(25, 250), (25, 400)], STROKE), (_DOT, 49)]),
    "ç": (144, [([(124, 306), (124, 292), (98, 266), (46, 266), (20, 292), (20, 358), (46, 384), (98, 384),
                  (124, 358), (124, 344)], STROKE), ([(72, 390), (72, 419), (92, 419), (92, 444), (50, 444)], 22)]),
    "n": (144, [([(20, 250), (20, 400)], STROKE), ([(20, 305), (59, 266), (98, 266), (124, 292), (124, 400)], STROKE)]),
    "0": (144, [([(72, 201), (98, 201), (124, 227), (124, 358), (98, 384), (46, 384), (20, 358), (20, 227), (46, 201),
                  (72, 201)], STROKE)]),
    "1": (110, [([(0, 236), (44, 201), (58, 201), (58, 384)], STROKE), ([(4, 384), (110, 384)], STROKE)]),
    "3": (144, [([(20, 241), (20, 227), (46, 201), (98, 201), (124, 227), (124, 266), (98, 292), (54, 292)], STROKE),
                ([(54, 292), (98, 292), (124, 318), *_TAIL], STROKE)]),
    "4": (150, [([(72, 185), (20, 310), (20, 346), (150, 346)], STROKE), ([(106, 270), (106, 400)], STROKE)]),
    "5": (144, [([(136, 201), (20, 201), (20, 282), (98, 282), (124, 308), *_TAIL], STROKE)]),
    "8": (144, [([(72, 201), (98, 201), (124, 227), (124, 266), (98, 292), (46, 292), (20, 266), (20, 227), (46, 201),
                  (72, 201)], STROKE),
                ([(72, 292), (98, 292), (124, 318), (124, 358), (98, 384), (46, 384), (20, 358), (20, 318), (46, 292),
                  (72, 292)], STROKE)]),
    "9": (144, [([(124, 300), (46, 300), (20, 274), (20, 227), (46, 201), (98, 201), (124, 227), *_TAIL], STROKE)]),
}
GAP, SPACE, MARGIN = 36, 100, 48  # harf arası, sözcük arası, parıltıya kenar payı
# Logodaki parıltı ölçülerek bulundu: (yayılma, güç)
GLOW = ((7, 0.55), (26, 0.32))


def read(path):
    data = path.read_bytes()
    pos, packed = 8, b""
    while pos < len(data):
        size, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + size]
        pos += 12 + size
        if kind == b"IHDR":
            width, height, *form = struct.unpack(">IIBBBBB", body)
            assert form == [8, 6, 0, 0, 0], "8 bit RGBA, geçişsiz PNG gerekli"
        elif kind == b"IDAT":
            packed += body
    raw, stride, rows, up = zlib.decompress(packed), width * 4, [], bytearray(width * 4)
    for y in range(height):
        start = y * (stride + 1)
        mode, line = raw[start], bytearray(raw[start + 1:start + 1 + stride])
        for x in range(stride):
            a, b, c = (line[x - 4], up[x], up[x - 4]) if x >= 4 else (0, up[x], 0)
            if mode == 1:
                line[x] = (line[x] + a) & 255
            elif mode == 2:
                line[x] = (line[x] + b) & 255
            elif mode == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif mode == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        up = line
    return rows


def write(path, width, height, pixels):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    lines = b"".join(b"\0" + pixels[y * width * 4:(y + 1) * width * 4] for y in range(height))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(lines, 9)) + chunk(b"IEND", b""))


def darken(rgb, gray, dark):
    """Griden maviye geçişi koyudan maviye çevirir; kırmızı kanal grinin payıdır."""
    share = min(1.0, rgb[0] / gray)
    return tuple(d * share + b * (1 - share) for d, b in zip(dark, BLUE))


def shrink(rows, box, out_width, recolor):
    left, top, right, bottom = box
    scale = (right - left) / out_width
    out_height = round((bottom - top) / scale)
    out = bytearray()
    for oy in range(out_height):
        ys = range(top + int(oy * scale), min(bottom, top + max(int((oy + 1) * scale), int(oy * scale) + 1)))
        for ox in range(out_width):
            xs = range(left + int(ox * scale), min(right, left + max(int((ox + 1) * scale), int(ox * scale) + 1)))
            total, alpha = [0.0, 0.0, 0.0], 0
            for y in ys:
                row = rows[y]
                for x in xs:
                    a = row[x * 4 + 3]
                    if a:
                        rgb = recolor(tuple(row[x * 4:x * 4 + 3]))
                        alpha += a
                        for i in range(3):
                            total[i] += rgb[i] * a
            out += bytes([*(min(255, round(t / alpha)) if alpha else 0 for t in total), round(alpha / (len(xs) * len(ys)))])
    return out_width, out_height, bytes(out)


def outline(points, width):
    """Çizgiyi dışbükey dörtgenlere ayırır; köşeler sivri birleşir."""
    points = [(x, y / FLAT) for x, y in points]  # yatay çizgiler incelsin diye dikeyde gerilmiş uzayda
    half, sides = width / 2, []
    for (x0, y0), (x1, y1) in zip(points, points[1:]):
        length = ((x1 - x0) ** 2 + (y1 - y0) ** 2) ** 0.5
        sides.append((-(y1 - y0) / length * half, (x1 - x0) / length * half))
    shapes = [[(x0 + nx, y0 + ny), (x1 + nx, y1 + ny), (x1 - nx, y1 - ny), (x0 - nx, y0 - ny)]
              for (x0, y0), (x1, y1), (nx, ny) in zip(points, points[1:], sides)]
    for (x, y), (ax, ay), (bx, by) in zip(points[1:], sides, sides[1:]):
        k = half * half / (half * half + ax * bx + ay * by)
        sign = -1 if ax * by - ay * bx > 0 else 1  # dış köşe dönüşün ters yanındadır
        tip = (x + sign * (ax + bx) * k, y + sign * (ay + by) * k)
        shapes.append([(x, y), (x + sign * ax, y + sign * ay), tip, (x + sign * bx, y + sign * by)])
    return [[(x, y * FLAT) for x, y in shape] for shape in shapes]


def fill(rows, shape, left, top):
    """Dışbükey çokgeni satır satır boyar."""
    ys = [y for _, y in shape]
    for y in range(max(0, int(min(ys)) - top), min(len(rows), int(max(ys)) + 1 - top)):
        line, hits = y + top + 0.5, []
        for (x0, y0), (x1, y1) in zip(shape, shape[1:] + shape[:1]):
            if (y0 <= line) != (y1 <= line):
                hits.append(x0 + (line - y0) * (x1 - x0) / (y1 - y0))
        if hits:
            begin, end = round(min(hits) + left), round(max(hits) + left)
            rows[y][begin:end] = b"\1" * (end - begin)


def blur(rows, sigma):
    reach = int(sigma * 3) + 1
    weights = [2.718281828 ** (-i * i / (2 * sigma * sigma)) for i in range(-reach, reach + 1)]
    total = sum(weights)
    for _ in range(2):  # önce satırlar, sonra (çevrilmiş) sütunlar
        rows = [[sum(w * row[x + i] for i, w in zip(range(-reach, reach + 1), weights) if 0 <= x + i < len(row)) / total
                 for x in range(len(row))] for row in rows]
        rows = [list(column) for column in zip(*rows)]
    return rows


def support(box, out_width):
    """Destek yazısını logodaki parçayla aynı ölçek ve yükseklikte çizer."""
    left, top, right, bottom = box
    scale = (right - left) / out_width
    height = round((bottom - top) / scale)
    size = 2 * MARGIN + sum(SPACE if c == " " else GLYPHS[c][0] for c in SUPPORT) + \
        GAP * sum(a != " " and b != " " for a, b in zip(SUPPORT, SUPPORT[1:]))
    width = -int(-size // scale)
    rows = [bytearray(int(width * scale) + 1) for _ in range(bottom - top)]
    x = MARGIN
    for char, after in zip(SUPPORT, SUPPORT[1:] + " "):
        if char == " ":
            x += SPACE
            continue
        advance, strokes = GLYPHS[char]
        for points, thickness in strokes:
            for shape in outline(points, thickness):
                fill(rows, shape, x, top)
        x += advance + (GAP if after != " " else 0)
    cover = []
    for oy in range(height):
        part = rows[int(oy * scale):int((oy + 1) * scale)]
        spans = [(int(ox * scale), int((ox + 1) * scale)) for ox in range(width)]
        cover.append([sum(sum(row[a:b]) for row in part) / (len(part) * (b - a)) for a, b in spans])
    glows = [(blur(cover, sigma / scale), power) for sigma, power in GLOW]
    out = bytearray()
    for y in range(height):
        for x in range(width):
            clear = 1 - cover[y][x]
            for glow, power in glows:
                clear *= 1 - min(1, glow[y][x] * power)
            out += bytes([*BLUE, round(255 * (1 - clear))])
    return width, height, bytes(out)


def main():
    rows = read(FOLDER / "kaynak.png")
    result = support(*PARTS["destek"])  # neon mavi iki temada da aynıdır
    write(FOLDER / "numara.png", *result)
    print("numara", result[0], result[1])
    for name, (box, width) in PARTS.items():
        light = (lambda c: darken(c, 179, (92, 98, 110))) if name == "alt" else (lambda c: darken(c, 245, (24, 26, 31)))
        for theme, recolor in {"koyu": lambda c: c, "acik": light}.items():
            source = rows
            if name == "destek":  # sağdaki elin alt ucu parçaya girmesin
                source = [row[:1682 * 4] + bytes(len(row) - 1682 * 4) if y < 240 else row for y, row in enumerate(rows)]
            result = shrink(source, box, width, recolor)
            write(FOLDER / f"{name}-{theme}.png", *result)
            print(name, theme, result[0], result[1])


main()
