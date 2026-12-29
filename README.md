# PS2 engine (working title)

Graphics engine for a third-person action game on the PlayStation 2, in the spirit of Demon's Souls. Runs in PCSX2.

1. `./setup_mac.sh` once (toolchain, libraries, Python packages)
2. `source .venv/bin/activate && source env.sh`
3. `make -C engine`
4. `./run.sh`

Left stick moves, right stick looks around, hold Circle to run, tap Circle to roll (or to step back when standing still), press the right stick (R3) to lock on to a target, Select shows the FPS counter.

The first level, `levels/lakehouse/`, joins the two original demos: the study from `interior/` is a cabin on the shore of
`lake/`. The demos still build on their own (`make -C lake && ./run.sh lake`) and serve as references.
Design: `docs/ENGINE.md`. Texture sources: `levels/lakehouse/README.md`.

`prebuilt/` has working ELFs of the two demos. Project notes, rules and roadmap: `CLAUDE.md`.
