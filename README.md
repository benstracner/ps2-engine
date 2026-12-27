# PS2 engine (working title)

Graphics engine for a third-person action game on the PlayStation 2, in the spirit of Demon's Souls. Runs in PCSX2.

1. `./setup_mac.sh` once (toolchain, libraries, Python packages)
2. `source .venv/bin/activate && source env.sh`
3. `make -C interior` or `make -C lake`
4. `./run.sh interior` or `./run.sh lake`

`prebuilt/` has working ELFs if you just want to run them. Project notes, rules and roadmap: `CLAUDE.md`.
