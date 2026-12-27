# What a player sees whose survivor is dead

Facts from the game's files ([Data]) and DLLs ([Bin]); the code is `source/game/spectator.*` (rules, tested on the PC) and the
camera section of `source/app/main.cpp`.

## Who and when
- [Bin] server.dll 0x10248730, 0x10243600, 0x10243750, 0x10241930: for **6.0 s** the camera stays with the own body (observer mode 1);
  then it watches a teammate in the mode of `cl_ideal_spec_mode`, 4 (through the eyes) or 5 (from behind). The default is 5.
  `spec_allowroaming` is 0: nobody flies freely.
- [Bin] 0x10308e80, 0x10335740: teammates can be watched who are not invisible; one who just died only for their own 6 s. Next and
  previous go in the order of the players, round and round; when the watched one drops out, the first in the list is next.
- [Bin] client.dll 0x100c4230: fire is the next one, shove the previous one, jump changes the view.

## The cameras
- **The own body** ([Bin] 0x102566a0, 0x10066ed0): round a point 14 units over the feet, turned by the player.
- **From behind** ([Bin] 0x10255d70, 0x10066370, 0x10253780): after 3 s without the stick the view swings to the watched one's yaw + 15
  and pitch + 15 (difference x 1.5 a second). The distance grows by 48 units a second, from 16 to 96; a box of +-6 is traced from the
  centre backwards. The centre: origin + 0.7 x the hull's height beyond 75 units, near the eye below 10, blended between; 5 higher
  for Coach and Francis.
- **Through the eyes** ([Bin] 0x10255b60, 0x10066c20): the watched one's eye, angles and weapon; while down, their roll of 20 degrees.

## The screen
[Data] resource/ui/spectatorsurvivor.res: a black bar over the upper 75 of 480 lines, `icon_skull` (61, 34; 24 x 24) and
"#L4D_pz_spectator_title" (89, 34; font TransitionTitle), from the moment of death.

## Our own, and what is missing
- [Ours] The flashlight, if the player had it on, shines from the watched one's eye: nobody tells whose light is on.
- [Ours] Through the eyes the weapon is drawn, idles and shoots; reloads and shoves are not shown.
- The bar's second line is missing ("...but your teammates can still escape" in a finale; "You will be rescued soon", which would be
  untrue here: rescue closets are not built).
- The original's menu of the spectator (crouch) is not built.

## Coming back
A defibrillator, the next chapter, or the round starting again. The own weapon is taken in hand again then.
