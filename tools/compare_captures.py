#!/usr/bin/env python3
# Copyright (C) 2026 UKO_Productions
# SPDX-License-Identifier: GPL-3.0-or-later

"""Before/after comparison of two frame captures (0.55.6).

The game's SELECT+TRIANGLE capture writes the same frozen frame as PPMs:
particles_N_float.ppm, particles_N_half.ppm and particles_N_float2.ppm (in
ux0:data/l4d2vita/captures/). This prints how they differ and writes PNGs to look at:

  before.png, after.png  the two frames
  diff_x32.png           |after - before| per channel, times 32 (black: identical)
  diff_where.png         every pixel that differs at all, in magenta, over the before frame dimmed
  zoom_2x.png            the 240x136 region with the most differing pixels, before | after,
                         at 2x

Usage: compare_captures.py BEFORE.ppm AFTER.ppm [--out DIR]
Needs Pillow.
"""
import argparse
import os
import sys

from PIL import Image, ImageChops


def stats(a, b):
    diff = ImageChops.difference(a, b)
    hist = diff.histogram()  # 3 x 256 bins: R, G, B
    per_value = [sum(hist[c * 256 + d] for c in range(3)) for d in range(256)]
    largest = max((d for d in range(256) if per_value[d]), default=0)
    # Pixels with any channel off: where the per-pixel max is non-zero.
    r, g, bch = diff.split()
    any_off = ImageChops.lighter(ImageChops.lighter(r, g), bch)
    differ = sum(any_off.histogram()[1:])
    return diff, any_off, per_value, largest, differ


def busiest_region(mask, w, h, rw=240, rh=136):
    # Count differing pixels in each cell of a grid; the region is the busiest cell.
    small = mask.point(lambda v: 255 if v else 0).resize((w // rw * 8, h // rh * 8), Image.BOX)
    best, bx, by = -1, 0, 0
    sw, sh = small.size
    for y in range(0, sh - 7):
        for x in range(0, sw - 7):
            s = sum(small.getpixel((x + i, y + j)) for i in range(8) for j in range(8))
            if s > best:
                best, bx, by = s, x, y
    x0 = int(bx * rw / 8)
    y0 = int(by * rh / 8)
    return max(0, min(x0, w - rw)), max(0, min(y0, h - rh)), rw, rh


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("before")
    ap.add_argument("after")
    ap.add_argument("--out", default=".")
    args = ap.parse_args()
    a = Image.open(args.before).convert("RGB")
    b = Image.open(args.after).convert("RGB")
    if a.size != b.size:
        sys.exit("different sizes: %s vs %s" % (a.size, b.size))
    w, h = a.size
    diff, mask, per_value, largest, differ = stats(a, b)
    n = w * h
    print("%s -> %s: %dx%d" % (os.path.basename(args.before), os.path.basename(args.after), w, h))
    print("  pixels that differ: %d of %d (%.3f%%)" % (differ, n, 100.0 * differ / n))
    print("  largest step: %d of 255" % largest)
    print("  channel values off by: " + ", ".join("%d: %d" % (d, per_value[d]) for d in range(1, min(largest, 8) + 1)) +
          (", more: %d" % sum(per_value[9:]) if largest > 8 else ""))
    os.makedirs(args.out, exist_ok=True)
    a.save(os.path.join(args.out, "before.png"))
    b.save(os.path.join(args.out, "after.png"))
    diff.point(lambda v: min(255, v * 32)).save(os.path.join(args.out, "diff_x32.png"))
    where = Image.eval(a.convert("L").convert("RGB"), lambda v: v // 3)
    where.paste((255, 0, 255), (0, 0), mask.point(lambda v: 255 if v else 0))
    where.save(os.path.join(args.out, "diff_where.png"))
    if differ:
        x0, y0, rw, rh = busiest_region(mask, w, h)
        box = (x0, y0, x0 + rw, y0 + rh)
        z = Image.new("RGB", (rw * 4 + 8, rh * 2), (255, 255, 255))
        z.paste(a.crop(box).resize((rw * 2, rh * 2), Image.NEAREST), (0, 0))
        z.paste(b.crop(box).resize((rw * 2, rh * 2), Image.NEAREST), (rw * 2 + 8, 0))
        z.save(os.path.join(args.out, "zoom_2x.png"))
        print("  zoom: region (%d, %d) %dx%d, before left, after right" % (x0, y0, rw, rh))


if __name__ == "__main__":
    main()
