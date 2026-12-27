# Lakehouse level: everything the engine's packer needs, built offline (docs/ENGINE.md, "Level contract").
#   make bake            -> build/scene.npz + build/level.json at final quality
#   make bake QUALITY=1  -> the same with a quick, noisy light bake
#   make shots           -> pictures of the standard views (build/shots), no engine needed
# Needs: source .venv/bin/activate (numpy, scipy, Pillow), clang, on a Mac Homebrew's libomp.
QUALITY ?= 2
THREADS ?= 5
ifeq ($(shell uname -s),Darwin)
OMP_DIR := $(shell brew --prefix libomp 2>/dev/null)
CFLAGS_ = -O3 -ffast-math -mcpu=native -Xpreprocessor -fopenmp -I$(OMP_DIR)/include
LIBS_ = -L$(OMP_DIR)/lib -lomp -lm
else
CFLAGS_ = -O3 -ffast-math -march=native -fopenmp
LIBS_ = -lm
endif
PY = python3

all: bake

build/bake: tools/bake.c
	@mkdir -p build
	cc -o $@ $< $(CFLAGS_) $(LIBS_)

build/preview: tools/preview.c
	@mkdir -p build
	cc -o $@ $< $(CFLAGS_) $(LIBS_)

bake: build/bake build/preview
	$(PY) tools/gen_textures.py
	$(PY) tools/build_scene.py
	OMP_NUM_THREADS=$(THREADS) ./build/bake build/bake_in.bin build/bake_out.bin $(QUALITY)
	$(PY) tools/compose.py

shots: build/preview
	$(PY) tools/preview.py build/shots --post

clean:
	rm -rf build

.PHONY: all bake shots clean
