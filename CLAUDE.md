# PS2 engine: notes for Claude

## Goal
A graphics engine for a **third-person action game like Demon's Souls** on the PS2. It is the owner's personal pet
project, not for distribution. The look should be as photorealistic as the hardware allows, using modern techniques
that were not used on the PS2 in its day.

Owner's setup: MacBook Air M1 with PCSX2. No real PS2 yet (may get one), so stay within real hardware limits.

## Decisions already made
- `interior` and `lake` set the visual direction: the owner likes both. Both confirmed working in PCSX2 on 2026-12-25
  (interior holds 30 FPS there). The lake's PCSX2 frame rate has not been reported.
- The earlier alpine town is dropped. Do not revive it. Only its skeleton, animation and camera code is kept, in
  `reference/character`. The character model itself is to be replaced.
- No cel shading. No time of day: sunlight is static and baked.
- Pushing the right stick right must turn the view right. In this code that is `yaw -= in->rx` (it was reversed once).
- Circle is run. X is unassigned. R2 (also run) and L1/R1 (turn the camera) are demo leftovers and can be reassigned.
- Textures come from Poly Haven (CC0). Pulling free-use images from the web is fine with the owner. The GitHub repo is
  public, so use only CC0 or similarly free sources and record where each file came from.
- **Frame rate: a stable 30 FPS or better, everywhere.** This is a hard floor, not an average (decided 2026-12-26).
- The player character is a neutral stand-in for now; the real design comes later (decided 2026-12-26).

## Layout
| Path | What it is |
|---|---|
| `interior/`, `lake/` | Two self-contained demos, each with its own diverged copy of the renderer (see each README) |
| `reference/character/` | Skeleton, animation, follow camera (not compiled) |
| `tools/emutest/` | Headless PS2 test runner built on the Play! emulator (Linux only as written: EGL, GLEW) |
| `prebuilt/` | Known-good ELFs |
| `env.sh`, `setup_mac.sh`, `run.sh` | Toolchain paths, one-time Mac setup, boot in PCSX2 |

Within a demo, `src/main_ps2.c` is the PS2 side (IOP, pad, VRAM, DMA) and `src/render.c` does transform, clipping
and batching on the EE. `src/main_host.c` is a PC renderer, `tools/` is the offline pipeline, and `data/` holds its
output, which is linked into the ELF.

## Build and test
```
source .venv/bin/activate && source env.sh
make -C interior          # build/interior.elf
make -C interior bake     # regenerate data/ (path tracing; both demos together took under 10 min on 2 cores)
make -C interior host     # PC renderer: ./build/host --cam x y z yaw pitch out.ppm (run from the demo folder)
./run.sh interior         # boot in PCSX2
```
- After `make bake`, run `make` again. Rebaking is deterministic: on the original Linux machine it reproduced `data/`
  byte for byte. Expect small floating-point differences on a Mac.
- **The PC renderer is not proof that the ELF works.** It reads the vertex stream and skips the DMA, GIF tags,
  register setup and pad. It once looked perfect while both ELFs showed a black screen. Always boot the real ELF.
- `setup_mac.sh`, `run.sh` and the macOS branch of the Makefiles were written on Linux and have not been run on a
  Mac. Fix them first if they fail. The prebuilt toolchain may be Intel-only and need Rosetta
  (`softwareupdate --install-rosetta`).
- `tools/emutest`: `cmake -S . -B b -DPLAY=/path/to/Play-` (clone with submodules), then
  `ps2test game.elf outprefix 12 24` saves screenshots at those seconds and scripts pad input between them.

## PS2 traps we have hit
1. **DMA transfers max out at 65,535 quadwords.** The count register is 16 bits and larger sizes are silently cut,
   which hangs the GIF mid-packet. Use `send_normal()`, which splits.
2. **The PRIM field in a GIF tag only works in PACKED mode.** Vertex data uses REGLIST, so PRIM is written as an A+D
   register in each batch header (`BATCH_HDR_QW` must match the header size).
3. **Pad drivers:** load `rom0:SIO2MAN` and `rom0:PADMAN` first. The embedded PS2SDK ones gave no button data in Play!.
4. **CSM1 palettes** need index bits 3 and 4 swapped (`csm1_swizzle`).
5. Snap chunk centres to the vertex quantisation grid, or seams open between chunks.
6. FlushCache before DMA: the DMA controller reads main RAM, not the data cache.

## Budgets
| | Interior | Lake |
|---|---|---|
| Triangles drawn per frame | about 3k | about 18-31k |
| FPS in Play! (approximate timing) | 60 | about 15 |
| FPS in PCSX2 (owner's Mac) | 30 | not reported |
| VRAM used | 92% | 98% |

All geometry work runs on the EE core; **VU0 and VU1 are unused**. The on-screen counter shows FPS and thousands of
triangles (Select toggles it).

## Roadmap (suggested; confirm changes of direction with the owner)
1. **One engine.** Merge the two renderers into a shared `engine/`, with each place as a level it loads. The lake's
   renderer has the newer blend modes, mipmaps and mixed texture sizes; the interior's has the mirror floor, shafts,
   dust and fire flicker. Keep both levels looking the same as `prebuilt/`.
2. **Speed.** Move transform, clipping and lighting to VU1 microcode. Find out why the interior shows 30 FPS in PCSX2.
   A Souls-like needs steady timing, and the character, enemies and game logic still have to fit in the frame.
3. **Milestone 1:** a new, more detailed character walking around the study, lit by the room, at a steady 30 FPS or
   better. The room lighting is baked into textures, so moving characters need light probes baked per level.
4. **Milestone 2:** the same character at the lakeshore.
5. **Souls-like basics:** lock-on camera, dodge and stamina, attack animations with blending, hit detection, one enemy,
   collision with stairs and slopes, sound.
6. **Content pipeline:** Blender export, texture streaming (VRAM is nearly full per level), loading from disc.

## Open questions for the owner
- What is the setting, and what does the final player character look like?
