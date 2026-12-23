"""png565.py - shared helpers for the visual regression loop (L0/L1).

Canonical artifact format everywhere (host golden renders AND device MODP
dumps): big-endian RGB565 per pixel, 240x320, row-major. That is exactly
the byte order the ST7789 sees after the renderer's wire swap, so Design
goldens, device dumps and host renders all diff against one format.

Pure stdlib (zlib + struct); no PIL/numpy so the container gate stays
dependency-free.
"""
import struct
import zlib

W, H = 240, 320


def read_raw(path):
    """-> list[rows] of RGB565 ints (row-major, W x H)."""
    data = open(path, "rb").read()
    if len(data) != W * H * 2:
        raise ValueError(
            f"{path}: expected {W * H * 2} bytes (240x320 BE RGB565), got {len(data)}")
    return [
        [data[(y * W + x) * 2] << 8 | data[(y * W + x) * 2 + 1] for x in range(W)]
        for y in range(H)
    ]


def rgb888(c):
    r = ((c >> 11) & 0x1F) << 3
    g = ((c >> 5) & 0x3F) << 2
    b = (c & 0x1F) << 3
    return r | (r >> 5), g | (g >> 6), b | (b >> 5)


def _chunk(tag, payload):
    return (struct.pack(">I", len(payload)) + tag + payload
            + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF))


def write_png(path, canvas):
    """canvas: list[H][W] of RGB565 ints -> PNG (H is rows)."""
    rows = bytearray()
    for y in range(len(canvas)):
        rows.append(0)  # filter type 0
        for px in canvas[y]:
            r, g, b = rgb888(px)
            rows += bytes((r, g, b))
    png = (b"\x89PNG\r\n\x1a\n"
           + _chunk(b"IHDR", struct.pack(">IIBBBBB", W, len(canvas), 8, 2, 0, 0, 0))
           + _chunk(b"IDAT", zlib.compress(bytes(rows), 6))
           + _chunk(b"IEND", b""))
    open(path, "wb").write(png)


def write_raw(path, canvas):
    """canvas: list[H][W] of RGB565 ints -> canonical BE RGB565 .raw."""
    out = bytearray()
    for row in canvas:
        for px in row:
            out += struct.pack(">H", px)
    open(path, "wb").write(bytes(out))


def diff(a, b, out_png=None):
    """Pixel-diff two canvases (same shape). -> (nbad, maxdelta, pct).

    Writes a difference heat image (bad pixels red, ok dimmed) when
    out_png is given.
    """
    assert len(a) == len(b) and len(a[0]) == len(b[0])
    nbad = 0
    maxd = 0
    heat = [[0] * len(a[0]) for _ in a]
    for y in range(len(a)):
        for x in range(len(a[0])):
            if a[y][x] != b[y][x]:
                nbad += 1
                # channel-wise delta, rough severity
                ar, ag, ab = a[y][x] >> 11, (a[y][x] >> 5) & 0x3F, a[y][x] & 0x1F
                br, bg, bb = b[y][x] >> 11, (b[y][x] >> 5) & 0x3F, b[y][x] & 0x1F
                maxd = max(maxd, abs(ar - br), abs(ag - bg), abs(ab - bb))
                heat[y][x] = 0xF800  # red
            else:
                # dim the matching area so the heat pops
                r, g, b_ = rgb888(a[y][x])
                heat[y][x] = ((r >> 3) << 11) | ((g >> 3) << 5) | (b_ >> 3)
    if out_png:
        write_png(out_png, heat)
    pct = 100.0 * nbad / (len(a) * len(a[0]))
    return nbad, maxd, pct
