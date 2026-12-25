# Light, sky, fog, lamps, and what materials do by themselves (0.66.4)

Tags as in `docs/PLAN_faithful_port.md`: [Data] the user's install, [SDK] the public Source SDK 2013 (Alien Swarm's
included), [Bin] facts from the install's binaries and compiled shaders, [Ours] our choice (debt), [Est] an estimate.
Addresses are those of the PC game's DLLs.

Where it is in the code: `maps/<name>.vlamp` (`source/shared/vlamp_format.h`) is written by `lampfile` and `look`
(tools/l4d2conv/src) and used by `render/lamp_light`, `render/world_renderer`, `render/sky_renderer` and
`app/lamp_glows`. The arithmetic both sides share is in `render/lamp_math.h` and `render/tone.h`.

## 1. Units and exposure

- **[SDK]** Lightmaps, baked prop colours, light cubes and lamps are all in linear light with the same unit.
- **[Bin]** The picture is linear light times the exposure ("tonemap scale"), then turned into display values by
  the power 1/2.2.
- Our renderer multiplies display values: picture x light, both at gamma 2.2, which gives the same.
  A stored light value of 128 is a light of 1 at the exposure ("half brightness", so that up to 2 fits).
- **[Ours]** What is stored has 8 bits a colour, so the converter brightens a map's light once for the file: by the most
  the map's exposure goes to, or less where the brightest thousandth of the light would be cut off at 2 (c5m1's evening
  sun: 1.8 of 5). The scene is then shown at the ratio of the exposure to that.

### The exposure

The game brightens and darkens the picture by what is in it, as an eye does. `game/auto_exposure.h` is the rule,
`render/exposure_meter` reads the picture.

- **[Bin]** client.dll 0x101c51d0: 16 steps of brightness, step b from `(b/16)^2.5` to `((b+1)/16)^2.5` of linear light.
  The points of the middle of the picture count (90 % of its width, 85 % of its height), as it is shown, without the HUD.
  A point's brightness is `.2125 r + .7154 g + .0721 b`.
- **[Bin]** 0x101c65e0: the wanted exposure makes the brightest 1 % of the points begin at 45 %, but always enough for half
  of the points to lie above 3 %. It stays within the map's limits.
  0x101c4eb0: where the brightest 1 % begin is found inside a step in proportion; when the 45 % is in the same step, that is
  taken, so the exposure comes to rest.
- **[Bin]** 0x101c5440: the goal is the mean of the last ten wanted ones, the oldest and the newest counting most. It is
  approached at twice the map's rate a second, darker up to three times as fast, at most 1/64 of the way in a frame.
- **[Bin]** 0x101c5380: a map starts in the middle of its limits, between 1 and 10.
- **[Data]** `env_tonemap_controller` sets these numbers. There are others for the infected's and the ghosts' views.

| Setting | Without a word from the map | What maps set |
|---|---|---|
| SetAutoExposureMin | 0.1 | 1 (L4D2's own), 0.25 or 0.5 (the others) |
| SetAutoExposureMax | 8 | 5 to 10; 50 for a flash of lightning |
| SetTonemapPercentBrightPixels | 1 % | 5 or 6 in c1, c3m4, c4m1, c4m2, c5 and c13 |
| SetTonemapPercentTarget, MinAvgLum | 45 %, 3 % | nothing |
| SetTonemapRate | 1 | 0.25 (L4D2's own), 0.5 (c10m2, c10m3), 1000 for lightning |

- **[Ours]** The points are read by the processor from each finished picture as it goes to the display: 480 of 3,840 a frame.
  The game counts one step of brightness a frame with the GPU.
- **[Ours]** The picture is read after the screen effects (bile, the last life); the game reads it before them.
  The limit of 1/64 a frame is taken at 60 frames a second, so that 30 frames a second adapt as fast.

## 2. Baked light on props

- **[Data]** `sp_hdr_N.vhv` in the map holds a colour for every vertex of a static prop: B G R A.
- **[Bin]** The shader takes `(2 x byte / 255) ^ 2.2`: the bytes are display values at half brightness.
  Until 0.66.3 the converter read them as linear light. Dark props came out up to 20 times too bright, and in false
  hues: a faint warm light became red. A factor per region hid some of it; both are gone.
- **[SDK]** The light compiler leaves lamps with a style out of the props' baked light and of the light cubes.

## 3. Light on what moves (props without baked light, characters)

- **[Bin]** engine.dll 0x101a5da0, 0x101a6b60: the light cube of the leaf at the model's lighting point, plus the
  lamps that point sees. A lamp is blocked by the world only, when the trace ends more than 8 units before it.
- **[Bin]** The strongest three lamps light each vertex by its normal; the rest go into the cube. Falloff by kind:
  [SDK] `1 / (c + l d + q d²)`. A spot is 0 at its outer angle and full at the inner one, with its exponent in between.
- **[Bin]** 0x100d7c80: models with STUDIOHDR_FLAGS_AMBIENT_BOOST (the survivors, every special infected, the Tank and
  the Witch, but no common) get a brighter cube when it is dark and a lamp shines on them: at most 5 times.
- **[Bin]** The lighting point is the model's `illumposition`, turned with it. The commons' is at their feet.
- **[SDK]** `lightingorigin`: a prop is lit at the place of the entity that names. 102 props use it; 25 more name
  something that does not exist and are lit where they stand.

## 4. Lamps that change

- **[SDK]** A `light` or `light_spot` with a name, or with a pattern, has a style of its own. The compiler keeps its light in
  a lightmap of its own for each face; the engine adds them up at the styles' strengths of the moment.
- **[Bin]** client.dll table 0x107a24c0: the strength is `(letter - 'a') / 12`, the letter changing ten times a second.
- **[Bin]** CLight 0x1010fad0, 0x1010fb90: TurnOn, TurnOff, Toggle, SetPattern, FadeToPattern (one letter each tenth
  of a second).
- `render/lamp_light` keeps what never changes and what each style adds, and makes a place's lightmap or a prop's
  colours anew when a style that reaches it has changed: what is in sight first.
- **[Ours]** What moves gets such lamps' light as in section 3.

## 5. What is drawn over lamps

- **[Bin]** `env_sprite`: client.dll 0x101e02d0, 0x1019d330, 0x1009f100. Mode 3 ("glow") is as large on the screen from any
  distance, mode 9 ("world glow") keeps its size in the world. Both fade by how much of the lamp can be seen.
- **How much can be seen** is counted by the GPU, on a square of `GlowProxySize` units held in front of the lamp: once
  drawn over everything, once behind the scene's depth (`render/pixel_vis`).
  - **[SDK]** A machine that cannot count traces a line to the lamp instead, up to 4 units before it. We do the same when
    four squares in plain view have come back with no pixel at all, and the log says so. Vita3K's OpenGL renderer is such
    a machine.
- **[Bin]** `beam_spotlight` 0x100829d0 and `point_spotlight` 0x1018f880: a beam with a halo at its start, weaker the
  more you look along or across it.
- **[Data]** 1,833 sprites in 56 maps, 922 and 197 spotlights.
- **[Data]** An alarm car (22 maps): four sprites and two beams, on for 0.5 s of every 0.75 s while the alarm goes. A chirp
  shows the sprites from 0.2 to 0.7 s.
- **Not done:** the light a turning spotlight throws on what it hits (about 44 have it).

## 6. The sky

- **[Bin]** stdshader 0x10031a60: `picture x alpha x 8 x $color`, in linear light, times the exposure. No fog.
- **[Data]** `$color` is 1 on most skies and .06 to .16 on five (No Mercy .085, Dead Air .075, The Sacrifice .16, c8m2 .1);
  1.2 on Blood Harvest's.
- The converter stores each side as display values over its own brightest light, so that a dark sky keeps its steps. If
  a few spots are far brighter, they go into the alpha.
- Until 0.66.3 the skies were too bright and lost their hue: No Mercy's night sky was cyan.

## 7. Fog

- **[Bin]** client 0x101cd5a0: the colour is `fogcolor` (or the blend with `fogcolor2` by the view's direction) times `HDRColorScale`, as display
  values. **[Data]** 0.4 to 0.6 in No Mercy, Crash Course, Death Toll and Dead Air, 1 elsewhere. The converter multiplies it in (1.0.0; before, it was left out).
- **[Bin]** shaderapidx9 0x10011580: the fog's colour in linear light times the exposure. When that is brighter than 1
  (`fog_max_brightness_after_tonemapping`), it is taken down to 1. Then display values as everything else.
- Until 0.66.3 the colour was used as the map gives it, so fog was too dark wherever the exposure is above 1.
- What adds light (`$additive`) fades to black in fog; `$nofog` materials have none.

## 8. Colours of materials and props

- **[SDK]** `$color` x `$color2` x the prop's own colour ("rendercolor").
- **[Bin]** shaderapidx9 0x100556e0: a value up to 1 is a display value, from .95 on it counts as 1, and above 1 it is light
  itself.
- **[Data]** About 55 materials have such a colour (No Mercy's plaster .75, The Sacrifice's dark red bricks .43 .34 .34),
  and 2,572 props in 58 maps: cars, doors, containers, tents, fences.
- **[SDK]** `$blendtintbybasealpha`: the colour counts by the picture's alpha, `1 + a (c - 1)` in linear light, so a painted
  car keeps its chrome and rust. `$allowdiffusemodulation 0`: the prop's colour does not count.
- **[SDK]** The colour does not tint what a surface reflects.
- **[Data]** The input `Color` changes it in play: maps draw lots for the paint of the cars in the streets.
- **[Bin]** client.dll 0x10176bb0: broken pieces take the colour their prop has at that moment.
- **[Bin]** client.dll 0x100b89e0: an entity's render mode 6 or 10 is not drawn, mode 0 ignores `renderamt`.

## 9. Light of their own

- **[Bin]** stdshader 0x1001dd88, lightmapped: `lerp(light x picture x colour, $selfillumtint x picture x colour, alpha)`.
- **[Bin]** 0x1003eb95, on models: `lerp(light x picture x colour, $selfillumtint x picture, mask)`. The mask is the
  picture's alpha, or `$selfillummask`.
- **[SDK]** Without an alpha in the picture and without a mask there is none.
- **[Data]** 98 materials: EXIT signs, vending machines, lit windows, lamps, embers.
- **[Data]** An alarm car's glass pulses in amber: three `Sine` proxies of 0.8 s, for red, green and blue, clamped to 0..1.
  The glass itself is solid, as its alpha is only a mask.

## 10. Unlit materials

- **[SDK]** `UnlitGeneric`: picture x colour x the exposure. No lamp, no flashlight. `UnlitTwoTexture`: two pictures multiplied.
- **[Data]** 45 materials: moons, far cities, clouds, smoke, a television's snow, a police car's lights.
- **[SDK]** Pictures that move, by the map's time: `TextureScroll`, `LinearRamp` with `TextureTransform`, `AnimatedTexture`
  (the police car 10 a second, the television 15).

## 11. Cut-outs and blending

- **[Bin]** shaderapidx9 0x1002c9f0: `$alphatest` keeps what has an alpha of 0.7 or more, unless `$alphatestreference`
  says otherwise. Until 0.66.3 we used 0.5.
- **[Bin]** stdshader 0x1004a540: a picture is see-through only when the material says `$translucent` or `$alphatest`, the
  picture's file says it has an alpha, and that alpha is not a mask for reflections or for a light of its own.
- **[Bin]** 0x1004a6a0: with both `$alphatest` and `$translucent` it is cut out and not blended.
- **[Bin]** 0x1004a720: `$additive` adds its light. [Ours] On display values we use `1 - picture` of what is behind, which comes
  near adding in linear light.

## 12. Files with keys inside keys

- **[Bin]** materialsystem.dll 0x10003670, 0x10005780: blocks named after the shader with `_hdr_dx9`, `_dx9`, `_hdr` or `>=dx90`
  replace keys of the material, and a key can carry a condition (`>=dx90?$bumpmap`).
- Conditions of other consoles (`[$X360]`) are not true on a PC.

## 13. Not done

- Bloom, and the colour correction a map has all the time.
- `$detail` pictures (300 materials) and light by bump maps: their cost on the GPU.
- The flashlight's strength by the exposure: [Bin] with HDR it is 0.25 of it, times the exposure, in linear light. Ours is
  the value without HDR, added on display values, so it does not follow the exposure.
- The red light on a held survivor does not light materials with a light of their own.
- A brush entity's own colour (86 windows in the game say black).
- Characters' cut-out hair (the Witch's and three more materials) is drawn solid.
