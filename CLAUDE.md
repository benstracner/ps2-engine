# PS2 engine: notes for Claude

## Goal
A graphics engine for a **third-person action game like Demon's Souls** on the PS2. It is the owner's personal pet
project, not for distribution. The look should be as photorealistic as the hardware allows, using modern techniques
that were not used on the PS2 in its day.

Owner's setup: MacBook Air M1 with PCSX2. No real PS2 yet (may get one), so stay within real hardware limits.

## Decisions already made
- Two early demos, `interior` and `lake`, set the visual direction: the owner likes both. They are merged into one level,
  `levels/lakehouse`, at golden hour. Their own code, the old character code and the Linux test runner were removed on 2026-12-29;
  they are in the git history up to commit a2fcb4e. The still earlier alpine town is dropped. Do not revive it.
- No cel shading. No time of day: sunlight is static and baked.
- Pushing the right stick right must turn the view right. In this code that is `yaw -= in->rx` (it was reversed once).
- Left stick moves, right stick looks, Circle held is run, R3 locks on (a flick of the right stick switches target), Select toggles
  the FPS counter. R1 quick swing, R2 heavy swing. Circle tapped (let go within 0.2 s) rolls the way the stick points, or steps back when standing still. L1, L2 stay free for block and parry.
- **Combat plan, part 1** (approved 2026-12-29): lock-on, dodge roll and step back, stamina: all built 2026-12-29. Running drains stamina
  **everywhere**, as in Demon's Souls, not only while locked on. Numbers: 100 points; roll 25, step back 15, run 10 per second; full
  again in 2.5 s after a 0.5 s pause; at zero no running or rolling until 20 are back; a roll is 3 m in 0.65 s, safe for its first half.
  The owner has played and liked all three. The bar shows no "just spent" segment (the owner had it removed).
- **Combat plan, part 2** (approved 2026-12-29), in this order: (1) sword and swings, (2) hits on the dummies (rock, sparks, short freeze),
  **stop for the owner to play** (1 and 2 built 2026-12-29; the owner likes them. On 2027-01-01 the owner asked for a shorter longsword after a photo: black leather and wire grip, wheel pommel, long flared guard, three grooves; carried pointing ahead, about 90 degrees to the body with a slight rise: not sagging, not upright), (3) health, flinching, death, fade and restart on the jetty (built 2027-01-01, not yet played by the owner; **Triangle and Square are stand-ins**
  for the enemy's two blows, `app_test_blow`: remove them in step 5), (4) room for a second character in the
  character code, cheaper at a distance, (5) one enemy swordsman, **stop again**. R1 quick swing (chains to three), R2 heavy overhead; L1 and L2
  stay free for block and parry. A swing cannot be cancelled; a roll pressed near its end follows. Start values: quick 20 stamina, 25 damage,
  0.8 s; heavy 35, 60, 1.3 s; enemy slash 25, 0.9 s; enemy overhead 45, 1.6 s; 100 health each. Enemy: near the dummies, sees 10 m, circles, two
  attacks with an opening after each, goes home at 20 m, stays outdoors, looks like the player in other colours. Red health bar above the
  stamina bar. Hits test the area the blade sweeps between frames. Not in it: blocking, sound (suggested next), healing, path finding.
- The jetty: over dry land the player drops off its sides (walking, running or rolling); over water an invisible wall stays until water
  is planned (decided 2026-12-29). HUD top left: red health bar, below it the stamina bar with a mark every 10 points; both hidden while full; FPS counter (ours, Select) top right.
- Textures come from Poly Haven (CC0). Pulling free-use images from the web is fine with the owner. The GitHub repo is
  public, so use only CC0 or similarly free sources and record where each file came from.
- **Frame rate: a stable 30 FPS or better, everywhere.** This is a hard floor, not an average (decided 2026-12-26).
- The player character is a neutral stand-in for now; the real design comes later (decided 2026-12-26).

## Layout
| Path | What it is |
|---|---|
| `engine/` | The engine: VU1 microcode, renderer, packer, player and camera. Design and contracts: `docs/ENGINE.md` |
| `engine/src/tune.h` | Every number that sets the feel of the game (lock-on, dodge, stamina, swings, health, flinching, death). After changing a swing's or a flinch's step, m0, m1 or next: `engine/tools/chr/build_chr.py clips` |
| `levels/lakehouse/` | The first level: the study as a cabin on the lakeshore (tools, bake, packed `data/level.bin`) |
| `tools/pcsx2/ps2test.sh` | Boots an ELF in a private PCSX2 profile, prints timings, saves screenshots (about 6 s) |
| `env.sh`, `setup_mac.sh`, `run.sh` | Toolchain paths, one-time Mac setup, boot in PCSX2 |

## Build and test
```
source .venv/bin/activate && source env.sh
make -C engine            # build/lakehouse.elf
make -C engine pack       # after a level change: level contract files -> level.bin
./run.sh                  # play it in PCSX2
tools/pcsx2/ps2test.sh engine/build/lakehouse.elf /tmp/out 50 tour shots   # speed and pictures of the standard views
tools/pcsx2/ps2test.sh engine/build/lakehouse.elf /tmp/out2 60 walk        # scripted walk, worst frame
engine/tools/chr/run_tests.sh /tmp/chr                                     # controls, feet, knees, camera, lock-on, dodge, stamina, jetty, swing, health checks (15 s)
```
- After `make -C levels/lakehouse bake`, run `make -C engine pack` and `make -C engine`. Rebaking is deterministic on one machine.
- **The PC renderer is not proof that the ELF works.** It reads the vertex stream and skips the DMA, GIF tags,
  register setup and pad. It once looked perfect while both ELFs showed a black screen. Always boot the real ELF.
- The Mac setup works (2026-12-26): native arm64 toolchain in `~/ps2dev`, PCSX2 v2.8.2.
- `ps2test.sh` turns off the "instant VU1" speed hack, which the owner's own PCSX2 has on. Timings are repeatable, but
  PCSX2 models neither EE cache misses nor GS fill time, so real hardware is slower. Keep margin.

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
Measured in PCSX2 on 2027-01-01 (the two old demos 2026-12-26) with `ps2test.sh`, EE milliseconds per frame (33.3 = 30 FPS; the goal is 14):
| | Old demo | Engine |
|---|---|---|
| Interior | 16.7 | 2.7 |
| Lake | 83 | 6.0 |
| Lakehouse, worst standard view / worst frame of the walk and fight | - | 11.5 / 14.0 |

The old demos did all geometry work on the EE core. The engine does it on VU1 and streams textures through 53 VRAM slots.

## Roadmap (suggested; confirm changes of direction with the owner)
1. **One engine, one map, a character:** done 2026-12-26 (VU1 renderer, `lakehouse`, neutral stand-in with probe lighting).
2. **Speed margin** for real hardware: fewer textures per view indoors, mips by distance, group culling on VU0.
3. **Souls-like basics:** lock-on, dodge and stamina done 2026-12-29; attack animations with blending, hit detection, one enemy,
   collision with stairs and slopes, sound.
4. **Content pipeline:** Blender export, loading levels from disc.

## Open questions for the owner
- What is the setting, and what does the final player character look like?
