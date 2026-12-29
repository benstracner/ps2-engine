# PS2 engine: notes for Claude

## Goal
A graphics engine for a **third-person action game like Demon's Souls** on the PS2. It is the owner's personal pet
project, not for distribution. The look should be as photorealistic as the hardware allows, using modern techniques
that were not used on the PS2 in its day.

Owner's setup: MacBook Air M1 with PCSX2. No real PS2 yet (may get one), so stay within real hardware limits.

## Decisions already made
- `interior` and `lake` set the visual direction: the owner likes both. Both confirmed working in PCSX2 on 2026-12-25
  (interior holds 30 FPS there). They are now merged into one level, `levels/lakehouse`, at golden hour.
- The earlier alpine town is dropped. Do not revive it. Only its skeleton, animation and camera code is kept, in
  `reference/character`. The character model itself is to be replaced.
- No cel shading. No time of day: sunlight is static and baked.
- Pushing the right stick right must turn the view right. In this code that is `yaw -= in->rx` (it was reversed once).
- Left stick moves, right stick looks, Circle held is run, R3 locks on (a flick of the right stick switches target), Select toggles
  the FPS counter. Circle tapped (let go within 0.2 s) rolls the way the stick points, or steps back when standing still. R1, R2, L1, L2 stay free for attack and block.
- **Combat plan, part 1** (approved 2026-12-29): lock-on, dodge roll and step back, stamina: all built 2026-12-29. Running drains stamina
  **everywhere**, as in Demon's Souls, not only while locked on. Numbers: 100 points; roll 25, step back 15, run 10 per second; full
  again in 2.5 s after a 0.5 s pause; at zero no running or rolling until 20 are back; a roll is 3 m in 0.65 s, safe for its first half.
  The owner has played and liked all three. Attacks and enemies get their own plan.
- The jetty: over dry land the player drops off its sides (walking, running or rolling); over water an invisible wall stays until water
  is planned (decided 2026-12-29). HUD: stamina bar top left with a mark every 10 points, FPS counter (ours, Select) top right.
- Textures come from Poly Haven (CC0). Pulling free-use images from the web is fine with the owner. The GitHub repo is
  public, so use only CC0 or similarly free sources and record where each file came from.
- **Frame rate: a stable 30 FPS or better, everywhere.** This is a hard floor, not an average (decided 2026-12-26).
- The player character is a neutral stand-in for now; the real design comes later (decided 2026-12-26).

## Layout
| Path | What it is |
|---|---|
| `engine/` | The engine: VU1 microcode, renderer, packer, player and camera. Design and contracts: `docs/ENGINE.md` |
| `engine/src/tune.h` | Every number that sets the feel of the game (lock-on, dodge, stamina) |
| `levels/lakehouse/` | The first level: the study as a cabin on the lakeshore (tools, bake, packed `data/level.bin`) |
| `tools/pcsx2/ps2test.sh` | Boots an ELF in a private PCSX2 profile, prints timings, saves screenshots (about 6 s) |
| `interior/`, `lake/` | Frozen references: two self-contained demos, each with its own diverged copy of the renderer (see each README) |
| `reference/character/` | Skeleton, animation, follow camera (not compiled) |
| `tools/emutest/` | Headless PS2 test runner built on the Play! emulator (Linux only as written: EGL, GLEW) |
| `env.sh`, `setup_mac.sh`, `run.sh` | Toolchain paths, one-time Mac setup, boot in PCSX2 |

Within an old demo, `src/main_ps2.c` is the PS2 side (IOP, pad, VRAM, DMA) and `src/render.c` does transform, clipping
and batching on the EE. `src/main_host.c` is a PC renderer, `tools/` is the offline pipeline, and `data/` holds its
output, which is linked into the ELF.

## Build and test
```
source .venv/bin/activate && source env.sh
make -C engine            # build/lakehouse.elf
make -C engine pack       # after a level change: level contract files -> level.bin
./run.sh                  # play it in PCSX2
tools/pcsx2/ps2test.sh engine/build/lakehouse.elf /tmp/out 50 tour shots   # speed and pictures of the standard views
tools/pcsx2/ps2test.sh engine/build/lakehouse.elf /tmp/out2 60 walk        # scripted walk, worst frame
engine/tools/chr/run_tests.sh /tmp/chr                                     # controls, feet, knees, camera, lock-on, dodge, stamina, jetty checks (20 s)
make -C interior          # an old demo: build/interior.elf
make -C interior bake     # regenerate data/ (path tracing; both demos together took under 10 min on 2 cores)
make -C interior host     # PC renderer: ./build/host --cam x y z yaw pitch out.ppm (run from the demo folder)
./run.sh interior         # boot in PCSX2 (build it first)
```
- After `make bake`, run `make` again. Rebaking is deterministic: on the original Linux machine it reproduced `data/`
  byte for byte. Expect small floating-point differences on a Mac.
- **The PC renderer is not proof that the ELF works.** It reads the vertex stream and skips the DMA, GIF tags,
  register setup and pad. It once looked perfect while both ELFs showed a black screen. Always boot the real ELF.
- The Mac setup works (2026-12-26): native arm64 toolchain in `~/ps2dev`, PCSX2 v2.8.2.
- `ps2test.sh` turns off the "instant VU1" speed hack, which the owner's own PCSX2 has on. Timings are repeatable, but
  PCSX2 models neither EE cache misses nor GS fill time, so real hardware is slower. Keep margin.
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
6. **Screen coordinates are 512 x 448** (`SCREEN_W`), stretched to 640 by the display. Anything drawn past x = 512 is lost.
7. A layer drawn over the same triangle must be clipped from the same corner, or it lands at another depth and vanishes (`clip_tri`).
8. FlushCache before DMA: the DMA controller reads main RAM, not the data cache.

## Budgets
Measured in PCSX2 on 2026-12-29 (old demos 2026-12-26) with `ps2test.sh`, EE milliseconds per frame (33.3 = 30 FPS; the goal is 14):
| | Old demo | Engine |
|---|---|---|
| Interior | 16.7 | 2.7 |
| Lake | 83 | 6.0 |
| Lakehouse, worst standard view / worst frame of the walk | - | 10.8 / 13.4 |

The old demos do all geometry work on the EE core. The engine does it on VU1 and streams textures through 53 VRAM slots.

## Roadmap (suggested; confirm changes of direction with the owner)
1. **One engine, one map, a character:** done 2026-12-26 (VU1 renderer, `lakehouse`, neutral stand-in with probe lighting).
2. **Speed margin** for real hardware: fewer textures per view indoors, mips by distance, group culling on VU0.
3. **Souls-like basics:** lock-on, dodge and stamina done 2026-12-29; attack animations with blending, hit detection, one enemy,
   collision with stairs and slopes, sound.
4. **Content pipeline:** Blender export, loading levels from disc.

## Open questions for the owner
- What is the setting, and what does the final player character look like?
