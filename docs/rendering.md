# Rendering

Status: design stub — implementation starts in Milestone 1 (context) and
Milestone 2 (renderer). This document grows with the code.

## Baseline

- **OpenGL 4.1 core profile** everywhere. macOS caps OpenGL at 4.1
  (deprecated but functional), and one API level on all platforms beats
  per-platform paths. Consequences: no compute shaders, no DSA, no
  `glDebugMessageCallback` (use `glGetError` sweeps in Debug builds).
- Loader: glad (GL 4.1 core, no extensions initially).
- The renderer sits behind a small engine-owned API (`Shader`, `Mesh`,
  `Texture2D`, `Camera`, `DebugDraw`); game code never calls GL directly.
  This keeps a later backend swap (GL 4.6 path or Metal/Vulkan) contained.

## Conventions

- Right-handed, +Y up, -Z forward (matches glTF).
- Units: meters. Depth: standard [-1, 1] clip (GL default), reversed-Z only
  if depth precision ever becomes a real problem.
- Colors: sRGB framebuffer; albedo textures sRGB, data textures linear.

## Planned progression

1. Clear screen (M1) ✅
2. Triangle → textured cube (M2) ✅
3. Many meshes, camera, Blinn-Phong directional light, debug lines (M2) ✅
4. glTF environment, materials (M3) ✅
5. Textured materials from glTF images (M12) ✅
6. Directional shadow map for the sun (M13) ✅
7. Particles (M14) ✅
8. Post-processing: bloom, ACES tonemap, FXAA (M15) ✅
9. Procedural sky + sun disc (M40) ✅
10. Point lights — later, if the maps ever need them
11. Frustum culling — only when the map is big enough to need it

## Post-processing (M15)

The 3D world renders into an off-screen HDR target, then resolves to the
screen through up to five fullscreen passes:

1. **Bright pass** — keep what should bloom, at half resolution
2. **Blur H** and 3. **Blur V** — separable Gaussian
4. **Composite + ACES tonemap** — add bloom, apply exposure, map HDR → LDR
5. **FXAA** — edge-aware smoothing on the tonemapped result

`PostFx::begin_scene()` binds the HDR target; `PostFx::resolve()` runs the
chain. **The HUD and ImGui draw after `resolve()`**, straight to the default
framebuffer, so text is never tonemapped, bloomed or blurred.

`postfx_math.h` holds the curves (`luminance`, `bloom_weight`,
`aces_tonemap`, `half_resolution`) in `engine`, headless and unit-tested.
Note the shaders in `postfx.cpp` implement the same formulas in GLSL — the
tests lock the curve shape down, they cannot prove the GLSL copy matches. If
you change a curve, change both.

### Decisions worth keeping

- **HDR is requested, not assumed.** `RenderTarget::create(..., hdr=true)`
  tries RGBA16F and silently falls back to RGBA8 if the framebuffer is not
  complete. WebGL 2 only supports float colour attachments with
  `EXT_color_buffer_float`, and probing the framebuffer beats parsing
  extension strings — a driver can advertise the extension and still refuse
  the attachment. Ask `hdr()` for what you actually got.
- **A soft knee on the bright pass.** A hard `luminance > threshold` cut
  makes bloom pop on and off as pixels cross it, which is very visible on a
  moving muzzle flash.
- **ACES over Reinhard**, because it keeps saturation in the highlights
  instead of washing bright colours toward white. Be aware the Narkowicz fit
  used here *reaches* 1.0 near an input of 7.8 — it does not asymptote.
- **A fullscreen triangle, not a quad**, drawn from `gl_VertexID` with no
  vertex buffer at all. One primitive, no diagonal seam.
- **`begin_scene()` re-enables the depth test** that `resolve()` turns off
  for its 2D passes. Forgetting that renders the world with no depth test,
  which looks like random geometry sorting.
- **A degenerate size is clamped, not rejected.** The browser canvas reports
  0×0 until it is laid out, so failing on it aborts startup on the web while
  working fine natively.

Native rendering uses `GL_FRAMEBUFFER_SRGB` for the final encode. The
browser writes sRGB values to the canvas in the last shader, either
composite or FXAA. Both paths keep the 8-bit LDR intermediate linear
for edge detection. ImGui draws its own display colours afterward.

## Sky (M40)

`eng::Sky` replaces the flat clear colour with a procedural sky: a
horizon-to-zenith gradient plus a sun disc and halo, evaluated in one
fullscreen fragment shader. No cubemap and no texture — a gradient is
cheaper to evaluate than to fetch, and it adds nothing to the `assets/`
bytes every browser player downloads.

The sun is the point of it. `Sky::draw` takes the same direction vector the
lit shader gets as `u_light_direction`, so the disc lands exactly where the
shadows say the light comes from; before this the frame had nothing in it to
explain the shadow direction. Aiming the camera straight down
`normalize(-kSunDirection)` puts the crosshair on the middle of the disc,
which is the check to re-run if either side ever moves.

### Decisions worth keeping

- **Drawn last of the opaque work, not first.** The triangle sits exactly on
  the far plane (`gl_Position.z == w`) and the pass runs with `GL_LEQUAL`, so
  the depth test throws away every fragment the arena already covered and the
  shader only ever runs on sky you can actually see. Drawing it first with
  depth writes off is one line shorter and shades the whole frame, most of it
  for the world to paint over immediately.
- **Into the HDR target, with the rest of the scene.** That is what lets the
  sun feed bloom. Disc radiance is `sun_intensity` (14) — far above the 1.0
  bloom threshold — while the gradient stays below 1.0, because a whole
  hemisphere over the threshold would veil the entire frame.
- **The halo is what blooms, not the disc.** A hard-edged disc two degrees
  across aliases in the half-resolution bright pass; a soft
  `exp(-(1 - cos angle) * falloff)` glow around it does not. `halo_falloff`
  started at 70 and held the sky saturated for 20-odd degrees, which read as
  a white hole rather than a sun; 220 puts the glow at 1/e about 5 degrees
  out and gone by 12.
- **Depth state is restored, not saved.** `Sky::draw` puts `GL_LESS` and
  depth writes back afterwards, the same way `ParticleRenderer::draw` does —
  `PostFx::begin_scene` is what re-enables the depth *test* each frame.
- **The clear colour is now black**, and is never meant to be seen. Flat
  black in a frame means the sky pass did not run, rather than "that is the
  background".

### Distance and height fog (M88)

Each arena sets its sky gradient, clear radius, density and height falloff
together in [scene lighting](maps.md#materials-and-lighting). Fog follows the current horizon
colour, including live edits in the debug panel. Low samples density at
the midpoint of the hazy section of the ray. High integrates it with
Simpson's rule. Both cap coverage at 48% to preserve silhouettes on the
longest sightlines. The viewmodel and HUD stay clear.

## Particles (M14)

Split the same way as shadows: `ParticlePool` (`engine`, headless, unit
tested) owns the simulation; `ParticleRenderer` (`engine_platform`) draws it
as camera-facing quads in **one instanced draw call**.

Simulated on the CPU, not in a compute shader — OpenGL 4.1 and WebGL 2 have
no compute (ADR 0003). A few thousand particles is nowhere near a CPU budget
problem at 60 Hz, and the alternative (transform feedback) buys nothing at
this scale.

### Premultiplied alpha, one pass

Blending is `GL_ONE, GL_ONE_MINUS_SRC_ALPHA` and colors are premultiplied.
That gets both looks a shooter needs out of a single pass and a single
batch:

- **alpha 0, bright RGB** → pure additive glow (muzzle flash, sparks)
- **alpha > 0** → an opaque puff (dust, blood)

Without this the system would need two batches and a sort between them.

The sprite is a computed radial falloff, not a texture — one less asset to
ship for no visual difference at these sizes.

### Other decisions worth keeping

- Particles **test** depth but do not **write** it. Writing depth would make
  particles from the same burst punch holes in each other.
- The instance buffer is orphaned (`glBufferData(..., nullptr, ...)`) before
  each upload so the driver hands back fresh storage instead of stalling on
  the previous frame's draw.
- Drag is exponential (`v *= exp(-drag*dt)`), so behaviour does not change
  with frame rate. A linear `1 - drag*dt` damping would.
- A full pool **drops** the excess rather than growing. An effect firing
  every frame must not be able to consume memory without bound.
- The pool has its own hash, deliberately **not** `game/shared/rng.h`.
  Gameplay randomness has to stay bit-exact for prediction and replay, and
  nothing cosmetic should be able to reach into it. Particles also advance
  on the render clock, not the fixed tick, for the same reason.

Muzzle flash needs its own tuning: the muzzle sits well under a metre from
the camera, so sizes and speeds that look right out in the arena become
screen-filling drifting orbs there. Where it spawns is not a constant — it
comes from the held weapon's own `muzzle` marker node (see below).

## First-person viewmodel (M46)

The held weapon is drawn from the camera basis: local +X is the camera's
right, +Y its up, -Z where it is looking, and the origin is the grip. Bob,
sway, recoil, reload and switch are all offsets and rotations **about the
grip** on top of that, which is why one set of them serves five weapons —
every model in `assets/weapons/*.glb` puts its origin in the hand.

Right and down are fixed for the arsenal; **forward is not**. The arm
extends until the weapon's business end is a fixed distance from the eye, so
a 1.30 m sniper is held at the shoulder and a 0.33 m knife out in front,
with no per-weapon constant. Reach comes from the model's own bounds.

Four rendering decisions worth keeping:

- **Its own projection, after a depth clear.** Same FOV and aspect as the
  camera, near plane 0.01 instead of 0.05. The clear is the anti-clipping
  mechanism — there is no world depth left to lose against, so walking into
  a wall puts the gun in front of the wall rather than a barrel through it.
  The FOV *must* match, or a point projects to a different pixel in the two
  matrices and the flash lands somewhere other than the drawn muzzle.
- **After the particles and debug lines, not before.** They still need the
  world's depth buffer to be occluded by the world; clearing it first would
  put impact sparks through pillars. The cost is that the gun overdraws the
  part of its own flash that falls on the barrel, which is what a real flash
  does anyway.
- **Inside the HDR target**, so the flash still feeds bloom.
- **Casts no shadow, receives them.** It is not in `draw_items`, so the
  depth pass never sees it — a gun-shaped shadow on the floor beside a
  player who cannot see their own body would be worse than none. Its
  transform is a genuine world position, so the lit pass shadows it for
  free and the gun darkens when you step into a pillar's shade.

The **`muzzle` marker node** is what keeps weapon identity out of the
client: a mesh-less node read by name, exactly like a map's `spawn_N`. Its
absence is meaningful — a melee weapon has none, and that is the whole
mechanism preventing a knife swing from spitting fire. Recoil is scaled from
the weapon's own config (damage × pellets), so a new `.cfg` gets a kick that
matches its stats without a line of code.

Everything here is **render-clock cosmetic** and must never feed the fixed
tick — the same rule particles follow. Recoil deliberately does not move the
camera: aim punch would change where bullets go, which is simulation.

## Animated horde (M131)

The horde uses the [Quaternius model](../assets/models/zombie/) and the
engine's glTF skin loader. All six kinds share a mesh. A snapshot selects
the clip and the server's wind-up determines the time to contact. The punch
reaches forward halfway through its clip. A climb supplies the limb motion
while the server supplies the arc over the sill. The last third of a death
uses ordered coverage to fade out before the slot is freed.

`HordeBatch` packs one visible actor per RGBA32F texture row. Four texels
hold the normal correction, tint and opacity. The remaining 108 texels
hold 27 joint matrices, each pre-multiplied by the model transform to
save four texture reads per vertex per pass. The full 48-actor view
uploads 86,016 bytes once. The vertex
shader reads the row indexed by `gl_InstanceID`. One instanced draw serves
the entire horde in each enabled pass.

Actors outside the camera bounds skip animation and drawing. Rows within
26 metres come first so the shadow pass uses a shorter instance count.
Beyond that distance poses refresh at 12 Hz or when the clip changes.
Positions and facing still interpolate every frame.

The Linux PR jobs compare the original generated character and per-actor
draws with the new model and instancing. Both runs frame 48 actors in an
enclosed courtyard without intervening cover. This measures the cost of
the complete change, including the extra mesh detail. Browser timings
come from the smoke test's eight-second sample. Native timings skip the
first twelve frames with vertical sync disabled.

## Ambient occlusion, shadows and reflections (M13, M88, M113)

All three geometry passes share a `DrawItem` list and joint poses for
actors. The map renderer uploads static batches once per map load.
Each pass tests their bounds against its own frustum, so an offscreen
caster can still shade the player. Both depth passes use the same alpha
cutoff as the colour pass. Blended glass leaves depth untouched.

1. With shadows enabled, render casters from the sun into a 1024² (Low)
   or 2048² (High) depth atlas. Project each map's bounds along three
   pairs of light-space axes and pick the smallest area. The far tile
   keeps this projection. The other tiles crop its XY axes around the
   eye and keep the full caster depth. Low uses two tiles and High four.
   The split distances mix 80% logarithmic and 20% linear spacing.
   Snap each crop to whole texels and use radial distance to blend over
   the final tenth of each range. A turn in place leaves the grid still.
2. With ambient occlusion enabled, render camera depth into the scene's
   nearest-filtered 24-bit depth texture. Reconstruct view positions and
   normals at half resolution, sampling six (Low) or twelve (High)
   neighbours within a metre. A 3×3 bilateral blur rejects depth breaks.
   These passes borrow bloom's two buffers until the lit draw finishes.
3. Clear depth and draw opaque and masked surfaces with the sun, ambient
   and up to eight nearby lamps, then the sky and back-to-front glass.
   Occlusion darkens diffuse sky light and sky reflections. The sun shadow affects direct
   sunlight alone. The viewmodel receives shadows but uses a separate
   projection and skips screen-space occlusion.

### Metal and roughness

The same GGX distribution, Smith masking and Schlick Fresnel term light
a material under the sun and each lamp. Metallic controls the fraction
of coloured reflection. Roughness broadens the highlight and picks a
filtered sky row. Baking the sky once per parameter change keeps the
map's horizon, zenith and sun direction consistent. Diffuse irradiance
uses spherical harmonics scaled by the authored ambient colour.
The sharp solar highlight comes from direct lighting. Sky sampling uses
a 2D texture on unit 5 in the desktop and WebGL shaders.

### Acne, and what fixes it here

Three mitigations, because no single one is enough:

- **Front-face culling for opaque sun casters.** The recorded depth is the
  caster's back face, so self-shadowing errors land on surfaces already
  facing away from the light.
- **Slope-scaled bias.** Surfaces edge-on to the light span more depth per
  texel, so the bias grows with `1 - dot(normal, light)`. A constant bias
  large enough for grazing angles causes visible peter-panning everywhere
  else.
- **Hardware comparison sampling** (`GL_COMPARE_REF_TO_TEXTURE` +
  `sampler2DShadow`). Low averages four rotated samples. High uses nine
  bilinear lookups to implement a weighted 5×5 kernel. Bias scales with
  texel size and the fitted depth range.

### WebGL 2 notes

`GL_DEPTH_COMPONENT24` + `GL_UNSIGNED_INT`, `GL_COMPARE_REF_TO_TEXTURE` and
`sampler2DShadow` are all core in GLES 3.0, so the same path runs in the
browser. Two divergences:

- A depth-only framebuffer needs the draw buffer switched off. Desktop uses
  `glDrawBuffer(GL_NONE)`; GLES has no singular form, so the web path uses
  `glDrawBuffers(1, {GL_NONE})`.
- **GLSL ES has no default precision for `sampler2DShadow`**, so the shader
  fails to compile with "No precision specified" unless `glsl_preamble()`
  declares one. This compiles fine under emcc and only fails when the
  shader is actually linked in a browser — see the verification note below.

## Textures and materials (M12)

`load_gltf` decodes embedded images to RGBA8 via stb_image, and the client
uploads each one to a `Texture2D` that stays **index-aligned with
`GltfModel::images`**, so a material's `base_color_image` indexes the GPU
list directly. An image that fails to decode gets the magenta
missing-texture checkerboard rather than silently rendering untextured.

Three details that are easy to get wrong:

- **Color space.** Base color images are sRGB-encoded but the lighting math
  is linear, so they upload as `GL_SRGB8_ALPHA8` and the hardware converts
  on sample. Data textures (normals, roughness, masks) must *not* do this.
- **No vertical flip.** glTF's UV origin is top-left, stb decodes top row
  first, and GL treats the first row as `t = 0`. The two conventions cancel;
  flipping (the usual reflex) would be wrong here.
- **UVs are authored in world units.** `tools/gen_arena.py` scales each
  box's UVs by its real size (`TEXTURE_SCALE` texels/m) instead of a 0..1
  unwrap, so texel density is constant and a 40 m floor tiles ~20 times
  rather than stretching one texture across it. This is why the arena emits
  one mesh per box: the UVs differ per box even where the material doesn't.
  Samplers use `REPEAT` wrap, and the source textures are generated seamless
  (`tools/gen_textures.py` wraps its noise lattice modulo the tile size).

The client batches repeated pieces by material and 20 m cell, setting the
albedo, normal texture, coverage and emissive colour per batch. See
[map authoring](maps.md) for the GLB fields and [browser tests](build.md#the-browser-smoke-test)
for measuring draw calls.

### Headless loads

`AssetCache` takes a `decode_images` flag. The dedicated server passes
`false`: it needs collision geometry, never pixels, and decoding is the
expensive part of loading a map. Image *slots* still survive the skip
(`GltfImage` entries with no pixels) so material indices stay meaningful.

## Verifying rendering changes

`eng::save_framebuffer_png` reads the back buffer and writes a PNG. The
client exposes it as `--screenshot <path>`, captured on the final frame
before the `--run-seconds` quit:

```bash
./build/debug/game/fps_client --run-seconds 3 --no-vsync --screenshot /tmp/shot.png
```

It stalls the pipeline on `glReadPixels`, so it is a verification and
bug-report tool, not something to call in a hot loop. Rendering milestones
are expected to attach one of these rather than assert "it looks right".

`--fixed-yaw <radians>` and `--fixed-pitch <radians, + is up>` lock the view
direction so a screenshot run can aim at whatever the change under test
needs to show. Both apply offline and online. Pointing them at
`normalize(-kSunDirection)` — `--fixed-yaw 2.2143 --fixed-pitch 1.107` for
the current sun — is how the sky's agreement with the light gets checked.

`--weapon <1-5>` seeds the requested slot, which is the only way to put a
chosen gun in front of an automated screenshot — the 1-5 keys need a
keyboard. `--auto-walk` holds forward, which the viewmodel's bob needs
because the bob is driven by distance travelled and a stationary player has
none. `--auto-fire` PULLS the trigger every other tick rather than holding
it down: held, a semi-automatic weapon fires exactly once and then sits
there, so nothing that needed a shotgun or a sniper to keep shooting could
be verified at all. All three apply offline and online.

`--screenshot-at <seconds>` moves the capture off the final frame, which is
the only frame `--screenshot` alone can reach. Anything that exists only
*during* a transition — sights rising, a weapon coming up, a reload arcing, a
map rotating — is finished long before a run ends, so its evidence could not
be captured at all. The deadline is **seconds into rendering**, not since
process start: loading assets and opening a window costs over a second, and
every value below that used to land on frame 1.

```bash
# the sniper's 0.7 s raise, three frames along the clip
for t in 0.0 0.25 0.55; do
  ./build/debug/game/fps_client --weapon 4 --run-seconds 2 --no-vsync \
      --screenshot-at $t --screenshot /tmp/raise-$t.png
done
```

One caveat with teeth: `FixedTimestep::kMaxPendingTicks` is 8, so the first
rendered frame already contains up to 0.133 s of simulation. A transition
shorter than that — the rifle's 0.20 s sight raise is close — is mostly over
before any frame exists, and `--screenshot-at 0` is as early as it gets.
Verifying a *fast* transition means slowing it down in the config first.

`--connect <host:port>` is accepted as well as `--connect <host> --port <n>`,
because one address split across two flags is a thing to get wrong every
time. A value carrying a scheme is left alone: `rtc://host:7777` keeps its
port inside the string, because the WebRTC transport signals over the `ws://`
form of that whole URL and never reads `--port`.

The **server** has `--bot-weapon <1-5>`, which is the same idea for the other
side of the wire. Bots were pinned to slot 0, so verifying anything about the
smg, shotgun, sniper or knife in a real match meant editing a `.cfg` and
remembering to revert it. It is a verification hook, not a difficulty knob —
`--bot-skill` is that.

`--grenade <seconds>` pulls the pin one second in, holds it for that long,
then throws (M55). A grenade needs a held button *and* a release, and neither
can be produced from a command line without it. This one is **online only**,
and that is not an oversight to fix later: grenades are server-owned and
offline practice has no server to own them.

**Every one of these hooks has to be wired into BOTH the offline and online
branches, unless the thing it drives only exists in one of them**, and that is not a style note. `--fixed-yaw` and `--auto-fire`
were each silently offline-inert once, and aim-down-sights itself was
invisible online for four milestones because the one code path that advanced
it was the offline weapon tick — while every screenshot ever taken of the
feature was an offline one. The evidence was real and it proved the wrong
path.

**A clean emcc build does not mean the web client works.** Shader
compilation happens at runtime, so GLSL ES errors only surface in a browser.
M13's missing `sampler2DShadow` precision built without a warning and broke
every web client. Serve the build and check the console:

```bash
cd build/web/game && python3 -m http.server 8931
```

## Frame study

Pull request checks compare Cold Store and 48 animated zombies at 1280×720
on Mesa software GL and Chrome SwiftShader. Each pair shares one job, binary,
quality preset, path and animation clock. Each run skips 12 frames and
records 72 intervals between swaps. The median averages the central two
values. P95 uses the nearest rank. Four extra frames synchronize at pass
boundaries to estimate costs separately. Native stage times include
synchronization overhead and do not add up to a normal frame time. Chrome
can queue WebGL work across processes. Treat its stage timers as submission
costs only and use the full frame intervals for browser comparisons.

Desktop runs use `--no-vsync --run-seconds 300 --frame-study after` with
`--map maps/coldstore.glb` or `--horde-benchmark instanced`. Supply
`--quality off`, `low` or `high` and a `--screenshot` path. For the reference
path change `after` to `before`. Browser runs use `node tools/web_smoke.mjs`
with the same quality and study flags, `--screenshots DIR` and either
`--map maps/coldstore.glb` or `--horde instanced`. The desktop and web
frame-study artifacts include matched final poses, JSON and a Markdown
table linking each measurement to its capture.

Cold Store follows a sideways pass along the sorter. The crowd uses the
existing courtyard camera and animation atlas. Ambient occlusion and lit
draws share camera depth using identical, invariant vertex transformations.
Only opaque passes use the retained depth. Glass keeps its original sorting.

For visual review the Linux worker also captures the dispatch signs under
fire and eight consecutive frames of a live match at each quality preset.
Use `--screenshot-burst PREFIX` with `--screenshot-at S` and `--run-seconds`
for numbered PNGs starting at the first rendered frame at or after S.
The live shots show motion and effects. Their timing depends on the match
and PNG readback, so they never enter the benchmark.

### What the first comparison showed

The [desktop study](https://github.com/YheChen/FPS/actions/runs/52073486022)
at `c8dc09f` found the world pass dominated Cold Store on High. At the end
of the path that pass took 212.87 ms before and 76.70 ms after. The shadow
pass took 34.21 and 33.81 ms. Reusing the occlusion pass's depth lets
hidden fragments fail early in the world pass. Combining static runs cut
average total draw calls from 642.4 to 216.7. High median / p95 dropped
from 293.16 / 302.98 to 164.35 / 167.38 ms.

The [browser comparison](https://github.com/YheChen/FPS/actions/runs/52073486011)
exposed a second issue. At pixel (1060, 356) on High the Cold Store wall
was RGB (29, 61, 102) in Chrome and (95, 134, 170) on desktop. Applying
the sRGB transfer to each browser channel predicts the desktop values.
The reference path keeps the old output for comparison. The new browser
path includes the cost of the conversion in its timings.

In that first pair all twelve medians improved. Two Off results had worse
p95 times. The desktop horde went from 50.89 to 59.30 ms and the browser
map went from 1776.10 to 2838.30 ms. Off skips the occlusion pass and
cannot benefit from its early depth rejection. The runners vary between
jobs. Compare each pair on its own worker.

### Paired frame times after visual fixes

Results at `d3b0614` include the final browser colour conversion. Values
are median / p95 in milliseconds at 1280×720. Lower is faster. Each row
compares two paths on one hosted runner. The
[desktop](https://github.com/YheChen/FPS/actions/runs/52079950329) and
[web](https://github.com/YheChen/FPS/actions/runs/52079950292) frame-study
artifacts retain the raw JSON and PNG pairs for 30 days. The numbers below
are software-renderer measurements. They do not predict GPU frame rates.

| Renderer | Scene | Preset | Before (ms) | After (ms) |
| --- | --- | --- | ---: | ---: |
| Mesa | Cold Store | Off | 91.22 / 94.74 | 89.68 / 95.56 |
| Mesa | Cold Store | Low | 191.66 / 197.51 | 113.28 / 118.32 |
| Mesa | Cold Store | High | 231.60 / 244.81 | 135.19 / 140.33 |
| Mesa | 48 zombies | Off | 39.76 / 41.69 | 40.61 / 43.44 |
| Mesa | 48 zombies | Low | 88.47 / 91.03 | 75.38 / 77.42 |
| Mesa | 48 zombies | High | 94.75 / 97.05 | 84.33 / 88.53 |
| Chrome | Cold Store | Off | 958.90 / 2007.30 | 913.35 / 1710.80 |
| Chrome | Cold Store | Low | 1942.05 / 2177.90 | 1857.35 / 3338.90 |
| Chrome | Cold Store | High | 2237.10 / 3981.40 | 2006.20 / 3906.80 |
| Chrome | 48 zombies | Off | 188.30 / 372.70 | 171.05 / 340.80 |
| Chrome | 48 zombies | Low | 330.15 / 663.60 | 310.35 / 627.00 |
| Chrome | 48 zombies | High | 371.65 / 744.30 | 339.25 / 677.50 |

The High map median dropped 42% on desktop and 10% in Chrome. The
desktop world pass fell from 159.80 to 62.95 ms. The two desktop Off
rows had slightly higher p95, and Off in the courtyard also had a higher
median. Chrome Low on Cold Store had a lower median but a 53% higher p95.
The earlier run did not reproduce this Low spike. Neither run isolates
its cause, so they do not establish a consistent improvement in stalls.

The wall sample now matches desktop at (95, 134, 170). In all six desktop
pairs the mean absolute channel difference was below 0.001% of full
scale. The separated dispatch lettering stayed legible at all presets.
In the three eight-frame bursts, the crowd crossed the windows and the
reload prompt stayed visible against nearby zombies. The High sequence
caught a hit and the damage ring as health dropped from 100 to 60. No
unexpected flicker, clipping or sudden jumps were visible in those short
sequences. They cannot rule out intermittent problems in longer matches.
