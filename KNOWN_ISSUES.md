# Known issues

## Vita dependencies
- **The taiHEN stubs are generated from a placeholder ELF.** The real taiHEN module no longer
  compiles against current vita-headers with GCC 15. `tools/vita-deps/taihen_stub_dummy.c`
  defines the exported names so that `vita-elf-export` and `vita-libs-gen` can produce
  `libtaihen_stub.a`. **Verified in Vita3K v0.2.1 (2026-11-28):** it resolved the app's
  `taiGetModuleInfo` and `taiHookFunctionOffsetForUser` imports. Not yet verified on real hardware.
- **Dependency C code is built with `-std=gnu17`.** GCC 15 defaults to C23, where `f()` means
  `f(void)`, and that breaks taiHEN's `TAI_CONTINUE` macro.
- **Dependency submodules build in-tree.** Their `.o`/`.a` files make the submodules dirty;
  `.gitmodules` sets `ignore = dirty` for them.
- **Exit through `sceKernelExitProcess(0)`.** In Vita3K v0.2.1, a vitaGL app that returned from
  `main` exited and then crashed the emulator (`EXCEPTION_ACCESS_VIOLATION`). With
  `sceKernelExitProcess(0)` the exit is clean.

## Runtime formats
- Sky faces (`tools/toolsskybox`) are not exported as render geometry; the 2D skybox is drawn by
  its own renderer (see the 3D skybox entry under Converter).

## Vita viewer
- **What has run on a Vita:** 1.0.0, by the logs of several players (No Mercy, The Parish and others, one player). 1.0.2 was tried on a Vita before its release, and works (by word, without a log). What this list says about 1.0.1, 1.0.2 and **1.0.6** comes from the code, the PC tests and Vita3K: **nothing of 1.0.6 was seen on a Vita before its release**, and its speed was only measured on a PC. Since then a log from a Vita (2026-12-30, overclocked, c1m1 as a joined player, no bots or infected to think for) shows 45 to 61 frames a second in most places and 27 to 31 in the heaviest, and its player heard others in the lobby. **1.0.7** ran in Vita3K only.
- **1.0.1: what isn't there yet of the things it repaired:**
  - The Smoker's tongue is not wrapped round the body of the one he holds (the game has a model of its own for that), and its bends round corners are simpler.
  - The fairground's two songs (`Gallery.Music`, `WAM.Music`) are silent: they are MP3 files, which the converter doesn't read.
  - In the game the Tank keeps walking while he strikes; whether ours does was not looked at.
  - (The weapon in your hands moves with you since 1.0.6; not yet compared side by side with the PC game.)
  - The number of spare rounds stands left of the weapon's box [Ours]; where the game puts it was not looked up. The M60's picture is as wide as the box, so its count stands on top of it.
- **0.66.6: the common infected's own rules** (docs/SPEC_infected_behaviour.md, sections 2 to 4; seen in Vita3K, not on a Vita). What isn't exact yet:
  - They are not blinded by fire, and don't follow a clown's squeaks. Voices and blows are not sounds they hear, only shots and running.
  - The special infected and the Tank still find their way by older rules of our own (section 5). The Witch has the commons' legs, but not yet the game's speeds while she walks.
  - Whether a common is outdoors is judged by what is above it [Ours]; that only changes how often it sits or lies.
  - Rotors and glass are not lit by the flashlight [Ours].
- **0.66.4: light, sky, fog, lamps, materials** (docs/SPEC_light.md; seen in Vita3K, not on a Vita). What isn't exact yet:
  - **Ground grass is missing** in 37 maps (1,350 to 58,741 tufts each, the game's "detail props"). The converter does not read it yet. It will be a small step of its own, so the maps need not be converted again for it.
  - **The flashlight** has the strength of the game without HDR and does not follow the exposure. In the game it is a quarter of it times the exposure, in linear light: weaker in bright places, stronger in dark ones.
  - A brush entity's own colour (`rendercolor`) is not used. 86 breakable windows in the maps say black; whether the game darkens them was not checked.
  - The light a turning spotlight throws on what it hits is left out (about 44 have it).
  - One picture lies on 300 materials as a fine grain over their own (`$detail`): not drawn, because of its cost.
  - Additive pictures (light shafts, some glows) are added on display values, the game's in linear light [Ours].
  - The red light on a held survivor does not reach materials with a light of their own. The Swamp's insect lamp (bug_lamp01_lit) does not glow.
  - The hair of the Witch, the bride and two of L4D1's special infected is drawn solid, not cut out.
  - A conveyor belt whose picture fades does not run.
  - The exposure is read after the screen effects (bile, the last life), in the game before them.
  - Whether the Vita counts pixels for the glows over lamps is not known yet. The log's line "pixel visibility" says so; if it doesn't, a trace is used as in Vita3K.
- **Physics (1.1.0)** is our own solver with the game's data [Ours], not VPhysics, and has not been measured on a Vita. What isn't there: the bodies that maps lay out do not move when shot, dropped weapons and items don't roll, nothing scrapes, a Tank's hit doesn't silence an alarm car. A car that the map has standing in a wall passes
  through that wall once it is moved. About 27 things in all maps still hang a little in the air; they fall when touched. Bots do not use mounted guns, and a minigun's barrels don't turn. A joined player's pellets are drawn along their aim.
- **No Mercy 2's generator room:** a player reported that the door never opens. In every test here it does, 56 seconds after the button (its speed in the map). If it stays shut for longer, please send `ux0:data/l4d2vita/log.txt`.
- **0.65.0 and 0.66.0.** Seen in Vita3K in part; "Checks" in the changelog says what. What isn't exact yet:
  - **Map entities that do nothing here** (0.66.0; how many, in how many maps): `env_weaponfire` (4 in c7m1), `env_airstrike_indoors` (141 in c5m4), `point_deathfall_camera` (32 in 5), `trigger_remove` (c9m2), `func_rot_button` (8 in c2m2), `momentary_rot_button` (10 in 2), `info_ambient_mob` (6 maps), `phys_convert` and the other physics helpers, c2m2's shooting gallery, c2m4's strength tester and c1m3's mannequins. Not drawn: ropes (`move_rope`, `keyframe_rope`), rain (`func_precipitation`, 23 maps), `env_spark`, `env_fire`, `env_steam`, `env_smokestack`, `infodecal`. Props ignore the input Skin (a lamp in c11m2, the traffic lights of c8m3, an alarm's base in c11m4, a refrigerator in c8m1), and a VScript's ScreenShake shakes nothing.
  - **Bodies, cabinets, radios and fuel barrels** are placed since 0.66.0. A body's skin number is not used, a moving platform leaves them behind, and four bodies of c7m2 are missing.
  - **The screen effects and the red light** are done (0.66.0). Item outlines are drawn under the effect; in the game they come after it. Not drawn, because of their cost (about 2 to 4 ms of GPU a frame [Est]): the game's constant colour correction, bloom and per-area post-processing. The small lights on the survivors and the Spitter's glow are missing. The first time the effect shows, the picture stops for a moment (0.4 s in Vita3K).
  - **Ledges:** no blood under a survivor who lies down. Bots take no way that drops more than 200 units (0.66.3), but one that walks straight to somebody can still step off an edge and hang there.
  - **Breaking things:** the list is in docs/SPEC_breakables.md, section 9. Above all: brush breakables other than glass and wood break without a sound or pieces, and props that burn do not burn on. A joined player's survivor stumbles in a blast on their own Vita since 1.0.7 (the host needs it too); not seen in play.
  - **Huts' walls and bots:** in c3m3 47 of the 84 walls stand across a way in the nav mesh, as they do in the game. Since 0.66.3 a bot looks at a wall it can break and shoves it, and is put on farther when it stays stuck. Not seen in play.
  - **Bots:** no mounted guns, no looking into the places infected may come from (the maps carry which area sees which since 0.66.0, but the bots do not use it yet), no step aside for a clear shot, no throwing, no flashlights, no answers to being shoved or called by a human. They don't give pills to a player who joined. At the edge of its range a bot changes between staying close and catching up several times: the game tests the same distance for both.
  - **Bots standing still (0.66.3):** the main cause is fixed: terrain was stored as thin wedges whose edges caught everybody who walked over them. Bots now find and walk their way by the game's rules. In a PC test over 18 maps 1055 of 1080 random ways arrive (913 before), with 193 stops in all, about 6 s each. What is left follows the game's own rules: its nav mesh leads through some invisible walls for players and along cars higher than a jump. The game then puts the bot on a little farther, and so do we.
  - **Chargers** (0.66.1; docs/SPEC_infected_behaviour.md, section 8): a Charger does not back off while the survivor it has just pounded gets up.
  - **Uncommon infected:** the clown's squeaks, the mud man's mud in your eyes, and the things on the bodies of the fallen survivor and the hazmat suits are not in.
  - **Mutations** (1.0.6; docs/SPEC_modes.md): Nightmare's fog has settings for the 3D sky, and the 3D sky is not drawn.
  - **Music:** needs `sound/music.txt` and `sound/extra.vsnd` from the new converter; without them there is none. The quiet background pieces are a separate step (1 GB). Horde music has not been heard in a test round yet.
  - **c1m1:** a scripted walk fell into an empty lift shaft near (1598 6448 2656). Whether the lift car should stand there was not checked.
  - **Collision of some large props (1.0.0):** props whose collision is made of several solids have none in the converted maps: the C-130 in Dead Air 4 and 5, the tanker's front in C1M2 and Cold Stream 3, a fence in Blood Harvest 5, the burger signs. The cage doors that never move in The Passing 2 and Cold Stream 2 have theirs a little beside the door.
  - **Gas cans (1.0.0):** a can that is shot goes up at once; in the game it burns first. The Spitter's acid does not set cans alight yet.
  - **Lifts (1.0.0):** loose props in a lift are not woken when it starts.
  - **Vita3K with OpenGL** closes itself in some rounds (its own memory is damaged, 0xc0000374) and now and then draws stray triangles or a frame of one colour. It is its OpenGL renderer: the same rounds with Vulkan were clean and faster (0.66.5 and 0.66.6, December 2026). Choose Vulkan in Configuration > Settings > GPU. Not seen on a Vita.
- **0.63.0.** What isn't exact yet:
  - Speech: the lower left corner says something about what you look at (1.0.6); the menus of lines to pick from are not in. PlayerWarnHearZombie and PlayerLookOut are not raised. The facts Coughing and OnFire are always 0.
  - Faces: eyes do not turn to a target, and the lids do not follow the gaze. The wrinkle maps are not drawn. How a vertex's "speed" mixes the delayed weight is read from studio.h's comments [Est]. The two scenes with flex animation tracks play without them. The infected have no faces.
  - 14 scenes the rules name are not in the game's scene file, and a few of Louis's expressions are not in his expression file: they are left out, as the data has it.
- **0.62.9.** What isn't exact yet:
  - Physics props come to rest in the converter with our own rigid-body solver (settle.h), not VPhysics: one at a time from the lowest up, so a pile can end up a little different. Since 1.1.0 they can be moved (physics).
  - Lifts join the nav mesh for progress and the opening room, but find_path doesn't plan a ride.
- **0.62.8.** What isn't exact yet:
  - Car alarms: a Tank's hit doesn't disable a car.
  - Doors: the handle doesn't turn. A door's areaportal isn't closed when it is shut, so nothing changes when it is damaged. A blow to a locked door sounds the same as to an unlocked one.
  - Grenade launcher: no water effect and no screen shake. Incendiary grenades' fire is an estimate.
  - Laser sight: it isn't hidden when moving fast on a steep slope, and the dot shows on the sky.
- **Chapter and campaign ends (0.60.0).** What isn't exact yet:
  - The blur. The game's fade_blur pixel shader (dev/fade_blur on _rt_SmallFB0) is not decoded, so ours cross-fades the frozen frame into its quarter-size copy at the game's pow(f, 0.7) over 2.0 s [Est]. The frozen frame's orientation (framebuffer textures drawn with v flipped) needs a look on the Vita.
  - The tip panel (TipPanel, CTipPanel) at the bottom of the stats panel is not drawn; its content isn't read yet.
  - The escape: FinaleEscapeForceSurvivorPositions holds the survivors, but where server.dll puts them is not read. The bots are hidden until the menu [Ours]. The camera's interp_time is not used (the cut is hidden by the map's own fade).
  - The stats crawl's order rule is read from the type names (MOST_ highest first, LEAST_ lowest), not from the sort's code. The title block (the escape line or "In Memory of") scrolls with the rest ([Bin], 1.0.1). The tagline is placed last [Est].
  - Not counted yet: witch disturbances (0), bots' throws (bots don't throw). Damage taken is what take_damage applied. Special Infected killed leaves out the Tank and the Witch [Est]. A lost round counts as a restart [Est].
  - One player: CROSS returns to the menu after 8 s ("Return to Lobby", the 360's single-player text); with more players everyone has to vote. The button is drawn as our key cap with "X" [Ours], as the instructor hints do; the game's button font isn't converted.
  - RollCredits (the Credits map's Valve names) rolls the stats crawl [Ours].
- **Multiplayer (0.59.0, in game 0.61.0, 0.62.0):** played on two Vitas over the home network with 0.61 and 0.62. On 2026-12-26 four players, some with 1.0.1 and one with 1.0.2, were in a lobby and then in the game together (by word, without a log); a log of 1.0.3 shows two in different homes playing two chapters. Every Vita needs the same build (protocol 14 since 1.0.1; 1.0.1 to 1.0.5 play together, 1.0.6 only with itself). What is not exact yet:
  - The others' teammate panels on the HUD show their weapon in hand only, not their whole inventory.
  - A thrown item's trail (molotov flame, pipe bomb fuse) shows only on the Vita that threw it when it is the host. On a client, an item thrown by anyone flies without its trail (its beeps and burst still show).
  - A thrown item flies on each Vita with that Vita's frame times. It can land a little apart; the host's place counts.
  - A revive or heal is done by the host when the client finishes it. While a client lifts somebody, the others don't see it: no bar for the one being helped (a bot's or the host's lift shows, 0.65.0).
  - The host does all the thinking (the director, every infected, the bots), so it runs slower than a client in the same place: about what playing alone costs. A Vita left at stock clocks (333/222/111/111) hosts at about half a client's frame rate. Heavy smoke at the stock GPU clock dropped one to 7 fps.
  - The others are shown about 85 ms behind on a steady link (more on an uneven one, at most 200 ms), the price of moving between real snapshots ([SDK] Source's default is 100 ms). The host doesn't rewind the infected to what a client saw when it fired (Source's lag compensation): a client's shot is checked where the client saw the infected, and the hit is sent as is.
  - The outro vote shows "Vote to Skip" but not the count of votes.
  - The Spitter's spit and acid reach the Vitas that joined since 0.66.2, tested on the PC only. A molotov's flames spread on each Vita by themselves and can lie a little differently; the host's hurt.
  - A melee swing isn't shown to the others (only gunfire plays the firing gesture).
  - **The marks for hits** (1.0.3) of a player who joined come from the host, so the host's Vita needs 1.0.3 as well.
  - **Being held by a special** (1.0.7) is shown to who joined only when the host has 1.0.7 as well.
  - The ad hoc link has not been seen working between two Vitas. Its set-up calls (sceNetAdhocInit, then sceNetAdhocctlInit with our title id) are [Est].
  - Ad hoc and Wi-Fi may not work at the same time on the Vita: switching the found games list between LAN and Public changes the socket, not the Vita's network mode.
  - **Joining a running game** (1.0.6): who comes does not hear a long piece of the map's music that already plays, nor see the flames of a molotov that already burns.
  - **Voice chat** (1.0.6): real microphones were heard in a lobby. In the game an open microphone was only heard in Vita3K, with a melody in place of a voice. How well it tells speech from the sound of the Vita's own speakers (1.0.7) was only tried
    with made-up sound: in loud fights it may cut words or send some of the game; holding the corner sends everything. The voices are not encrypted, like the rest of the game's packets.
  - **Versions before 1.0.6 can't play along:** 1.0.7 and 1.0.6 play with each other only.
  - Some words are ours, not the game's: "Join by address...", the keyboard's title, "Ready", "Friends join with:", "Game in progress", "Joining..." (Public) and the start-game notice.
- **Online lobbies (1.0.0, new in 1.0.1):** how they work is in docs/PLAN_multiplayer.md. The way through the message servers was tried in a simulated internet, with two copies of Vita3K that met
  through the real servers and played together, and on a Vita: a log of 1.0.3 (2026-12-26) shows three players who came to a public lobby that way and a game with one of them, about 100 ms away. (A log from a Vita shows that 1.0.0 did reach the real public table, but found no game there.)
  - **The message servers belong to others** (HiveMQ, EMQX, Mosquitto, Eclipse). They are free test servers without any promise: they can be slow, full or gone. The game uses all of them at once, and BitTorrent's table when none answers.
  - **Your internet address can be seen** by those servers and by the players you meet. When the public table is used, anyone can see it there for up to about an hour. The game asks before the first use after each start.
  - **Strict routers:** two players whose routers both show a different port to everybody (some mobile, company and hostel networks) can't meet. There is no relay. The lobby says when your own router is strict.
  - **Spectating (1.0.5):** through a teammate's eyes the weapon idles and shoots, but reloads and shoves are not shown; the light is the watcher's own; the spectator menu is missing (docs/SPEC_spectator.md). Seen in Vita3K, not on a Vita.
  - **Invites (1.0.3)** go by the PSN name, through the same message servers, and need 1.0.4 on both Vitas (1.0.3 only heard them in a lobby). Tried in the simulated internet and with two copies of Vita3K, not on a Vita.
    - Nobody checks a name: somebody could call themselves like your friend, and whoever knows your name can find out whether your game is running. The question on the screen says who asks; nothing happens until you press Cross.
    - They need a message server; BitTorrent's table is not used for them. The game only knows names you typed in: the Vita's own friends list can't be read here yet.
    - Friends-Only Game is still missing.
  - **Joining by address** from another home needs a port forwarded on the leader's router (UDP 27015), and the internet address of that home; the lobby shows the one on the leader's own Wi-Fi. An invite needs neither.
  - The host can send players away in the lobby, not during a game. That goes by address, so others in the same home are kept out of that lobby too.
  - Nobody checks what a host's Vita says: whoever hosts decides about the game. No files, scripts or code go from one Vita to another.
- **Multiplayer menus (0.59.2):**
  - LAN needs the system's ad hoc dialog to finish on every Vita.
  - The background video needs the menu data from hudconv 0.59.2 with FFmpeg; without it the still picture shows.
  - (0.63.4) The video plays only until the first map loads. Its decoder needs about 20 MB of contiguous memory of its own; from the first map on, that memory is vitaGL's (the textures need it: without it c1m2's survivors went white), so later visits to the main menu show the still picture until the game is restarted. Giving the memory back at the menu would mean changing vitaGL (it has no way to release that pool). The hardware logs of 0.63.4 and 0.64.0 show the video's first frames coming in before the first map.
  - [Ours] (1.0.3) The box in which you type a friend's name and the words on that screen; the original opens the Xbox's own list there. The question to the one invited is the original's box with our words. The 360's X-button prompt beside Create New Lobby is not drawn (no button-glyph font); the row is picked with Cross instead.
  - [Ours] The found games list shows six lobbies at a time (1.0.3; the original's seventh line lies under "Create New Lobby"). It has our line to switch between "Public Game" and "LAN Game", which the game doesn't have. So are the question before going online and the line that says how the search goes [Ours].
  - The 360 footer (button hints) is not drawn, though the dialogs are placed above where it would be.
  - [SDK] The button fonts and the dialog's search text come from Alien Swarm's copy of the same UI code; the frame's numbers and the selected row were checked in L4D2's gameui.dll, but the fonts were not.
- **Special infected and mobs (0.59.1):**
  - [Ours] At most 25 commons at once (the game: 30). A map converted before 0.66.0 has no visibility file, and plain lines of sight stand in for it. The rest is in docs/SPEC_director.md, section 13.
  - [Est] Recognize plays when a special turns alert (server.dll picks it by the mood; its caller isn't traced yet). The Jockey's Recognize isn't played while riding, and the loops (gurgle, tongue, ride) have no owner, so voice lines don't cut them.
  - [Est] Melee damage counts as a club for the pain line; slashing weapons should give Pain.
  - Not played yet: JockeyZombie.Pounce, ChargerZombie.Miss and HitWall, SmokerZombie.TongueStrain and TongueChoke (no server.dll caller found), AE_CHARGER_POUND_SOUND (its sound isn't traced).
  - Still partly ours: the Smoker's drag damage each second and its choke range (60). The Spitter's spit doesn't yet follow the game's rule for floors that break, and it leaves a pool on the sky, where the game's vanishes. The bots' aim delays by difficulty before a tongue or vomit aren't done.
- **Game modes (1.1.0; docs/SPEC_modes.md):**
  - [Ours] Four Vitas at most, so teams are filled with bots. A round in which only bots play the survivors is allowed and begins after 20 s; the game refuses such a round.
  - [Ours] When and which button of the map such a team presses is our rule (docs/SPEC_modes.md, section 11). It does not fetch gas cans in a finale that asks for them, so there it stays until the infected have killed it.
  - [Est] The damage of the infected's claws by class, and which class one becomes next.
  - The score table on SELECT has no buttons to throw a player out or to look at their card.
  - Before a Scavenge or Survival round the clock's panel counts down the time to get ready. The game has a panel of its own for it. [Ours]
  - A map that was not converted again with 1.1.0 has no walls for the infected that people play and lets Chargers charge across what should stop them. The log says "walls: 0".
- **Game scripts (0.57.0):**
  - The scripts' Update() is called once a second. How often server.dll calls it is not known yet.
  - SpawnEntityFromTable makes weapon spawns (c14m2's gas cans) and blockers (env_physics_blocker, env_player_blocker) at run time. Other classes are left to the converter (props, decals); trigger_auto_crouch is a nameless box.
  - A weapon spawn's item is there from the moment it is spawned; we don't wait for its SpawnItem input.
  - The L4D1 survivors on c6m3 (0.58.0):
    - The infected don't go for them; they are not in the horde's victims.
    - They hold a pistol. Their starting weapon is not known yet. [Est]
    - SetGlowEnabled does nothing for them. RemoveWeaponUpgrades does nothing.
    - The giver is the first of them standing. How server.dll picks the giver is not known yet. [Est]
    - Their intro idles (dlc1_finaleintro_*) are not in the converted animations.
    - The player walks through them.
    - When the chainsaw and M60 stop being offered is [Est].
  - The maps name some scripts the game doesn't ship: c9m2_nobosses and C1M2_reserved_wanderers. The game skips them, and so do we.
- **Controls (1.0.0):** the buttons are the game's 360 layout. One of them does nothing yet: the scores (BACK).
  The layout can't be changed. The look stick turns evenly with how far it is pushed [Ours]; the 360's curve, acceleration
  and aim assist (`joy_response_look`, `joy_accelscale`, `joy_autoaimdampen`, `sk_autoaim_mode`) are not in. On a PS TV the screen's corners need its touch pointer.
  LB and RB are on the rear touchpad by request (1.0.3), so the hand that holds the Vita can touch them by accident.
- **A hitch that is left (1.1.0; docs/AUDIT_perf_baseline.md):** once a pool of the Spitter's acid took 0.4 s for a reason not found; the log of a test build now names what it was.
- **Memory (1.1.0):** on the largest maps (The Parish 4, The Passing 1) 110 to 120 of the 128 MB the program has are in use. Then animations and weapons are not read ahead, and first uses hitch as before.
- **In test builds, the full test display costs about 4.2 ms a frame on the PS Vita 1000** (SELECT twice; 5.71 ms against 1.51 ms with the compact one, vsync off). Since 1.0.0 the game starts without it.
- **The first start after an update is slow:** it compiles the shaders. Since 0.66.0 the result is kept on the
  card (`ux0:data/l4d2vita/shaders.bin`), and later starts load it. Seen in Vita3K, not timed on hardware.
- The memory readout is meaningless in Vita3K (0 or about 4 GB). On hardware it reports real
  values.

- Uniform "locations" from vitaGL are pointer-sized values (for example 2124386336), not small
  integers. This is expected with vitaGL; only `-1` means missing.
- Draw calls are not yet merged across chunks. At 132 draws per frame this is fine (CPU about
  1.7 ms); revisit for larger regions.

- **Texture loading is file-I/O bound:** in the 0.64.0 log a map's 266 textures took 7.1 s, 6.2 s
  of it file reads (another map: 305 in 9.8 s, 8.7 s reads). Pack each map's textures into one
  file, or read asynchronously.
- **Non-power-of-two or RGBA8 textures still use the slow per-level path** (with
  `sceGxmTransferFinish`). None of the prototype maps have any.
- **One unexplained 581 ms CPU stall**, right after turning vsync back on during the second
  task 7 hardware run (the per-level upload build). It did not recur in the next run, which
  toggled vsync four times. Watch for it.
- `TextureLoadStats::bytes` counts the full `.vtex` payload even when the per-level path skips
  levels below 4×4.
- Vita3K ignores `SCE_O_TRUNC`, so a shorter new `log.txt` leaves the tail of the previous one.
  Hardware truncates correctly.
- **Marks only the infected see (0.55.13, 1.1.0):** where one can climb and where one can't get through
  (tools/climb_versus, tools/wrongway) are drawn for who plays the infected. A map needs the converter's quick
  "teams" step for them; without it they are missing.
- 0.64.1, not yet seen on hardware: lit characters take a twin of their program that adds the flashlight in the same draw. A twin that fails to compile falls back to the added pass (the log says which).
- Vita3K's OpenGL renderer at random draws the world as spikes when a frame has many world draws. It does so without the flashlight too, and not with Vulkan, so it is not the game's.

### Particles (0.31.0, fire in 0.33.0)
- **Operators not run** (skipped with a warning by pcfconv; counted over the standard effects and three maps, 0.66.2):
  - Collision via traces (38), Velocity Repulse from World (18): sparks, blood and debris fall through the floor and walls
    until they fade, instead of landing or bouncing.
  - The forces "time varying" (19), "turbulent" (17), "twist around axis" (14) and "based on distance from plane" (6), and
    "Constrain distance to control point" (4): smoke and fireballs swirl less than in the game.
  - Position on Model Random (15; c1m1's `inferno_wall_low`, `_occlusion`, `_embers`, `awning_collapse`: their flames stay at
    the control point instead of spreading over a model) and Movement Lock to Bone (9).
  - Velocity Inherit from Control Point (10), Set Control Point Positions (6), Rotation Speed Random (5), Rotation Basic (4),
    Remap Initial Distance to Control Point (4), emit noise, Set child control points from particle positions, Set Control
    Point to Impact Point, Position Along Ring, Normal Align to CP (3 each), Position Along Path Random, Move Particles
    Between 2 Control Points (2 each), Set Control Point To Player, Set Control Point To Particles' Center, Lifespan Minimum
    Velocity Decay, Cull when crossing plane, Color Light from Control Point (1 each).
  - Three materials that bend the picture (`warp_ripple3_noz`, `warp_rain`, `warp4_warp_noz`: water rings, rain, heat) are left
    out. Only the Spitter's goo is drawn that way so far.
- **Operator meanings not checked against the binary** are from memory of the Source SDK's
  particle library and marked so in `game/particles.cpp`: the Oscillate formulas, Alpha Fade In,
  Velocity Random, Position Within Box (keeps earlier initializers' velocity), Remap Distance,
  how "minimum rendered frames" holds a system back. Checked in
  client.dll [Bin]: operator strength, the continuous emitter, the sphere's control point choice,
  `render_screen_velocity_rotate`, every new operator's attribute names and defaults.
- **The engine's per-particle random table is replaced by a hash** (the same kind of fixed
  random value per particle and per effect); noise initializers use uniform random values.
- **Sprites are blended on display values, the PC's in linear light** (docs/SPEC_particles.md, section 4). Their colours follow the game's
  rule since 0.66.2. What is faint and bright is lifted towards the PC's result, not exactly to it.
- **The goo's cost on a Vita is not measured** (0.66.2). While acid lies there, the picture is copied once a frame and the
  screen's depth is written out and read back; a full pool has up to about 200 puddles drawn twice, and about 1000 other sprites.
- **`render_screen_velocity_rotate` ignores "rotate_rate(dps)"** (client.dll's renderer does not
  read it either) and is applied before drawing, not one frame late as when the file lists it
  after the sprite renderer.
- **A gap in cpointN takes control point 0's position** [Ours]; control points past 63 are dropped (the game's own limit).
- **Map effects sleep outside the PVS by control point 0's cluster** (the entity's origin), so a
  fire whose points reach into view while its origin is out of the PVS is not drawn.
- Only the way of `$dualsequence` in which the second picture gives the colour is drawn (1.0.6: mist, clouds); the smoke's "tint" and "Visibility" settings
  are ignored; the cheap fallbacks (`..._cheap`) and cull radii are not used.
- **The muzzle flash's sparks rarely show at 30 fps**: they live 0.05 s with a random head
  start, as the file says.

### Sound (0.34.0)
- Memory, the loader's speed from the card and the mixer's CPU cost on the Vita are not
  measured.
- **Missing sounds:**
  - Footsteps (0.65.0) need maps converted with 0.65.0's converter and `sound/footsteps.vsnd`. [Ours]
    on a displacement with two materials the first one's sound plays everywhere; the ladder's own
    surface is not read ("ladder" is used); [Est] a jump out of water splashes.
  - The soundscapes' "dsp" room reverb.
  - `Zombie.AttackMiss`: there are no misses to hook it to.
  - env_fire and other entity classes that make sounds.
- **Ours, not checked against the game:**
  - Pan and gain: a simple left/right pan from the listener's right axis. There is no DSP, room
    reverb, occlusion or Doppler.
  - The ambient_generic radius-to-level formula is from memory of the Source SDK (how a sound
    fades with distance is the engine's since 0.65.0).
  - The cache size (12 MB), which waves are streamed (over 2 MB) and how many at once (10).
- A script's level and pitch override the ambient_generic's own (a bare wave uses the
  entity's); [SDK] may let the entity's values win.
- An ambient_generic `pitch` outside 1–255 plays at 100 (c1m1's `sound_elevator_arrived` has
  −90).

### Weapons and combat (0.30.0)
- **Bullets through walls (0.62.9), not seen on hardware.** The rules are server.dll's
  (game/penetration.h). Ours: static props are felt for a way out like the world (12, 24 and 36
  units) instead of within 24; a second decal where the bullet comes out is not placed; props
  with the debris flag have no collision here, so shots pass them unless they can break.
- **Only infected posed this frame can be shot** (those in view). Shots go forward from the eye,
  so this matters only for an infected right at the edge of the view.
- **The ragdoll's motion is our own solver** [Ours]: the bodies, masses, damping, joint limits
  and hull points are the game's (`anim_common.phy`), the game's physics engine is not copied.
  Collision is the hull points against the world; ragdolls do not collide with each other (the
  `.phy`'s collision pairs are converted but not used), with props drawn as models, or with
  the player. Inertia is taken from the hull's bounds, not its volume.
  - v0.63.5 [Ours] how the start pose is put right: the death clips end outside the `.phy`'s
    joint limits (a knee 134 degrees against 120), and the first step moves the bodies into
    them without giving them speed (32 passes), and any hull point over half a unit inside the
    world at a frame's start likewise (4 passes). The game's physics engine settles such a pose
    in its own way, which was not found. Each hull point looks for its contact surface along its
    own path this frame [Ours]. The damage force a shot gives a corpse is not applied (only the
    player ragdolls' `cl_ragdoll_force_multiplier` was found).
- **The death clip plays to its end before the ragdoll takes over.** The clips have
  AE_OPTIONAL_END points where the game may hand over earlier; when it does was not found.
  The hit-location tag for a hit (head front or back, chest, back, shoulders, legs) is chosen
  by the tags' names [Ours]; the game's own mapping was not found.
- **At most 8 corpses stay**, as on the Xbox 360 ([Data] cfg/splitscreen_off.360.cfg `cl_ragdoll_maxcount`; 1.0.0). A PC
  keeps up to 75. In a game with others each Vita keeps its own.
- **The shove's cone (45 degrees), the red bar under 25 health, temporary health in white, the
  health number in white, and where the pistol's box sits inside HudWeaponSelection** are
  [Ours]; the game's client code was not read for them.
- **How props take bullets, blows, blasts and fire** (`dmg.bullets` and the like) needs maps
  converted by 0.65.0's converter; in older ones every factor is 1.
- **No shell casings.** The scope's rim does not bend the picture as the game's does (1.0.6). A pane made of a brush (`func_breakable_surf`) vanishes whole, without
  shards.
- The `usetitlesafe` inset of the HUD panels is taken as zero on the Vita [Ours].

## Converter
- Region selection uses the average of each brush's plane points, not its true geometric centre.
  Brushes that straddle the box edge can be included or excluded somewhat arbitrarily.
- **VMT details are simplified:**
  - `$detail` and `$bumpmap` are ignored, but for the water's normal map (0.65.0). Of the proxies, those that slide, turn or change a picture and those that let a light pulse are done (0.66.4).
- **Loose-file lookup is case-sensitive on Linux filesystems.** It works on `/mnt/<drive>`, which
  is case-insensitive.
- **Displacement edges:** a few edges shared by neighbouring displacements don't coincide
  (worst gap 2–7 units; for example c1m2 1 of 187). These are probably genuinely unsewn edges in
  the source maps, but that isn't proven.
- **Blended terrain doubles texture fetches** for those pixels. After task 10 the worst view
  (rooftop's blended roof) is 4.0 ms per frame; it was 11.1 ms.
- **Occasional single-frame hitches** of 9–17 ms with vsync off (seen in the task 10 benchmark
  max column; averages unaffected). Cause unknown.
- **Terrain edges:** the reported grass "seam"/strips were the drawn sides of displacement
  brushes (fixed in task 11c). Where the map's terrain simply ends (for example north of
  y 9088 on c2m1), you can see through to the sky; in the game the 3D skybox and props hide it.
  Per-displacement smooth normals could still show a faint lighting change at shared edges;
  not observed since the fix.
- **Collision:** no swimming. Water slows a survivor as in the game (0.65.0), but deep water has no floor of
  its own. (Terrain and brushes are met by the engine's own rules since 0.66.3.)
- **Walking into or along a slope too steep to stand on (normal z under 0.7) can lift the player
  off the ground for a frame or two** (v0.63.5). The walk follows L4D2's own WalkMove, StepMove
  and StayOnGround (compared for 0.66.3), which do the same against such slopes. Frame times that change from frame to frame (20 to 35 ms in the 0.63.4 log)
  still make any movement judder with vsync on; this only goes away as frame times steady.
- **`vmfconv` and `vmf2obj`** (for a mod's own `.vmf` sources; the game's maps are read from their
  `.bsp`): no lightmaps, so previews use a fake directional light; faces are not T-junction-fixed, so
  small cracks can show; no bevel planes, so box corners can snag on brush edges.
- **Only the 2D skybox is drawn.** The 3D skybox (the `sky_camera` area with distant city and
  hills) is not rendered. Where a region is cut from a larger map, gaps show the sky's
  lower-half colour.
- **Only the last two launches' logs are kept:** since 0.64.1 the previous launch's log is
  renamed `log_prev.txt` at start-up (not yet run on hardware); a third launch loses it.
- **Prop collision gaps:**
  - Ragdoll-style models such as dead bodies, and the few models without a `.phy`, have no
    collision either.
- **Props use their highest-detail model (LOD0).** Most have no other; the rest would save 4 to 8 % of
  the triangles.
- **Fog is fixed per map:** the game switches fog controllers as the player moves between
  `fog_volume`s; mapconv picks one env_fog_controller for the whole map. The 3D
  skybox's own fog (`sky_camera`) is not drawn (no 3D skybox).
- **Map scripting is partial (task 24, 0.25.0):**
  - Trains and turning brushes move since 0.66.0 and carry whoever stands on them. Bots board the ferry of c3m1 behind the player since 0.66.3.
  - Doors of every kind take along whoever is in their way, or are held up by them (0.67.0). A train held up hurts
    infected only and a turning brush by the map's own figure (0.66.0). A lift crushes nobody by itself; a map can have
    a deadly trigger under it, as No Mercy 4 has, and that works.
  - Inputs that are not handled are accepted and listed in the log with counts.
- **Hints and glows:**
  - The hints show the Vita's buttons as our own drawings on the game's key cap [Ours]: the game's console button glyphs (the
    `InstructorButtons` / `GameUIButtons` fonts) are not in the PC install's scheme. A small screen with one corner filled means: touch that corner. The Vita's
    outline with a filled quarter means the rear touchpad (1.0.3).
  - An item's hint sits 4 units above the floor [Ours].
- **Flashlight albedo:** two-layer blends use both layers and UnlitGeneric surfaces are not lit since 0.64.1 (UnlitGeneric needs maps converted with 0.64.1's mapconv). Still open: [SDK] DrawFlashlight_dx90 binds TEXTURE_GREY as the albedo of a material with no base texture; its value is not in the public SDK, so ours lights such surfaces (MAT_NO_TEXTURE) with white.
- **Sound (0.65.0):** the engine also lowers a sound the listener has no clear line to by 2.7 dB (its traces' details are not read yet), and has room effects (dsp), which are not done.
- **Water (0.65.0):** the sky is reflected, not characters; no waves in what is seen through the water; water seen from below is not drawn (the camera never goes under). Splashes (bullets, walking) are not done. The bench pictures' two maps look right in Vita3K; the cost on hardware is not measured.
