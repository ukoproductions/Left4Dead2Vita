#!/usr/bin/env bash
# Copyright (C) 2026 UKO_Productions
# SPDX-License-Identifier: GPL-3.0-or-later

# Copy converted assets into Vita3K's emulated ux0:data/l4d2vita/ and install + launch the
# viewer VPK.
#
#   tools/deploy_vita3k.sh [--no-run] [--assets-only]
#
# Vita3K location defaults to K:\Emulators\vita 3k; override with VITA3K_DIR. The emulated
# storage root (pref-path) is read from Vita3K's config.yml.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
V3K="${VITA3K_DIR:-/mnt/k/Emulators/vita 3k}"
VPK="$ROOT/build/vita/l4d2vita-full.vpk"  # made below: the app with its pictures
ASSETS="$ROOT/assets/converted"
RUN=1
INSTALL=1
for a in "$@"; do
  case "$a" in
    --no-run) RUN=0 ;;
    --assets-only) INSTALL=0; RUN=0 ;;
    *) echo "unknown option $a"; exit 1 ;;
  esac
done

[[ -x "$V3K/Vita3K.exe" ]] || { echo "Vita3K.exe not found in $V3K (set VITA3K_DIR)"; exit 1; }
PREF_WIN=$(grep -E '^pref-path:' "$V3K/config.yml" | tr -d '\r' | sed -E 's/^pref-path:[[:space:]]*//; s/[\\/]+$//')
[[ -n "$PREF_WIN" ]] || { echo "pref-path not found in $V3K/config.yml"; exit 1; }
PREF=$(wslpath -u "$PREF_WIN")
# Refuse to create anything unless this really is Vita3K storage (guards against bad paths).
[[ -d "$PREF/ux0" ]] || { echo "no ux0/ under $PREF; check pref-path in config.yml"; exit 1; }
DEST="$PREF/ux0/data/l4d2vita"
echo "Vita3K storage: $PREF"

if [[ -d "$ASSETS" ]]; then
  mkdir -p "$DEST"
  cp -r "$ASSETS"/. "$DEST"/
  echo "copied assets -> $DEST ($(find "$ASSETS" -type f | wc -l) files)"
else
  echo "warning: $ASSETS does not exist (run tools/convert_test_maps.sh first)"
fi

if [[ $INSTALL == 1 ]]; then
  "$ROOT/build/host/appconv" --app "$ROOT/build/vita/l4d2vita.vpk" -o "$VPK" || { echo "build the app and the host tools first (build/vita, build/host)"; exit 1; }
  if [[ $RUN == 1 ]]; then
    # Installing a .vpk from the command line also boots it.
    (cd "$V3K" && ./Vita3K.exe "$(wslpath -w "$VPK")" >/dev/null 2>&1 &)
    echo "launched Vita3K with $VPK"
  else
    echo "not launching (--no-run); install manually from Vita3K if needed"
  fi
fi
