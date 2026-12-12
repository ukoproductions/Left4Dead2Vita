#!/usr/bin/env python3
"""Builds the app's boot images from the user's own Left 4 Dead 2 install:

  assets/app/pic0.png     960x544, 8-bit palette: the boot image (sce_sys/pic0.png in the VPK)
  assets/app/loading.rgba 960x544 RGBA8888: the loading screen shown until the menu is ready

Both are the game's start-up screen: [Data] materials/console/background01_widescreen.vtf
filling the screen, with [Data] materials/console/startup_loading.vtf ("Loading...") in the
bottom-right corner at half its size, 64x32 [Obs] (the game's start-up screen, matched to the
pixel).

The results are Valve art, so they are not committed (.gitignore); run this once before
building the VPK. Without them the VPK takes the project's own sce_sys/pic0.png and
assets/app/loading.rgb565. Needs the host build's gamefile tool (it reads the game's VPKs) and
Pillow.

  tools/make_boot_images_from_game.py [--game-dir DIR] [--gamefile build/host/gamefile]
"""
import argparse
import os
import struct
import subprocess
import sys
import tempfile

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_PIC0 = os.path.join(ROOT, "assets", "app", "pic0.png")
OUT_LOADING = os.path.join(ROOT, "assets", "app", "loading.rgba")
SCREEN = (960, 544)
BACKGROUND = "materials/console/background01_widescreen.vtf"
LOADING = "materials/console/startup_loading.vtf"
LOADING_SIZE = (64, 32)  # [Obs] half the texture's 128x64, flush with the bottom-right corner

DXT1, DXT5 = 13, 15  # [SDK] IMAGE_FORMAT_DXT1 / IMAGE_FORMAT_DXT5


def rgb565(c):
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def colour_block(data, o, four_colour):
    """[SDK] a BC1 colour block: two RGB565 colours, two or three between, 2-bit indices."""
    c0, c1, bits = struct.unpack_from("<HHI", data, o)
    cols = [rgb565(c0), rgb565(c1)]
    if four_colour or c0 > c1:
        cols.append(tuple((2 * a + b) // 3 for a, b in zip(cols[0], cols[1])))
        cols.append(tuple((a + 2 * b) // 3 for a, b in zip(cols[0], cols[1])))
    else:
        cols.append(tuple((a + b) // 2 for a, b in zip(cols[0], cols[1])))
        cols.append((0, 0, 0))
    return cols, bits


def decode(data, w, h, fmt):
    """DXT1 or DXT5 to an RGBA image."""
    px = bytearray(w * h * 4)
    o = 0
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            alphas, abits = None, 0
            if fmt == DXT5:  # [SDK] BC3: an alpha block (two alphas, six or four between, 3-bit indices) first
                a0, a1 = data[o], data[o + 1]
                abits = int.from_bytes(data[o + 2:o + 8], "little")
                if a0 > a1:
                    alphas = [a0, a1] + [((6 - i) * a0 + (i + 1) * a1) // 7 for i in range(6)]
                else:
                    alphas = [a0, a1] + [((4 - i) * a0 + (i + 1) * a1) // 5 for i in range(4)] + [0, 255]
                o += 8
            cols, bits = colour_block(data, o, fmt == DXT5)
            o += 8
            for y in range(4):
                for x in range(4):
                    k = 4 * y + x
                    c = cols[(bits >> (2 * k)) & 3]
                    a = alphas[(abits >> (3 * k)) & 7] if alphas else 255
                    i = ((by + y) * w + bx + x) * 4
                    px[i:i + 4] = bytes(c) + bytes([a])
    return Image.frombytes("RGBA", (w, h), bytes(px))


def read_vtf(path):
    """The full-size mip of a DXT1/DXT5 VTF (it is stored last)."""
    d = open(path, "rb").read()
    if d[:4] != b"VTF\0":
        sys.exit("%s: not a VTF" % path)
    w, h = struct.unpack_from("<HH", d, 16)
    fmt = struct.unpack_from("<i", d, 52)[0]
    if fmt not in (DXT1, DXT5):
        sys.exit("%s: unexpected VTF format %d" % (path, fmt))
    size = w * h // 2 if fmt == DXT1 else w * h
    return decode(d[len(d) - size:], w, h, fmt)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game-dir", default=None, help="the Left 4 Dead 2 folder (gamefile's default if omitted)")
    ap.add_argument("--gamefile", default=os.path.join(ROOT, "build", "host", "gamefile"))
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        cmd = [a.gamefile, "-o", tmp, BACKGROUND, LOADING]
        if a.game_dir:
            cmd[1:1] = ["--game-dir", a.game_dir]
        subprocess.run(cmd, check=True)
        bg = read_vtf(os.path.join(tmp, BACKGROUND))
        loading = read_vtf(os.path.join(tmp, LOADING))
    screen = bg.convert("RGB").resize(SCREEN, Image.LANCZOS)
    tag = loading.resize(LOADING_SIZE, Image.LANCZOS)
    screen.paste(tag, (SCREEN[0] - LOADING_SIZE[0], SCREEN[1] - LOADING_SIZE[1]), tag)
    os.makedirs(os.path.dirname(OUT_PIC0), exist_ok=True)
    # The Vita wants palette PNGs for its sce_sys images.
    screen.quantize(colors=256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG).save(OUT_PIC0, optimize=True)
    print("wrote", OUT_PIC0)
    with open(OUT_LOADING, "wb") as f:
        f.write(screen.convert("RGBA").tobytes())
    print("wrote", OUT_LOADING)


if __name__ == "__main__":
    main()
