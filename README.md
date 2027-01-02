# PS2 engine (working title)

Graphics engine for a third-person action game on the PlayStation 2, in the spirit of Demon's Souls. Runs in PCSX2.

1. `./setup_mac.sh` once (toolchain, libraries, Python packages)
2. `source .venv/bin/activate && source env.sh`
3. `make -C engine`
4. `./run.sh`

Left stick moves, right stick looks around, hold Circle to run, tap Circle to roll (or to step back when standing still), press the right stick (R3) to lock on to a target, R1 is a quick sword swing (press again for a second and a third), R2 a heavy one, Triangle and Square strike the player himself (a light and a heavy blow, until there is an enemy to do it), Select shows the FPS counter.

The first level, `levels/lakehouse/`, is a study in a cabin on a lakeshore at golden hour.
Design: `docs/ENGINE.md`. Texture sources: `levels/lakehouse/README.md`.

Project notes, rules and roadmap: `CLAUDE.md`.
