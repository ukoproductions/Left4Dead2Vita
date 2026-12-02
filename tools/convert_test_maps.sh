#!/usr/bin/env bash
# Reconverts the three prototype regions into assets/converted/ (git-ignored).
# Needs build/host (cmake -S tools/l4d2conv -B build/host) and the game install.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
C="$ROOT/build/host/vmfconv"
M="$ROOT/third_party/left4dead2_decompiled_maps"
"$C" "$M/c1m1_hotel_d.vmf"   --bbox 0,5000,2780,1300,6400,3050        --name c1m1_rooftop "$@"
"$C" "$M/c1m4_atrium_d.vmf"  --bbox -2400,-5000,450,-1700,-4300,800   --name c1m4_saferoom "$@"
"$C" "$M/c2m1_highway_d.vmf" --bbox 8700,5800,-1500,12700,9900,1000   --name c2m1_highway_start "$@"
for f in "$ROOT"/assets/converted/maps/*.vmap; do "$ROOT/build/host/vmapinfo" "$f" | head -1; done
