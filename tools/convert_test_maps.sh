#!/usr/bin/env bash
# Reconverts the three prototype regions into assets/converted/ (git-ignored) from the user's
# own compiled maps. Needs build/host (cmake -S tools/l4d2conv -B build/host) and the game install.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
C="$ROOT/build/host/mapconv"
"$C" c1m1_hotel   --bbox 0,5000,2780,1300,6400,3050        --name c1m1_rooftop "$@"
"$C" c1m4_atrium  --bbox -2400,-5000,450,-1700,-4300,800   --name c1m4_saferoom "$@"
"$C" c2m1_highway --bbox 8700,5800,-1500,12700,9900,1000   --name c2m1_highway_start "$@"
# Task 24b: the game instructor's lessons and the English text, read by the Vita at start-up.
"$ROOT/build/host/gamefile" scripts/instructor_lessons.txt resource/left4dead2_english.txt scripts/weapon_pistol.txt
# Task 18: the pistol's viewmodel and the c1 survivor's (the Gambler's) arms, into weapons/.
"$ROOT/build/host/chrconv" models/infected/common_male_tshirt_cargos.mdl models/infected/common_female_tshirt_skirt.mdl models/infected/hunter.mdl
"$ROOT/build/host/chrconv" --dir weapons models/v_models/v_pistolA.mdl models/weapons/arms/v_arms_gambler_new.mdl
# The instructor's look: the icon sheet and the InstructorTitle font.
"$ROOT/build/host/hudconv"
for f in "$ROOT"/assets/converted/maps/*.vmap; do "$ROOT/build/host/vmapinfo" "$f" | head -1; done
