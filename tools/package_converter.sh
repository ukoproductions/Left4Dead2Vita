#!/usr/bin/env bash
# Builds the Windows converter (the L4D2VitaConverter window and the converter tools it runs)
# with mingw-w64 and zips it for people to download:
#
#   tools/package_converter.sh        -> dist/L4D2VitaConverter.zip
#
# Needs: g++-mingw-w64-x86-64-posix, cmake, python3. The zip holds program files only (no
# game files); the converter reads each user's own install.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
B="$ROOT/build/win"
cmake -S "$ROOT/tools/l4d2conv" -B "$B" -DCMAKE_TOOLCHAIN_FILE="$ROOT/tools/l4d2conv/mingw-w64.cmake" \
      -DL4D2CONV_TESTS=OFF -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$B" -j"$(nproc)" --target L4D2VitaConverter mapconv sndconv pcfconv chrconv hudconv gamefile
x86_64-w64-mingw32-strip "$B"/{L4D2VitaConverter,mapconv,sndconv,pcfconv,chrconv,hudconv,gamefile}.exe
mkdir -p "$ROOT/dist"
python3 - "$ROOT" "$B" <<'PY'
import sys, zipfile, os
root, b = sys.argv[1], sys.argv[2]
out = os.path.join(root, "dist", "L4D2VitaConverter.zip")
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for n in ["L4D2VitaConverter", "mapconv", "sndconv", "pcfconv", "chrconv", "hudconv", "gamefile"]:
        z.write(os.path.join(b, n + ".exe"), "L4D2VitaConverter/" + n + ".exe")
    z.write(os.path.join(root, "tools", "converter_gui", "README.txt"), "L4D2VitaConverter/README.txt")
print(out, os.path.getsize(out) // 1024, "KB")
PY
