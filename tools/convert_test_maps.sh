#!/usr/bin/env bash
# Reconverts the three prototype regions into assets/converted/ (git-ignored) from the user's
# own compiled maps. Needs build/host (cmake -S tools/l4d2conv -B build/host) and the game install.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
C="$ROOT/build/host/mapconv"
"$C" c1m1_hotel   --bbox 0,5000,2780,1300,6400,3050        --name c1m1_rooftop "$@"
"$C" c1m4_atrium  --bbox -2400,-5000,450,-1700,-4300,800   --name c1m4_saferoom "$@"
"$C" c2m1_highway --bbox 8700,5800,-1500,12700,9900,1000   --name c2m1_highway_start "$@"
for f in "$ROOT"/assets/converted/maps/*.vmap; do "$ROOT/build/host/vmapinfo" "$f" | head -1; done
