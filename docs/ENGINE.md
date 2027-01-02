# Engine design and contracts

One engine (`engine/`), one level so far (`levels/lakehouse/`: a study in a cabin on a lakeshore), one ELF. It grew out
of two demos, `interior` and `lake`, which are in the git history up to commit a2fcb4e.

## The rule that outranks the others: 30 FPS, always
Every frame must finish inside 2 vsyncs (33.3 ms) everywhere the player can stand and look.
- Budget at the worst view: **EE 14 ms** (game 3, character 2, culling + DMA lists 4, clipped path 5), **VU1 24 ms**,
  GS fill under 5 Mpixel textured. Total frame work at most **28 ms** in `tools/pcsx2/ps2test.sh`.
- PCSX2 does not model EE cache misses, bus contention or GS fill time, so real hardware is slower. Leave margin, count
  fill in the PC renderer, and never trade the margin away for detail.
- The two demos it replaced, measured 2026-12-26 (EE time per frame): interior 16.7 ms; lake 83 ms (about 2 us per input triangle).

## Conventions
Metres, +y up. `fwd = (sin yaw cos pitch, sin pitch, cos yaw cos pitch)`, `right = (-fwd.z, 0, fwd.x)`. Yaw decreases when
the right stick goes right (`yaw -= in->rx`), pitch increases when it goes up. Water plane at y = 0. Vertex colour 128 = 1.0.
Outside faces are counter-clockwise (normal = (b-a) x (c-a)).

## Level map: `lakehouse`
Lake coordinates are the world coordinates. The room is turned 180 degrees about y and
placed on the shore near the jetty (centre about x = 4, z = -108, final value in `level.json`), so its big south windows
face the lake and the low sun. One sun for everything: the lake's, `normalize(-0.42, 0.105, 0.90)`. A real door leads out to a
porch with a view of the jetty. The player walks in and out with no loading. The sunset comes in almost level, so the light
reaches the bookshelf wall: the study keeps its materials and mood, but goes from late morning to golden hour.

## Data flow
```
levels/lakehouse/tools/*  --> build/scene.npz + build/level.json      (generic, "level contract" below)
engine/tools/pack.py      --> levels/lakehouse/data/level.bin          (VU1-ready packets, textures, collision, probes)
engine/                   --> engine/build/lakehouse.elf (and build/host, the PC renderer)
```
`data/level.bin` is committed, `build/` is not.

### Level contract (written by the level tools, read by engine/tools/pack.py)
`scene.npz`:
| Array | Type | Meaning |
|---|---|---|
| `P` | f4 (n,3) | position, world metres |
| `UV` | f4 (n,2) | texture repeats |
| `C` | u1 (n,4) | baked colour and alpha, 128 = 1.0 |
| `T` | i4 (m,3) | triangles |
| `TM` | i4 (m) | material index per triangle |
| `TEX` | u1 (k,128,128,4) | sRGB texels, alpha 128 = 1.0 |

`level.json`:
- `materials`: list of `{name, tex, flags, zone, passes, order, min_dist, max_dist, cls}`
  - `flags`: subset of `blend cutout twosided add mul water floor scroll_water scroll_cloud scroll_mist flicker`
  - `zone`: `out` or `in`. `passes`: subset of `main lake_mirror floor_mirror`. `order`: draw order inside a pass (int).
  - Geometry in `lake_mirror` is **already clipped offline** to y >= 0 (split triangles that cross the water; leave out what
    can never be seen reflected), so the console never clips against the water plane. Same for `floor_mirror` and the floor.
    Give a triangle that differs between passes its own copy with its own material.
  - `min_dist`/`max_dist`: horizontal camera distance LOD range, 0 = none. LOD is chosen per packed chunk.
- `textures`: list of `{name, mips: bool, alpha: none|cutout|blend}` in `TEX` order
- `spawn {pos, yaw}`, `sun {dir, color, energy}`, `lake {x0,z0,x1,z1}`
- `zones`: `in: {boxes: [[x0,y0,z0,x1,y1,z1], ...], gain}`, `out: {gain}`. `gain` is the eye-adaptation target exposure
  multiplier while the camera is in that zone. Optional in `in`: `max_view_dist` with `view_center [x,z]`: from farther
  away the room is not drawn at all (the level must then close the windows with opaque cards of its own).
- Optional: `views`: list of `{name, pos, yaw, pitch}` for `tour`; `floor_plane {y}`: the plane of the floor mirror;
  `lod_bias` per texture (added to the mip level constant); npz `TO` f4 (m,2): LOD anchor x,z per triangle, so that all
  triangles of one object switch together (without it: a 16 m grid). A `cls` of `shaft` or a `flicker` material means the
  level brings its own light shafts or fire glow, and the engine then only adds the dust.
- `portals`: list of `{name, corners: [4 x xyz], outward: xyz}`: every window and door opening between `in` and `out`
- `collision`: `heightfield {x0,z0,cell,nx,nz}` with array `HF` f4 (nx,nz) in the npz (row = x); `floors`: list of
  `{x0,z0,x1,z1,y0,y1,axis}` (flat when y0 = y1, else a ramp from y0 to y1 along `axis` x or z; use ramps for steps);
  `boxes`: list of `[x0,y0,z0,x1,y1,z1]`; `cylinders`: list of `[x,z,r,y0,y1]`; `bounds [x0,z0,x1,z1]`; `min_ground`
  (deepest y the player may wade to)
- `probes`: list of regions `{zone, x0,y0,z0, dx,dy,dz, nx,ny,nz, first}` into npz `PR` f4 (N,13): 12 values = irradiance as
  SH L1 per colour channel, order `r0 rx ry rz g0 ... bz`, already convolved so that E(n) = c0 + dot(c.xyz, n), **without**
  the direct sun; then sun visibility 0..1. Index = ((ix*ny)+iy)*nz+iz. Bad probes (inside walls) are filled from neighbours.
- `fx`: `shafts` (8 corners each: 4 at the glass, 4 at the end), `fires` `{pos, w, h}`
- `props`: things the game places, `{kind, pos, yaw}`; the only kind so far is `dummy` (`engine/src/dummy.c`)
- `exposure {in, out}`: the exposure each zone was graded with (for matching the character)

### Runtime contract
C interfaces are fixed in `engine/src/level_api.h` (world queries) and `engine/src/game.h` (player and camera). The game
code never includes PS2 headers and must also build with the Mac compiler.

## Rendering plan
Everything goes through one VIF1 DMA chain built by the EE each frame.
- **VU1 path (nearly all geometry).** pack.py cuts meshes into small, spatially tight chunks of ready-made VU batches that stay
  in main RAM and are sent by DMA `ref` tags. The EE only culls chunks and writes tags. Microcode does transform, perspective,
  back-face and guard-band rejection (ADC bit), fog-free colour, STQ, and XGKICK with double buffering.
- **Clipped path (EE).** Only triangles that really cross the near plane or the guard band. VU0 repeats VU1's own test on the
  batches near the camera to find them, so both agree on every vertex.
- **Texture cache.** VRAM is a set of slots; textures live in main RAM and are uploaded in the same DMA chain just before
  first use; the slot needed last according to the previous frame's bind order is replaced. Total level textures may be far larger than VRAM; textures used in one frame should not be.
- **Zones and portals.** Inside, outdoor geometry is culled against the visible portals; outside, the room is drawn only when a
  portal can be seen. The lake mirror pass is skipped when no water can be seen.
- **Post.** Bloom (downsample, blur, add), eye adaptation (framebuffer gain eased between zones), vignette.
- **Character.** Lit from probes plus the sun with a tonemap table, a specular/rim term, and a shadow.
- **Sword** (`sword.c`). A longsword built in code, sits in the right hand's bone. Points that share a place and a direction are lit once. Each vertex mirrors the light probe and the sun, so the steel glints as it turns.
- **Swings.** `SWING` in `tune.h` holds times, stamina, damage, step length and the part of the swing that cuts. `clips.py` reads the same table and
  makes the clips from the path of the sword: the arm is solved to follow it. In a swing the feet are planted as in a walk; in a roll the clip moves them.
- **Hits** (`swing_cut` in `game.c`). Between two frames the blade is moved along an arc in small steps, only within the cutting part of the swing, and tested
  against an upright cylinder per target. So a swing lands the same at any frame rate. A wall between chest and blow stops it. A blow freezes the
  player for a moment (`stop`), throws sparks (`fx.c`) and rocks the dummy (a damped spring on its vertices, `dummy.c`).
- **Being struck** (`game_hurt(game, way, damage)` in `game.c`, the one way in for an enemy). Returns 0 in the safe part of a roll and when dead. Anything else he
  does is broken off for a flinch: `FLINCH` in `tune.h`, clips made like the swings, one for blows from the front and one from behind. Without health left he
  falls the way there is room (`room_to_lie`), the picture goes black (`game_fade`), and `game_place` starts again at the level's spawn.

## Test arguments of the ELF (`tools/pcsx2/ps2test.sh elf outdir seconds args...`)
- `view x y z yaw pitch [name]`: fixed camera, prints PERF, saves `host:<name>.tga`, prints `TEST DONE`
- `tour`: runs the level's list of standard views, one PERF line each, plus the worst one. `tour shots` saves
  screenshots too. The `fig_*` views at the end put the character close to the camera (room, jetty, over the water, locked on, rolling, dropping off the jetty, a quick swing striking, the heavy one raised, flinching, dead, the picture going dark)
- `walk`: scripted controller input through `game_update` (out of the door, to the jetty and back, then ten seconds of fighting a dummy, a blow, a deadly one and the new start), PERF for the worst frame.
  `walk n` saves a screenshot every n frames
- PERF line: `PERF <name> frame_us= ee_us= wait_us= tris_vu= tris_ee= tex_up= fps=` plus `gpu_us=` (VIF1 start to the GS FINISH signal: VU1, DMA and uploads;
  PCSX2 does not time pixel fill, use the fill counts of `engine/build/host`), `scan=` batches tested on VU0, `chain_qw=`.
  The PROF line splits `ee_us` by part of the frame.

## Who owns what
| Area | Directory |
|---|---|
| Renderer, packer, PC renderer, ELF main | `engine/` except the files below |
| Player, camera, character model and animation | `engine/src/game.[ch]`, `engine/src/character.[ch]`, `engine/tools/chr/` |
| Map, bake, probes, collision | `levels/lakehouse/` |
