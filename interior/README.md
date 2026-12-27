# Sunlit Study: PS2 interior lighting demo

A single room (an alpine study with a fireplace, bookshelves, a desk and three tall windows) lit by late-morning sun. The goal was the most photographic lighting the PS2 can show. All the expensive light transport happens offline, and the console spends its time on cheap tricks that read as modern rendering.

**Run:** in PCSX2, use System > Boot ELF and choose `interior.elf`.

**Controls (DualShock 2):**

| Input | Action |
|---|---|
| Left stick or D-pad | Walk |
| Right stick, or L1 / R1 | Look around |
| Circle or R2 | Walk faster |
| Select | Show or hide the frame-rate and triangle counter |

## What is on screen

- **Path-traced global illumination, baked.** An offline C path tracer (`tools/bake.c`, OpenMP) gathers the light for every lightmap texel:
  - a soft-edged sun,
  - the sky seen through the window openings (importance-sampled through the window "portals"),
  - the glowing embers in the fireplace,
  - three bounces of indirect light.

  The result is denoised, multiplied into each surface's photo texture (Poly Haven CC0 scans) and stored as unique texture pages. Sunlight bounced off the floor warms the ceiling, the corners darken naturally, and the shadows soften with distance.
- **Filmic tonemapping.** The bake is kept in HDR, then mapped through an ACES filmic curve. A colour grade puts warm tones in the highlights and cool tones in the shadows, the way a camera would, and the result is palettised to 8-bit.
- **Reflective varnished floor.** The room is rendered a second time, mirrored under the floor. The floor is then blended over that reflection with a per-vertex Fresnel term: about 5% reflective looking straight down, about 45% at grazing angles.
- **Volumetric light shafts.** Every window pane gets an additive prism along the sun direction. Dust motes drift and sparkle inside the beams and fade near the lens.
- **Firelight.** The ember glow flickers using a few incommensurate sine waves plus a little noise.
- **Other polish.** A view of the alpine valley outside the windows (rendered with the earlier town engine), a lens vignette, and 512×448 framebuffers. The smaller framebuffers leave room for 63 unique 128×128 texture pages in the GS's 4 MB of VRAM.

## Budgets (measured with the host reference renderer)

| Budget | Usage |
|---|---|
| Triangles | About 2,800 per frame, including the reflection pass |
| RAM | About 7 MB of 32 MB |
| VRAM | 92% used |

## Rebuilding

You need the PS2DEV toolchain (`PS2SDK` set) plus Python 3 with numpy and Pillow.

```
make bake      # scene -> path-traced lightmaps (~4 min on 2 cores) -> textures -> runtime geometry
make           # build/interior.elf
make host      # build/host: a PC software rasteriser that renders the same GS packet stream
./build/host --cam 1.6 1.62 1.9 -2.55 -0.12 out.ppm
```

## Files

| Path | Contents |
|---|---|
| `tools/build_scene.py` | Room geometry, materials and lightmap chart packing |
| `tools/bake.c` | Path tracer |
| `tools/compose.py` | Tonemapping, grading, palettising and effect textures |
| `tools/export.py` | Runtime geometry, reflection flags, shafts and glows |
| `src/render.c` | EE transform, clip and cull, mirror pass, batching into GS packets |
| `src/room.c` | Camera, dust and fire flicker |
| `src/main_ps2.c` | IOP and pad setup, VRAM upload, DMA chains |
| `src/main_host.c` | Reference renderer |
