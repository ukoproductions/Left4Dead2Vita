#!/usr/bin/env python3
"""Builds the Vita app's images from the user's source art (needs Pillow).

    tools/app_images/make_app_images.py ICON.png LOADING.png

  sce_sys/icon0.png                       128x128, 8-bit palette, transparent
  sce_sys/pic0.png                        960x544 (shown while the app boots)
  assets/app/loading.rgb565               960x544 RGB565, the in-game loading screen
The LiveArea (sce_sys/livearea/contents: bg0.png, frame1.png, template.xml) is made by hand.
The Vita wants palette PNGs for these; the source images are scaled to cover each size and
centre-cropped.
"""
import os
import sys

from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def palette(im, path, alpha=False):
    if alpha:
        im = im.convert("RGBA")
        p = im.convert("RGB").quantize(colors=255, method=Image.Quantize.MEDIANCUT)
        p.putpalette(p.getpalette()[: 255 * 3] + [0, 0, 0])
        px, a = p.load(), im.getchannel("A").load()
        for y in range(im.size[1]):
            for x in range(im.size[0]):
                if a[x, y] < 128:
                    px[x, y] = 255
        p.save(path, transparency=255, optimize=True)
    else:
        im.convert("RGB").quantize(colors=256, method=Image.Quantize.MEDIANCUT).save(path, optimize=True)


def cover(im, w, h):
    s = max(w / im.size[0], h / im.size[1])
    im = im.resize((round(im.size[0] * s), round(im.size[1] * s)), Image.LANCZOS)
    left, top = (im.size[0] - w) // 2, (im.size[1] - h) // 2
    return im.crop((left, top, left + w, top + h))


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 1
    icon, load = (Image.open(p) for p in sys.argv[1:])
    j = lambda *p: os.path.join(ROOT, *p)
    os.makedirs(j("assets", "app"), exist_ok=True)
    palette(cover(icon, 128, 128), j("sce_sys", "icon0.png"), alpha=True)
    palette(cover(load, 960, 544), j("sce_sys", "pic0.png"))
    rgb = cover(load, 960, 544).convert("RGB")
    out = bytearray()
    for r, g, b in rgb.getdata():
        v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        out += bytes((v & 0xFF, v >> 8))
    with open(j("assets", "app", "loading.rgb565"), "wb") as f:
        f.write(out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
