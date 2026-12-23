#!/usr/bin/env python3
"""dump_decode.py - MODP v1 serial dump decoder (visual regression loop L1).

Reference decoder for the frames emitted by main/capture_port.c. The
stream may be a raw serial capture (.bin) or a console log copy; log lines
share the console with the frames, so the decoder rescans for the MODP
magic and CRC-validates every frame - anything that fails is noise and is
skipped (counted). Byte-level agreement with the firmware packer is
pinned by tests/test_modp_framing.c (golden vectors).

Scenes: frames accumulate onto a canvas; a MODP_FLAG_END frame closes the
current scene and emits canonical artifacts:

    scene1.raw / scene1.png   (BE RGB565 raw + preview PNG)
    scene2.raw / scene2.png   ...

All artifacts use the canonical form of tools/png565.py (240x320 BE RGB565)
so device dumps, host goldens and Design goldens diff identically.

Usage:
  dump_decode.py CAPTURE.bin --outdir build/dump
  dump_decode.py CAPTURE.bin --outdir build/dump --judge-colorpage scene1.raw
  dump_decode.py --diff golden.raw dump.raw --out heat.png
  dump_decode.py --selftest      (pin the golden vectors + CRC)

SDET owns the TC mapping (TC-RENDER-008+); this is the shared reference
implementation so every consumer decodes identically.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import png565  # noqa: E402

MAGIC = b"MODP"
HDR = 20


def crc16(data, crc=0xFFFF):
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def selftest():
    assert crc16(b"123456789") == 0x29B1
    # golden BAND frame from tests/test_modp_framing.c TC-LOOP-102
    band = bytes.fromhex(
        "4d4f44500101341200000800040010004000"
        "803c000102030405060708090a0b0c0d0e0f101112131415161718191a1b"
        "1c1d1e1f202122232425262728292a2b2c2d2e2f303132333435363738"
        "393a3b3c3d3e3f")
    assert len(band) == HDR + 64
    ver, flags, seq, x0, y0, x1, y1, nbytes, crc = parse_frame(band, 0)
    assert ver == 1 and flags == 0x01
    assert seq == 0x1234 and (x0, y0, x1, y1) == (0, 8, 4, 16)
    assert nbytes == 64 and crc == 0x3C80
    end = bytes.fromhex("4d4f4450010235120000000000000000000012fa")
    assert parse_frame(end, 0)[6] == 0
    print("dump_decode selftest: PASS (golden vectors match the C packer)")


def parse_frame(buf, off):
    """-> (ver, flags, seq, x0, y0, x1, y1, nbytes, crc) at a magic."""
    hdr = buf[off + 4:off + 18]
    ver, flags = hdr[0], hdr[1]
    seq, x0, y0, x1, y1, nbytes = struct.unpack_from("<Hhhhhh", buf, off + 6)
    crc, = struct.unpack_from("<H", buf, off + 18)
    return ver, flags, seq, x0, y0, x1, y1, nbytes, crc


def decode(path, outdir):
    buf = open(path, "rb").read()
    os.makedirs(outdir, exist_ok=True)
    canvas = None
    scenes = 0
    frames = skipped = noise = 0
    i = 0
    n = len(buf)
    while True:
        i = buf.find(MAGIC, i)
        if i < 0 or i + HDR > n:
            break
        ver, flags, seq, x0, y0, x1, y1, nbytes, crc = parse_frame(buf, i)
        end = i + HDR + nbytes
        ok = (ver == 1 and end <= n
              and crc == crc16(buf[i + 4:i + 18] + buf[i + HDR:end]))
        if not ok:
            noise += 1          # log line or torn frame: rescan from next byte
            i += 1
            continue
        if flags == 0x02:      # END of scene
            if canvas is not None:
                scenes += 1
                emit(canvas, outdir, scenes)
                canvas = None
        elif flags == 0x01:     # band
            if canvas is None:
                canvas = [[0x0000] * png565.W for _ in range(png565.H)]
            payload = buf[i + HDR:end]
            if 0 <= x0 < x1 <= png565.W and 0 <= y0 < y1 <= png565.H:
                w = x1 - x0
                for y in range(y0, y1):
                    row = payload[(y - y0) * w * 2:(y - y0 + 1) * w * 2]
                    for x in range(w):
                        px = row[x * 2] << 8 | row[x * 2 + 1]
                        canvas[y][x0 + x] = px
            else:
                skipped += 1
        else:
            skipped += 1
        frames += 1
        i = end
    if canvas is not None:      # unterminated final scene
        scenes += 1
        emit(canvas, outdir, scenes)
    print(f"decoded {frames} frames ({scenes} scenes, "
          f"{skipped} skipped, {noise} noise bytes+frames) -> {outdir}")
    return scenes


def emit(canvas, outdir, idx):
    base = os.path.join(outdir, f"scene{idx}")
    png565.write_raw(base + ".raw", canvas)
    png565.write_png(base + ".png", canvas)
    print(f"  scene{idx}: {base}.raw / .png")


def judge_colorpage(raw_path):
    """Auto-judge RGB565 byte swap + band uniformity from a dumped
    colorpage. Panel polarity (INVERT/MADCTL/BGR) is pre-SPI and CANNOT be
    judged here - that stays with the photo check."""
    canvas = png565.read_raw(raw_path)
    want = [(32, 0xF800, "red"), (96, 0x07E0, "green"), (160, 0x001F, "blue"),
            (224, 0xFFFF, "white"), (288, 0x0000, "black")]
    ok = True
    for y, col, name in want:
        got = canvas[y][120]
        swapped = ((col & 0xFF) << 8) | (col >> 8)
        if got == col:
            print(f"  {name}: OK (0x{got:04x})")
        elif got == swapped:
            print(f"  {name}: FAIL byte swap regression (got 0x{got:04x}, "
                  f"want 0x{col:04x})")
            ok = False
        else:
            print(f"  {name}: FAIL wrong colour (got 0x{got:04x}, "
                  f"want 0x{col:04x})")
            ok = False
        # uniformity: torn DMA shows stripes inside a band
        bad = sum(1 for x in range(png565.W) if canvas[y][x] != got)
        if bad:
            print(f"  {name}: WARNING {bad}/{png565.W} pixels differ in band")
            ok = False
    print("COLORPAGE:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("capture", nargs="?", help="raw serial capture (.bin/.log)")
    ap.add_argument("--outdir", default="build/dump")
    ap.add_argument("--judge-colorpage", metavar="RAW")
    ap.add_argument("--diff", nargs=2, metavar=("A.raw", "B.raw"))
    ap.add_argument("--out", help="diff heat image output")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()

    if args.selftest:
        return selftest() or 0
    if args.diff:
        a, b = png565.read_raw(args.diff[0]), png565.read_raw(args.diff[1])
        nbad, maxd, pct = png565.diff(a, b, args.out)
        print(f"diff: {nbad} px differ ({pct:.3f}%), max channel delta {maxd}")
        return 0 if nbad == 0 else 1
    if not args.capture:
        ap.error("need a capture file, --diff or --selftest")
    scenes = decode(args.capture, args.outdir)
    if scenes == 0:
        print("no complete scene found in the capture")
        return 1
    if args.judge_colorpage:
        return judge_colorpage(os.path.join(args.outdir, args.judge_colorpage))
    return 0


if __name__ == "__main__":
    sys.exit(main())
