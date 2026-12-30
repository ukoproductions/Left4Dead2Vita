# The particle effects

What the game's particle engine does, as far as ours follows it, and where ours differs. Written with 0.66.2. Older facts stand in the
code (`source/game/particles.cpp`, `source/shared/vpcf_format.h`) and in KNOWN_ISSUES.md, "Particles".

Sources: **[Data]** the `.pcf` files and materials. **[Bin]** client.dll, stdshader_dx9.dll and the compiled shaders, read in the user's own
copy; facts only, no code. **[SDK]** Valve's public Source SDK 2013. **[Ours]** our own choice.

## 1. A particle's life

- **It is set up in two rounds** (0x1036d340) **[Bin]**. In the first, every initializer runs that gives an attribute a value of its own (place,
  colour, radius, lifetime). In the second, those that change a value that is there (offset, warp, "output is scalar of initial random
  range"). The files list them in any order: an offset often stands before the place it moves.
- **Initial particles** (`initial_particles`) are there from the first frame (0x1036d550) **[Bin]**.
- **An emitter that moves** gives each particle the control points as they were at that particle's own moment within the frame
  (0x1036ae10) **[Bin]**. A trail behind something fast is even, not one clump a frame.
- **Emission** can grow with the highest control point supplied and with the parent's number of particles **[Bin]**. That is how a big pool
  of acid bubbles more than a small one.
- **"Movement Lock to Control Point"** carries a particle with its point. With `start_fadeout` and `end_fadeout` it lets go of it over that
  share of its life; one made in mid-frame takes the rest of the frame's way (0x103b5570) **[Bin]**.
- **Forces** (random, pull towards a point) act before the movement; **constraints** (not through a plane) after it.
- Up to 64 control points **[Bin]**.

## 2. The sprite sheet

`animation rate` is **passes through the sequence a second**, whatever the particle's lifetime (0x103c9100, 0x103bf8b0) **[Bin]**. With `use animation
rate as FPS` it is divided by the sequence's own length. At the end the picture stays if the sequence clamps, else it starts over.
Until 0.66.1 ours took it as passes a *lifetime*: 65 converted effects (fire, smoke, explosions, muzzle flashes) ran at the wrong speed.

**The second sequence** (1.0.6) **[Bin]** client.dll 0x103c5060, spritecard_ps20b. A material with `$dualsequence` shows two pictures at once: the
particle's field 13 picks the second one, and `second sequence animation rate` runs it. With `$sequence_blend_mode` 1, the only one the
game's files use, **the colour comes from the second and the shape (alpha) from the first**. `$zoomanimateseq2` makes the second grow from
frame to frame. Without this the mist over the water showed the raw colours of a picture that is only meant as a shape, which is why it
was orange.

## 3. How a sprite stands (`orientation_type`)

- **0** faces the camera. A yaw of half a turn mirrors it.
- **1** stands upright and turns about the vertical (0x103c9ae3, spritecard_vs20) **[Bin]**. It fades out as the camera comes nearer than its own radius, and
  is gone at half of that.
- **2** lies flat: along the axes of its orientation control point, or on the ground if that is −1. Blood pools, water rings and the acid's
  goo do. A material that is not a SpriteCard also vanishes when the camera is nearer than half its radius (0x103c3e10).
- **3** along the particle's own normal: not done (one effect, `inferno_wall_flat`).

## 4. Colour and light (SpriteCard)

**[Bin]** spritecard_vs20 and spritecard_ps20b, their states at stdshader_dx9.dll 0x100341f0 to 0x10035001. The texture is read as sRGB and the result
written as sRGB; the vertex colour goes to the power of 2.2. So all of it happens in linear light:

| Material | What is drawn | Blending |
|---|---|---|
| plain | texture × colour × `$overbrightfactor`; alpha: texture × particle | over what is there |
| `$additive` | the same | added, by its alpha |
| `$addself` | the same × alpha × (1 + `$addself`) | added over what is there × (1 − alpha) |
| `$mod2x` | one half, and by the alpha towards texture × colour × `$overbrightfactor` | twice what is there × this |
| `$distancealpha` | where the texture's alpha is a half or more, with `$outline` between its four edges | as plain or additive |

The size rules (`$minsize`, `$maxsize`, `$startfadesize`, `$endfadesize`) dim colour and alpha alike, in linear light.

**Ours.** The Vita draws on display values, not in linear light:

- A product stays a product there, so the factor alone changes: `$overbrightfactor` × (1 + `$addself`) to the power of 1/2.2. Until 0.66.1 the factor
  went in unchanged and `$addself` without the 1. A molotov's flames were multiplied by 5 instead of 2.8, a muzzle flash by 38 instead of 5.8,
  blood by 0.5 instead of 0.73. Drops of acid turned cyan and yellow.
- **The blending itself still happens on display values.** What is faint and bright comes out too dark that way. **[Ours]** The alpha of additive and
  `$addself` sprites is lifted, `a (p − (p − 1) a)`, with p by the factor (`light_of` in `particle_renderer.cpp`), fitted to the exact result over
  dark pictures. Against that result the error is 0.09 of the full brightness on average for `$addself` (it was 0.2), 0.14 for additive (0.19).
- `$mod2x` can brighten to twice the display value at most (4.6 times the light); the game's has no such limit.
- To be exact, the shader would have to read what is on the screen (GXM can; vitaGL doesn't offer it).

## 5. The goo of the Spitter's acid

docs/SPEC_infected_behaviour.md, section 9.
