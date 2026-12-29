# The engine. Needs the PS2DEV toolchain (source ../env.sh) and the Python venv for packing.
#   make [LEVEL=lakehouse]   -> build/<level>.elf      make host -> build/host, the PC renderer
#   make pack                -> levels/<level>/build (level tools) -> level.bin
#   make LEVEL=lake|interior -> the old demos through the engine (import_old.py), for comparison
#   make vu                  -> regenerate vu1/geom.vsm from vu1/gen.py (about 45 s)
LEVEL ?= lakehouse
PY    ?= python3
ifneq ($(filter $(LEVEL),lake interior),)
SRC = build/$(LEVEL)_src
BIN = build/$(LEVEL).bin
else
SRC = ../levels/$(LEVEL)/build
BIN = ../levels/$(LEVEL)/data/level.bin
endif
GAME   = $(if $(NOGAME),,$(if $(wildcard src/game.c),game character dummy))
DEFS   = $(if $(GAME),-DHAVE_GAME)
MODS   = gfx level render fx post app $(GAME)
O      = build/$(if $(NOGAME),nogame,obj)

EE_BIN  = build/$(LEVEL).elf
EE_OBJS = $(addprefix $(O)/,$(addsuffix .o,$(MODS) main_ps2)) build/geom.o build/data_$(LEVEL).o
EE_LIBS = -lpad -lgraph -ldma -ldebug -lpatches -lm
EE_INCS = -Isrc
EE_OPTFLAGS = -O3 -ffast-math
EE_CFLAGS = -std=gnu11 -fno-strict-aliasing -Wno-misleading-indentation -Wno-unused-function $(DEFS)
EE_DBGINFOFLAGS =

all: $(EE_BIN)

$(O)/%.o: src/%.c src/*.h
	@mkdir -p $(O)
	$(EE_CC) $(EE_CFLAGS) $(EE_INCS) -c $< -o $@

build/geom.o: vu1/geom.vsm
	@mkdir -p build
	dvp-as $< -o $@

build/data_$(LEVEL).o: src/data.S $(BIN)
	@mkdir -p build/$(LEVEL)_data && cp $(BIN) build/$(LEVEL)_data/level.bin
	$(EE_CC) -G0 -c $< -o $@ -Wa,-Ibuild/$(LEVEL)_data -Wa,-I$(PS2SDK)/iop/irx

build/lake_src/level.json build/interior_src/level.json: build/%_src/level.json: tools/import_old.py
	$(PY) tools/import_old.py $* build/$*_src

ifneq ($(filter $(LEVEL),lake interior),)
$(BIN): $(SRC)/level.json tools/pack.py
	$(PY) tools/pack.py $(SRC) $@
endif

pack:
	$(PY) tools/pack.py $(SRC) $(BIN)

vu:
	$(PY) vu1/gen.py

host: build/host
build/host: src/main_host.c $(addprefix src/,$(addsuffix .c,$(MODS))) src/*.h
	@mkdir -p build
	cc -std=gnu11 -O2 -Wall -Wno-misleading-indentation -fno-strict-aliasing $(DEFS) -Isrc -o $@ src/main_host.c $(addprefix src/,$(addsuffix .c,$(MODS))) -lm

clean:
	rm -rf build

.PHONY: all pack vu host clean

ifdef PS2SDK
include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
endif
