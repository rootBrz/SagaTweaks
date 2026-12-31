CC     = i686-w64-mingw32-gcc
CXX    = i686-w64-mingw32-g++
VERSION := $(shell tr -d "[:space:]" < VERSION)
CFLAGS = -O2 -Wall -Wextra -MMD -MP -Isrc -DSAGA_VERSION=\"$(VERSION)\"
CXXFLAGS = $(CFLAGS) -std=c++17
LDFLAGS = -shared -s -static-libgcc -lpsapi

SRC := $(shell find src -name '*.c')
OBJ := $(SRC:src/%.c=build/obj/%.o)
CXX_SRC := $(shell find src -name '*.cpp')
CXX_OBJ := $(CXX_SRC:src/%.cpp=build/obj/%.o)
FREEZE_LIBS := -lsetupapi -lcfgmgr32 -lole32 -loleaut32 -lwbemuuid -ldxguid

SUPPORT := $(wildcard src/support/*.c)
HARVEST_SRC := $(SUPPORT) $(wildcard src/shaders/*.c src/mods/*.c) src/probes/profile.c

all: build/SagaTweaks.asi

build/SagaTweaks.asi: $(OBJ) $(CXX_OBJ)
	$(CXX) $(LDFLAGS) -static -static-libstdc++ -o $@ $^ $(FREEZE_LIBS)

harvest: build/SagaHarvest.asi

build/SagaHarvest.asi: build/obj/harvest_tool.o $(HARVEST_SRC:src/%.c=build/obj/%.o)
	$(CC) $(LDFLAGS) -o $@ $^

build/obj/harvest_tool.o: tools/harvest.c VERSION | build/obj
	$(CC) $(CFLAGS) -c -o $@ $<

build/obj/main.o: VERSION

build/obj/%.o: src/%.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c -o $@ $<

build/obj/%.o: src/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

build/obj:
	mkdir -p $@

build/SagaLAA.exe: tools/laa.c | build/obj
	$(CC) -O2 -Wall -Wextra -s -static-libgcc -o $@ $<

build/ShaderCache/shaders.pack: tools/pack_shaders.py $(wildcard ShaderCache/*.bin)
	mkdir -p $(@D)
	python3 $< ShaderCache $@

dist: all build/SagaLAA.exe build/ShaderCache/shaders.pack
	rm -f build/SagaTweaks.7z
	cd build && 7z a -bso0 SagaTweaks.7z SagaTweaks.asi SagaLAA.exe ShaderCache ../LICENSE ../LICENSE-freeze-fix ../README.md ../CHANGELOG.md

clean:
	rm -rf build

TEST_CFLAGS := -O2 -Wall -Wextra -Isrc -static-libgcc
HEADERS := $(shell find src -name '*.h')

# The tests include the files they test; the rest of what those need is listed here.
TEST_MODS_SRC := $(SUPPORT) src/probes/profile.c
TEST_INPUT_SRC := $(SUPPORT) src/settings.c src/settings_file.c src/probes/input_state.c
TEST_COMPILER_SRC := $(SUPPORT)
TEST_PATCH_SRC := $(SUPPORT)
TEST_FREEZE_OBJ := $(filter build/obj/freeze/%,$(CXX_OBJ)) build/obj/settings.o build/obj/settings_file.o build/obj/support/log.o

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

build/test_freeze.exe: tools/test_freeze.cpp $(TEST_FREEZE_OBJ)
	$(CXX) -O2 -Wall -Wextra -std=c++17 -Isrc -static -static-libgcc -static-libstdc++ -o $@ $^ -ldinput8 $(FREEZE_LIBS)

build/test_ambient_occlusion.exe: tools/test_ambient_occlusion.c src/display/ambient_occlusion.c $(SUPPORT) $(HEADERS) | build/obj
	$(CC) $(TEST_CFLAGS) -o $@ $< $(SUPPORT) -ld3d9 -ldxguid

test: test-mods test-settings test-input test-compiler test-patch test-freeze test-ambient-occlusion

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

-include $(OBJ:.o=.d) $(CXX_OBJ:.o=.d) build/obj/harvest_tool.d

.PHONY: all dist clean harvest test test-mods test-settings test-input test-compiler test-patch test-freeze test-ambient-occlusion
