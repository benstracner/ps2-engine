# Golden-hour mountain lake: PS2 outdoor demo

A walkable lakeshore at sunset. A wooden jetty runs out into a mirror-calm lake, dense spruce forest climbs the slopes, and snow-streaked ranges fade into warm haze. The sun sits low in a notch between the ridges, so its glitter path runs straight across the water toward you.

**Run:** in PCSX2, use System > Boot ELF and choose `lake.elf`. You start on the jetty, facing the sun.

**Controls (DualShock 2):**

| Input | Action |
|---|---|
| Left stick or D-pad | Walk. You can go anywhere on the shore meadow and on the jetty. |
| Right stick, or L1 / R1 | Look around |
| Circle or R2 | Run |
| Select | Show or hide the frame-rate and triangle counter |

## Techniques

**Lighting, all baked offline by a path tracer** (`tools/bake.c`):

- **Walkable shore.** The shore is covered by unique lightmaps at 5 texels per metre (40 pages). They hold a soft sun with long golden-hour shadows from every tree and rock, the analytic sunset sky, and bounced light. The albedo baked into them varies: dry patches, lush patches and wet pebbles at the waterline.
- **Everything else is lit per vertex by the same tracer:** about 130,000 sample points covering the terrain, trees, reeds and grass.
  - Grass and reeds let light through when backlit.
  - Dense spruce lets very little through.
  - Tree cones in the shadow pass give the forests real shade.

**Atmosphere:**

- **Baked aerial perspective.** Every distant vertex gets extinction plus in-scattered light that depends on direction, toward the sun or away from it. Ridges fade into warm glare near the sun and into cool violet haze opposite it.
- **Tonemapping.** Light is kept in HDR and mapped through an ACES filmic curve. A grade then cools the shadows and warms the highlights.

**Water:**

- **Planar reflection.** The whole world is mirrored in the water plane, with every triangle clipped to below the waterline on the EE.
- **Depth clear.** The depth buffer is cleared with a full-screen "keep colour" pass before the real scene is drawn.
- **Fresnel water surface.** The water is blended over the reflection with a per-vertex Schlick Fresnel term.
- **Shallows.** Near the shore you see the pebbly bottom through tinted water.
- **Breeze.** Patches where the breeze breaks up the reflection drift slowly across the lake.
- **Sun glitter.** Glints are generated each frame along the sun's reflection path. They twinkle with hashed lifetimes.

**Terrain, about 12 km across:**

- A single triangulated mesh (TIN). Points are chosen by screen-space error as seen from the shore, so ridgelines are dense and flat ground is sparse. The shoreline is refined to 5 m.
- Textures are chosen per triangle with a triplanar-style projection. Neutral "structure" textures handle distance (mountain gullies, distant meadow mottling, forest canopy), and the vertex colours carry the hue, so there are no tiling seams.
- The walkable shore gets an extra pass that multiplies grayscale photo detail into the framebuffer (GS blend Cd·As). This gives centimetre-scale detail on top of the 20 cm lightmaps.

**Forest:**

- About 3,200 spruces in three levels of detail:
  - Near trees use about 70 needle sprays plus crossed silhouette cores.
  - Mid-distance trees are crossed cards.
  - Far trees are single cards turned toward the shore.
- Forest-edge strips: rows of spruce silhouettes laid along arcs around the shore, so the far slopes read as unbroken forest.
- The reflection pass always uses the cheap tree level of detail.

**Camera effects:** veiling glare that blooms over the silhouettes around the sun, faint lens ghosts, and a vignette. The glare fades when a tree near you blocks the sun.

**Sky:** a gradient dome that matches the baked sky exactly, scrolling sunset clouds, and a layered sun glow.

## Budgets (host reference renderer, typical views)

| Budget | Usage |
|---|---|
| Triangles processed | 35–50k per frame |
| Triangles drawn | 18–30k per frame, of which 6–9k are the reflection |
| GS stream | Up to about 190k quadwords |
| VRAM | 98% used: two 512×448 framebuffers and Z, 29 mip-mapped photo textures, 40 lightmap pages |
| RAM | About 15 MB of 32 MB |

The frame-rate counter (Select) shows how PCSX2 copes. Most of the EE time goes to the reflection pass and the forest.

## Rebuilding

You need the PS2DEV toolchain (`PS2SDK` set) plus Python 3 with numpy, scipy and Pillow. The photo textures are Poly Haven CC0 scans in `textures_src/`.

```
make bake      # textures -> scene -> path tracing (~5 min on 2 cores) -> lightmaps + vertex colours -> data/
make           # build/lake.elf
make host      # build/host: PC software rasteriser of the exact GS packet stream (mips, blend modes, alpha test)
./build/host --cam -12 -99 -95 -0.40 0.02 out.ppm     # y = -99 puts the eye at standing height
```

## Files

| Path | Contents |
|---|---|
| `tools/gen_textures.py` | Photo and procedural textures: foliage, treeline, canopy, mountain, clouds, detail maps |
| `tools/texlib.py` | Shared texture helpers: noise, foliage, mips, palettiser |
| `tools/build_lake.py` | Terrain, forest, jetty, rowboat, rocks, ground cover, water, sky; writes the bake input |
| `tools/bake.c` | Outdoor path tracer |
| `tools/compose.py` | Tonemapping, aerial perspective, lightmap pages, world packing (World v4) |
| `src/render.c` | EE renderer: mirror pass with water-plane clipping, Fresnel, scrolling, blend modes |
| `src/lake.c` | Camera, sun glitter, glare and lens ghosts |
| `src/main_ps2.c` | VRAM layout (mixed mip and single-level textures), GS register setup, DMA |
| `src/main_host.c` | Reference renderer |
