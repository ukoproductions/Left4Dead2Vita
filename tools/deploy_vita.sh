#!/usr/bin/env bash
# Copyright (C) 2026 UKO_Productions
# SPDX-License-Identifier: GPL-3.0-or-later

# Deploy to a real PS Vita over VitaShell's FTP server (VitaShell: press SELECT to start FTP;
# it shows ftp://<ip>:1337).
#
#   VITA_IP=192.168.x.y tools/deploy_vita.sh            # assets + VPK to ux0:data/l4d2vita, ux0:downloads
#   VITA_IP=192.168.x.y tools/deploy_vita.sh --eboot    # assets + replace the installed eboot.bin
#   VITA_IP=192.168.x.y tools/deploy_vita.sh --log      # fetch ux0:data/l4d2vita/log.txt
#   VITA_IP=192.168.x.y tools/deploy_vita.sh --chars    # only characters/, weapons/ + their textures (chrconv output), scripts/, maps/*.vnav + eboot.bin
#
# First install: copy the VPK (default mode), then install it in VitaShell from
# ux0:downloads/l4d2vita.vpk. Later iterations can use --eboot, which overwrites
# ux0:app/LFDV00010/eboot.bin directly (the VPK's param.sfo/livearea are unchanged).
#
# Requires: curl. Runtime requirement on the Vita: ur0:data/libshacccg.suprx (vitaGL shader
# compiler; see README).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IP="${VITA_IP:?set VITA_IP to the address VitaShell shows}"
PORT="${VITA_FTP_PORT:-1337}"
FTP="ftp://$IP:$PORT"
TITLE=LFDV00010
MODE=vpk
for a in "$@"; do
  case "$a" in
    --eboot) MODE=eboot ;;
    --log) MODE=log ;;
    --chars) MODE=chars ;;
    *) echo "unknown option $a"; exit 1 ;;
  esac
done

if [[ $MODE == log ]]; then
  curl -sS --fail "$FTP/ux0:/data/l4d2vita/log.txt"
  exit 0
fi

ASSETS="$ROOT/assets/converted"
if [[ $MODE == chars ]]; then
  n=0
  while IFS= read -r -d '' f; do
    rel="${f#"$ASSETS"/}"
    curl -sS --fail --ftp-create-dirs -T "$f" "$FTP/ux0:/data/l4d2vita/${rel// /%20}"
    n=$((n + 1))
  done < <(find "$ASSETS/characters" "$ASSETS/weapons" "$ASSETS/scripts" "$ASSETS/textures/models/infected" "$ASSETS/textures/models/v_models" \
                "$ASSETS/textures/models/survivors" -type f -print0 2>/dev/null; find "$ASSETS/maps" -name '*.vnav' -print0)
  echo "uploaded $n character and navigation files -> ux0:data/l4d2vita/"
  curl -sS --fail -T "$ROOT/build/vita/eboot.bin" "$FTP/ux0:/app/$TITLE/eboot.bin"
  echo "replaced ux0:app/$TITLE/eboot.bin"
  exit 0
fi
if [[ -d "$ASSETS" ]]; then
  n=0
  while IFS= read -r -d '' f; do
    rel="${f#"$ASSETS"/}"
    curl -sS --fail --ftp-create-dirs -T "$f" "$FTP/ux0:/data/l4d2vita/${rel// /%20}"  # spaces occur in Valve paths
    n=$((n + 1))
  done < <(find "$ASSETS" -type f -print0)
  echo "uploaded $n asset files -> ux0:data/l4d2vita/"
else
  echo "warning: $ASSETS missing (run tools/convert_test_maps.sh first)"
fi

if [[ $MODE == eboot ]]; then
  curl -sS --fail -T "$ROOT/build/vita/eboot.bin" "$FTP/ux0:/app/$TITLE/eboot.bin"
  echo "replaced ux0:app/$TITLE/eboot.bin"
else
  "$ROOT/build/host/appconv" --app "$ROOT/build/vita/l4d2vita.vpk" -o "$ROOT/build/vita/l4d2vita-full.vpk"  # with its pictures
  curl -sS --fail --ftp-create-dirs -T "$ROOT/build/vita/l4d2vita-full.vpk" "$FTP/ux0:/downloads/l4d2vita.vpk"
  echo "uploaded ux0:downloads/l4d2vita.vpk - install it with VitaShell"
fi
