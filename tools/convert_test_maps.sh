#!/usr/bin/env bash
# Copyright (C) 2026 UKO_Productions
# SPDX-License-Identifier: GPL-3.0-or-later

# Reconverts the three prototype regions into assets/converted/ (git-ignored) from the user's
# own compiled maps. Needs build/host (cmake -S tools/l4d2conv -B build/host) and the game install.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
C="$ROOT/build/host/mapconv"
"$C" c1m1_hotel   --bbox 0,5000,2780,1300,6400,3050        --name c1m1_rooftop "$@"
"$C" c1m4_atrium  --bbox -2400,-5000,450,-1700,-4300,800   --name c1m4_saferoom "$@"
"$C" c2m1_highway --bbox 8700,5800,-1500,12700,9900,1000   --name c2m1_highway_start "$@"
# Task 24b: the game instructor's lessons and the English text, read by the Vita at start-up.
"$ROOT/build/host/gamefile" scripts/instructor_lessons.txt resource/left4dead2_english.txt scripts/weapon_pistol.txt scripts/population.txt \
    scripts/damagecutout.txt scripts/damagecutout_l4d1.txt scripts/damagecutout_female.txt scripts/damagecutout_female_l4d1.txt \
    scripts/damagecutout_ceda.txt scripts/damagecutout_laughriot.txt
# Task 18: the pistol's viewmodel and the c1 survivor's (the Gambler's) arms, into weapons/.
# v0.43: every common infected scripts/population.txt names.
"$ROOT/build/host/chrconv" --population models/infected/hunter.mdl models/infected/smoker.mdl models/infected/boomer.mdl \
    models/infected/spitter.mdl models/infected/jockey.mdl models/infected/charger.mdl \
    models/infected/hulk.mdl models/infected/witch.mdl models/props_debris/concrete_chunk01a.mdl models/props_foliage/tree_trunk.mdl \
    models/infected/hulk_l4d1.mdl models/infected/hulk_dlc3.mdl models/infected/witch_bride.mdl \
    models/infected/hunter_l4d1.mdl models/infected/smoker_l4d1.mdl models/infected/boomer_l4d1.mdl
# v0.45: the eight survivors' models and their gun, incap, revive and death animations (the bots).
"$ROOT/build/host/chrconv" --variants 1 --survivors
# v0.44: every weapon's and item's viewmodel, the arms and the weapon scripts; then the world models.
"$ROOT/build/host/chrconv" --dir weapons --variants 1 --weapons view
"$ROOT/build/host/chrconv" --dir pickups --variants 1 --weapons world --map c1m1_hotel --map c1m2_streets --map c1m3_mall --map c1m4_atrium
# The instructor's look: the icon sheet and the InstructorTitle font.
"$ROOT/build/host/hudconv"
for f in "$ROOT"/assets/converted/maps/*.vmap; do "$ROOT/build/host/vmapinfo" "$f" | head -1; done
