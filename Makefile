CC     = i686-w64-mingw32-gcc
VERSION := $(shell tr -d "[:space:]" < VERSION)
CFLAGS = -O2 -Wall -Wextra -MMD -MP -Isrc -DSAGA_VERSION=\"$(VERSION)\"
LDFLAGS = -shared -s -static-libgcc
LIBS   = -lpsapi -lsetupapi -lole32 -ldxguid

SRC := $(shell find src -name '*.c')
OBJ := $(SRC:src/%.c=build/obj/%.o)

SUPPORT := $(wildcard src/support/*.c)
HARVEST_SRC := $(SUPPORT) $(wildcard src/shaders/*.c src/mods/*.c) src/probes/profile.c

all: build/SagaTweaks.asi

build/SagaTweaks.asi: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

harvest: build/SagaHarvest.asi

build/SagaHarvest.asi: build/obj/harvest_tool.o $(HARVEST_SRC:src/%.c=build/obj/%.o)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

build/obj/harvest_tool.o: tools/harvest.c VERSION | build/obj
	$(CC) $(CFLAGS) -c -o $@ $<

build/obj/main.o: VERSION

build/obj/%.o: src/%.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c -o $@ $<

build/obj:
	mkdir -p $@

build/SagaLAA.exe: tools/laa.c | build/obj
	$(CC) -O2 -Wall -Wextra -s -static-libgcc -o $@ $<

build/ShaderCache/shaders.pack: tools/pack_shaders.py $(wildcard ShaderCache/*.bin)
	mkdir -p $(@D)
	python3 $< ShaderCache $@

dist: all build/SagaLAA.exe build/ShaderCache/shaders.pack
	rm -rf build/SagaTweaks.7z build/Saucer
	cp -r Saucer build/
	cd build && 7z a -bso0 SagaTweaks.7z SagaTweaks.asi SagaLAA.exe ShaderCache Saucer

clean:
	rm -rf build

TEST_CFLAGS := -O2 -Wall -Wextra -Isrc -static-libgcc
HEADERS := $(shell find src -name '*.h')

# The tests include the files they test; the rest of what those need is listed here.
TEST_MODS_SRC := $(SUPPORT) src/probes/profile.c
TEST_INPUT_SRC := $(SUPPORT) src/settings.c src/settings_file.c src/probes/input_state.c
TEST_COMPILER_SRC := $(SUPPORT)
TEST_PATCH_SRC := $(SUPPORT)
TEST_FREEZE_SRC := $(SUPPORT) src/settings.c src/settings_file.c

build/test_mods.exe: tools/test_mods.c $(TEST_MODS_SRC) $(wildcard src/mods/*.c) $(HEADERS) | build/obj
	$(CC) $(TEST_CFLAGS) -o $@ $< $(TEST_MODS_SRC)

build/test_settings.exe: tools/test_settings.c src/settings.c src/settings_file.c $(SUPPORT) $(HEADERS) | build/obj
	$(CC) $(TEST_CFLAGS) -o $@ $< $(SUPPORT)

build/test_input.exe: tools/test_input.c $(TEST_INPUT_SRC) $(wildcard src/input/*.c) $(HEADERS) | build/obj
	$(CC) $(TEST_CFLAGS) -o $@ $< $(TEST_INPUT_SRC)

build/test_compiler.exe: tools/test_compiler.c $(TEST_COMPILER_SRC) $(wildcard src/shaders/*.c) $(HEADERS) | build/obj
	$(CC) $(TEST_CFLAGS) -o $@ $< $(TEST_COMPILER_SRC)

build/test_patch.exe: tools/test_patch.c $(TEST_PATCH_SRC) $(HEADERS) | build/obj
	$(CC) $(TEST_CFLAGS) -o $@ $< $(TEST_PATCH_SRC)

build/test_freeze.exe: tools/test_freeze.c src/freeze/freeze.c $(TEST_FREEZE_SRC) $(HEADERS) | build/obj
	$(CC) $(TEST_CFLAGS) -o $@ $< $(TEST_FREEZE_SRC) $(LIBS)

build/test_ambient_occlusion.exe: tools/test_ambient_occlusion.c src/display/ambient_occlusion.c $(SUPPORT) $(HEADERS) | build/obj
	$(CC) $(TEST_CFLAGS) -o $@ $< $(SUPPORT) -ld3d9 -ldxguid

build/test_seat_motion.exe: tools/test_seat_motion.c src/features/seat_motion.c $(SUPPORT) $(HEADERS) | build/obj
	$(CC) $(TEST_CFLAGS) -o $@ $< $(SUPPORT)

# Its own code must not be where the game's is.
build/test_yoda.exe: tools/test_yoda.c src/features/cut_content.c src/features/seat_motion.c $(SUPPORT) $(HEADERS) | build/obj
	$(CC) $(TEST_CFLAGS) -Wl,--image-base,0x10000000 -o $@ $< src/features/seat_motion.c $(SUPPORT)

build/test_echo.exe: tools/test_echo.c src/features/echo.c $(SUPPORT) $(HEADERS) | build/obj
	$(CC) $(TEST_CFLAGS) -o $@ $< $(SUPPORT) -ldxguid

test: test-yoda test-echo test-seat-motion test-mods test-settings test-input test-compiler test-patch test-freeze test-ambient-occlusion

test-yoda: build/test_yoda.exe
	WINEDEBUG=-all wine $<

# It looks for Saucer beside its exe.
test-seat-motion: build/test_seat_motion.exe
	mkdir -p build/Saucer
	cp Saucer/*.ani build/Saucer/
	WINEDEBUG=-all wine $<

test-echo: build/test_echo.exe
	WINEDEBUG=-all wine $<

test-mods: build/test_mods.exe
	WINEDEBUG=-all wine $<

test-settings: build/test_settings.exe
	WINEDEBUG=-all wine $<

test-input: build/test_input.exe
	WINEDEBUG=-all wine $<

test-patch: build/test_patch.exe
	WINEDEBUG=-all wine $<

test-freeze: build/test_freeze.exe
	WINEDEBUG=-all wine $<

test-ambient-occlusion: build/test_ambient_occlusion.exe
	WINEDEBUG=-all wine $<

SHADERS := $(sort $(wildcard ShaderCache/*.bin))

test-compiler: build/test_compiler.exe build/ShaderCache/shaders.pack
	mkdir -p build/test-cache
	cp build/ShaderCache/shaders.pack build/test-cache/
	WINEDEBUG=-all wine $< $(lastword $(SHADERS)) $(words $(SHADERS))
	rm -f build/test-cache/*
	rmdir build/test-cache

-include $(OBJ:.o=.d) build/obj/harvest_tool.d

.PHONY: all dist clean harvest test test-yoda test-echo test-seat-motion test-mods test-settings test-input test-compiler test-patch test-freeze test-ambient-occlusion
