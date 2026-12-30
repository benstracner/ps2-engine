# EE timing test of the player and character. source env.sh first; make, then tools/pcsx2/ps2test.sh build/chr_ee.elf outdir 25
EE_BIN = build/chr_ee.elf
EE_OBJS = build/main.o build/stub_level.o build/game.o build/character.o build/dummy.o build/sword.o
EE_LIBS = -lm
EE_INCS = -I../../../src
EE_OPTFLAGS = -O3 -ffast-math
EE_CFLAGS = -std=gnu11 -Wno-unused-function $(X)
EE_DBGINFOFLAGS =
VPATH = ..:../../../src
all: $(EE_BIN)
build/%.o: %.c $(wildcard ../../../src/*.h) ../stub_level.h
	@mkdir -p build
	$(EE_CC) $(EE_CFLAGS) $(EE_INCS) -c $< -o $@
clean:
	rm -rf build
.PHONY: all clean
include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
