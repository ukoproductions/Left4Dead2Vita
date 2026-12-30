# What USE acts on, and what is outlined

Facts read from the game's client.dll and server.dll ([Bin], addresses in brackets) and its maps ([Data]).
Written down for a clean-room version; no code of the game is quoted. Runtime: `source/game/use_search.h`
(the search; tests in `tests/host/use_search_test.cpp`), `source/app/pickups.*`,
`source/game/entities*.cpp`, the USE block in `source/app/main.cpp`.

## 1. The search (client 0x102832e0, server 0x1034e8b0)

Parameters: how far to look, how far counts as within reach, and the smallest cosine allowed. USE itself
looks `player_use_radius` 96 units far; the outline looks 500 units far with the same 96 as reach. The
smallest cosine is `z_use_tolerance` 0.82, or 0.98 while a carried thing (a gas can, the gnome, the cola)
is in hand.

It finds nothing while one uses an item on oneself, is on a ladder, is held by a special infected, staggers
or gets up. On a mounted gun it finds that gun, while a button is held down that button. **Being down does
not matter**: somebody incapacitated may take a weapon or pills that lie within reach.

Distances are measured from **the survivor's origin at the eye's height**, to the thing's own box as it
lies (turned with it).

1. A line from the eye along the view, as far as the search goes (contents 0x200608b, i.e. not the clip
   brushes; bodies stop it). What it hits, if usable and nearer than the range, starts as the best with
   cosine 1 and its own priority.
2. Every other usable thing within the range + 32 units:
   - its priority must not be lower than the best's, and its box must be within the range;
   - one within reach is never replaced by one that is not;
   - the point looked at: where the view line (96 units of it for a thing within reach, all of it for one
     beyond) enters its upright box, else the point nearest to the middle of that line's first half; moved
     towards the eye by what its box is wider for touching, then put onto its turned box and moved again;
   - the cosine to that point must be at least the smallest allowed;
   - it replaces the best when it is within reach and the best is not, or with a higher cosine, or with a
     higher priority;
   - the line from the eye to that point, or else to its middle, must be free or end on it. Usable things
     hide nothing here, unless their priority is 2; nor do teammates who stand.
3. With nothing found: a teammate who is down or hangs from an edge and is free to be helped, with a cosine
   above 0.85 and a free line, within 96 units.

Usable at all: the class says so (`ObjectCaps`), and nobody else owns it.

| Thing | Priority |
|---|---|
| a real gas can (from a scavenge spawn, or put down by somebody) | 2 |
| health cabinet | 2 while shut, 0 once open |
| saferoom door | 2 while it stands fully open, 0 otherwise |
| a teammate who is down, not held and not hanging from a tongue | 2 |
| a teammate who stands | 0 (USE does nothing) |
| weapons, items, ammo piles, upgrade boxes, buttons, other doors, the finale's radio, mounted guns | 1 |
| a physics prop | 1 if it can be carried, else 0 |

So USE on somebody who is down goes before the gun that lies beside them, and because this goes on for as
long as USE is held, looking over while holding it starts the lift.

- **Wider boxes for touching** (server 0x10094310): items and their spawns 1 unit, weapons 0, the finale's
  radio 16, the health cabinet 24.
- A door with spawnflag 32768 ("ignore player use") is not usable. Doors made of brushes are usable to the
  server, but the client does not know it: they are not outlined.
- A button needs spawnflag 1024 when it spawns; once in it is usable only with flag 32 ("toggle"), and
  again when it has come out.
- The finale's radio is usable while enabled and ready (state 0 before its first use, 2 before the finale).
  Its USE asks that all survivors be there.
- A mounted gun is taken only if nobody has it and the way from the survivor to it is within 45° of the way
  it points at rest (server 0x103da950). It is outlined from every side.

## 2. Outlines (client 0x102756c0, 0x10273220; the choice 0x1025a220; the colour 0x1026fe30)

- **One thing at a time** is outlined because one looks at it: what the search finds within 500 units,
  unless it is a survivor. There is no fade and no term for the distance: `cl_glow_item` 0.7 0.7 1.0 when
  it is within reach, `cl_glow_item_far` 0.3 0.4 1.0 when it is not. With `sv_disable_glow_faritems`
  (Realism) the ones out of reach stay dark.
- While the last life's colours are on the screen the outline is red (`cl_glow_thirdstrike_item` 1 0 0).
- **Not everything usable is outlined** (client virtual +0x164):
  - ordinary doors never (0x1008e940);
  - a saferoom door only if its model has no sequence for ACT_DOOR_ANIMTOUNLOCK (0x1008e9c0). [Data]
    `checkpoint_door_01`, `_-01` and `lighthouse01` have one (the kind with a bar, 31 in the maps),
    `checkpoint_door_02`, `_-02` and `lighthouse02` have none (33);
  - a physics prop only with spawnflag 0x8000 (0x100867c0). [Data] 204 of 544 loose gas cans and 88 of 396
    propane tanks have it, no oxygen tank, box of fireworks, gnome or cola pack.
- **A button** lights the prop it names in "glow" instead of itself (0x1006a720), as long as it is usable.
- **Things that glow by themselves** (`glowstate` 3, or 1 and 2 when seen): in their `glowcolor`, else in
  `cl_glow_item_far`. "glowrange" and "glowrangemin" are measured from the survivor's origin to theirs, in
  whole units. They are drawn after the one that is looked at, so their colour wins.
- **Gas cans** (server 0x1029e670, 0x103ce330, 0x103c8030, 0x103c87d0): one that a
  `weapon_scavenge_item_spawn` made glows with that entity's `glowstate` (its inputs TurnGlowsOn and
  TurnGlowsOff change it) at any distance, in white. In somebody's hands it does not glow. Put down again
  it glows as before, now orange (255 128 0). Any other gas can glows only when one looks at it.
- [Data] `weapon_scavenge_item_spawn` has `glowstate` 3 on 20 maps; the 19 of Dead Center's finale and 16 of
  The Passing's start with 0, and The Passing's finale switches them on.

### The survivors' outlines (1.0.6; client 0x10257da0 how strongly, 0x10257960 which colour; `source/game/survivor_glow.h`)

- **Behind something:** a survivor out of sight is outlined through walls. In sight the outline fades out within half a second, out of
  sight it comes back as fast. Up to 500 units away there is none in sight, from 1500 on it is always there.
- **Who is down, held or hangs from a ledge,** and who waits in a rescue closet, is outlined all the time.
- **Colours:** blue (0.3 0.4 1.0); orange (1 0.4 0) when hurt or in bile.
- **Not** for oneself, for the dead, and in Realism (`sv_disable_glow_survivors`).
- **[Ours]** a ring two pixels wide; the original's has a soft edge as well.

## 3. What the hints are told

The event "use_target" goes out when the thing **within reach** changes (targetid 0 when there is none), and
only for something worth taking (client virtual +0x15c): not for a gun of a lower tier, not for the gun one
has while its ammunition is full, not for a second pistol when both hands have one, not for an ammo pile
with nothing to refill. "isprop" is the prop's spawnflag 0x8000. The thing beyond reach that is outlined is
kept separately ("potential use target").

## 4. Buttons to hold down (`func_button_timed`, server 0x1008b430, 0x100873b0, 0x10086c10)

- "use_time" seconds, with the button's own words over the bar ("use_string"). While it goes on the
  survivor stands still, neither shoots nor shoves nor reloads (a reload is broken off), and the body shows
  what healing a teammate shows. Seen from outside, 86 units behind.
- It asks neither for the distance nor for where one looks any more, only that USE stays held. Letting go,
  being grabbed, staggering or going down ends it, and the next try starts at zero.
- Outputs: OnPressed at the start, OnTimeUp when it is done, OnUnPressed whenever it ends (after OnTimeUp
  too). "auto_disable" 1 turns it off when it is done. Somebody else's USE meanwhile does nothing.
- [Data] 13 of them on 5 maps: Cold Stream's bunker (12 s; the door moves only while it is held), The
  Sacrifice's train car (5 s in, 5 s out), three generators of its finale (5 s) and the restart on the
  bridge (1 s), Crash Course's finale (5 s and 7 s), The Last Stand's four generators (2.5 s).
