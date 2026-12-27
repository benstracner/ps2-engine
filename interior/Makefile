# Interior - PS2 build (needs the PS2DEV toolchain; PS2SDK must be set)
#   make            -> build/interior.elf  (boot in PCSX2 with System > Boot ELF)
#   make bake       -> scene, path-traced lightmaps, composed textures, runtime geometry
#   make host       -> build/host, PC reference renderer:  ./build/host [--cam x y z yaw pitch] out.ppm

EE_BIN  = build/interior.elf
EE_OBJS = build/main_ps2.o build/render.o build/world.o build/room.o build/data.o
EE_LIBS = -lpad -ldraw -lgraph -ldma -lpacket -lpatches -lm
EE_INCS = -Isrc
EE_OPTFLAGS = -O3 -ffast-math
EE_CFLAGS = -std=gnu11 -Wno-unused-function
EE_DBGINFOFLAGS =

all: $(EE_BIN)

build/%.o: src/%.c src/*.h
	@mkdir -p build
	$(EE_CC) $(EE_CFLAGS) $(EE_INCS) -c $< -o $@

build/data.o: src/data.S data/room.bin data/tex.bin data/fx.bin
	@mkdir -p build
	$(EE_CC) -G0 -c $< -o $@ -Wa,-Idata -Wa,-I$(PS2SDK)/iop/irx

# Host compiler flags for the path tracer (OpenMP). Apple clang needs Homebrew's libomp: brew install libomp
ifeq ($(shell uname -s),Darwin)
OMP_DIR := $(shell brew --prefix libomp 2>/dev/null)
BAKE_FLAGS = -O3 -mcpu=native -Xpreprocessor -fopenmp -I$(OMP_DIR)/include -L$(OMP_DIR)/lib -lomp
else
BAKE_FLAGS = -O3 -march=native -fopenmp
endif

build/bake: tools/bake.c
	@mkdir -p build
	cc -o $@ $< $(BAKE_FLAGS) -lm

bake: build/bake
	python3 tools/build_scene.py
	./build/bake build/scene.bin build/light.bin 2
	python3 tools/compose.py build/light.bin
	python3 tools/export.py

host: src/main_host.c src/render.c src/world.c src/room.c src/*.h
	@mkdir -p build
	cc -O2 -Wall -Wno-misleading-indentation -Isrc -o build/host src/main_host.c src/render.c src/world.c src/room.c -lm

clean:
	rm -rf build/*.o build/*.elf build/host

.PHONY: all bake host clean

ifdef PS2SDK
include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
endif
