CC     = i686-w64-mingw32-gcc
CXX    = i686-w64-mingw32-g++
VERSION := $(shell tr -d "[:space:]" < VERSION)
CFLAGS = -O2 -Wall -Wextra -MMD -MP -Isrc -DSAGA_VERSION=\"$(VERSION)\"
CXXFLAGS = $(CFLAGS) -std=c++17
LDFLAGS = -shared -s -static-libgcc -lpsapi

SRC := $(wildcard src/*.c)
OBJ := $(SRC:src/%.c=build/obj/%.o)
FREEZE_SRC := $(wildcard src/freeze/*.cpp)
FREEZE_OBJ := $(FREEZE_SRC:src/freeze/%.cpp=build/obj/freeze/%.o)

all: build/SagaTweaks.asi

build/SagaTweaks.asi: $(OBJ) $(FREEZE_OBJ)
	$(CXX) $(LDFLAGS) -static -static-libstdc++ -o $@ $^ -lsetupapi -lcfgmgr32 -lole32 -loleaut32 -lwbemuuid -ldxguid

harvest: build/SagaHarvest.asi

build/SagaHarvest.asi: build/obj/harvest_tool.o build/obj/compiler.o build/obj/util.o build/obj/mods.o build/obj/profile.o
	$(CC) $(LDFLAGS) -o $@ $^

build/obj/harvest_tool.o: tools/harvest.c | build/obj
	$(CC) $(CFLAGS) -c -o $@ $<

build/obj/main.o: VERSION

build/obj/%.o: src/%.c | build/obj
	$(CC) $(CFLAGS) -c -o $@ $<

build/obj/freeze/%.o: src/freeze/%.cpp | build/obj
	mkdir -p $(@D)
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

build/test_mods.exe: tools/test_mods.c src/mods.c src/mods.h | build/obj
	$(CC) -O2 -Wall -Wextra -Isrc -static-libgcc -o $@ tools/test_mods.c

test: build/test_mods.exe
	WINEDEBUG=-all wine $<

build/test_input.exe: tools/test_input.c src/input.c src/input.h | build/obj
	$(CC) -O2 -Wall -Wextra -Isrc -static-libgcc -o $@ tools/test_input.c

test-input: build/test_input.exe
	WINEDEBUG=-all wine $<

build/test_compiler.exe: tools/test_compiler.c src/compiler.c src/compiler.h | build/obj
	$(CC) -O2 -Wall -Wextra -Isrc -static-libgcc -o $@ tools/test_compiler.c

SHADERS := $(sort $(wildcard ShaderCache/*.bin))

test-compiler: build/test_compiler.exe build/ShaderCache/shaders.pack
	mkdir -p build/test-cache
	cp build/ShaderCache/shaders.pack build/test-cache/
	WINEDEBUG=-all wine $< $(lastword $(SHADERS)) $(words $(SHADERS))
	rm -f build/test-cache/*
	rmdir build/test-cache

build/test_freeze.exe: tools/test_freeze.cpp src/freeze/freeze.cpp src/freeze.h | build/obj
	$(CXX) -O2 -Wall -Wextra -std=c++17 -Isrc -static -static-libgcc -static-libstdc++ -o $@ tools/test_freeze.cpp src/freeze/freeze.cpp -ldinput8 -lsetupapi -lcfgmgr32 -lole32 -loleaut32 -lwbemuuid -ldxguid

test-freeze: build/test_freeze.exe
	WINEDEBUG=-all wine $<

-include $(OBJ:.o=.d) $(FREEZE_OBJ:.o=.d) build/obj/harvest_tool.d

.PHONY: all dist clean test test-input test-compiler test-freeze harvest
