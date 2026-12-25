#!/usr/bin/env bash
# Copyright (C) 2026 UKO_Productions
# SPDX-License-Identifier: GPL-3.0-or-later

# Builds the Windows converter (the L4D2VitaConverter window and the converter tools it runs)
# with mingw-w64 and zips it for people to download:
#
#   tools/package_converter.sh        -> dist/L4D2VitaConverter.zip
#
# Needs: g++-mingw-w64-x86-64-posix, cmake, python3, and the app built (build/vita/l4d2vita.vpk).
# The zip holds program files only (no game files); the converter reads each user's own install,
# for the app's icon and start screen too (appconv).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
B="$ROOT/build/win"
APP="$ROOT/build/vita/l4d2vita.vpk"
[ -f "$APP" ] || { echo "build the app first (build/vita): $APP is missing"; exit 1; }
cmake -S "$ROOT/tools/l4d2conv" -B "$B" -DCMAKE_TOOLCHAIN_FILE="$ROOT/tools/l4d2conv/mingw-w64.cmake" \
      -DL4D2CONV_TESTS=OFF -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$B" -j"$(nproc)" --target L4D2VitaConverter mapconv sndconv pcfconv chrconv hudconv gamefile appconv
x86_64-w64-mingw32-strip "$B"/{L4D2VitaConverter,mapconv,sndconv,pcfconv,chrconv,hudconv,gamefile,appconv}.exe
mkdir -p "$ROOT/dist"
python3 - "$ROOT" "$B" "$APP" <<'PY'
import sys, zipfile, os
root, b, app = sys.argv[1], sys.argv[2], sys.argv[3]
names = sorted(zipfile.ZipFile(app).namelist())
if names != ["eboot.bin", "sce_sys/livearea/contents/template.xml", "sce_sys/param.sfo"]:
    sys.exit("the app holds more than its own files: %s" % names)
out = os.path.join(root, "dist", "L4D2VitaConverter.zip")
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for n in ["L4D2VitaConverter", "mapconv", "sndconv", "pcfconv", "chrconv", "hudconv", "gamefile", "appconv"]:
        z.write(os.path.join(b, n + ".exe"), "L4D2VitaConverter/" + n + ".exe")
    z.write(app, "L4D2VitaConverter/app/l4d2vita.app")
    z.write(os.path.join(root, "tools", "converter_gui", "README.txt"), "L4D2VitaConverter/README.txt")
print(out, os.path.getsize(out) // 1024, "KB")
PY
