#!/usr/bin/env python3
"""render_png.py - convert canonical BE RGB565 .raw scenes to PNG.

Thin wrapper over tools/png565.py for the L0 host golden render: the host
test writes canonical .raw files; this converts each to a preview PNG that
Design/SDET can eyeball or diff against device dumps.

Usage: render_png.py --outdir build/host-golden build/host-golden/*.raw
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import png565  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("raws", nargs="+")
    ap.add_argument("--outdir", default=None,
                    help="default: next to each .raw")
    args = ap.parse_args()
    for raw in args.raws:
        canvas = png565.read_raw(raw)
        out = (os.path.join(args.outdir, os.path.basename(raw))
               if args.outdir else raw)
        out = os.path.splitext(out)[0] + ".png"
        if args.outdir:
            os.makedirs(args.outdir, exist_ok=True)
        png565.write_png(out, canvas)
        print(f"{raw} -> {out}")


if __name__ == "__main__":
    main()
