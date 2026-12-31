# Development

## Build

Needs `i686-w64-mingw32-gcc`.

```
make         # build/SagaTweaks.asi
make test    # Wine: loose files, settings, input, shader cache, patching, device caches, ambient occlusion (use -j)
make harvest # build/SagaHarvest.asi: explicit offline cache generator
make dist    # build/SagaTweaks.7z
```

## Source layout

`src/main.c` lists the features. Each one is a `Feature` with a table of its patches; some also have a `<Name>Frame()`. Settings are read in `src/settings.c`; a new one also
needs a line in `src/settings_file.c`, which writes it to the ini.

| Directory | Topic |
|---|---|
| `support/` | log, patching, timers, asm stub helpers |
| `game/` | the game's functions, variables and structs, with offsets checked at build time |
| `framerate/` | FPS limit and frame-rate independence |
| `display/` | window mode, render scale, aspect ratio, HUD, ambient occlusion |
| `input/`, `prompts/`, `menus/` | device switching and joining, button glyphs, menu pages |
| `areas/` | area pool, preloading, grass and emitter tables |
| `features/` | logo and cutscene skip, saved extras, small game bugs |
| `shaders/`, `mods/`, `freeze/` | shader cache, loose files, controller lists |
| `probes/` | debug logging and the profiler |

Every directory has one header with its name, such as `framerate/framerate.h`.

Logic calls named functions; addresses and casts stay in `game/` or at the top of the file that patches them.
Why a patch exists is in [PATCHES.md](PATCHES.md).

## Log and hook detection

`Log("text %d\n", value)` works like `printf`: the line break is part of the format, and every line is flushed.

A patch is one line in its feature's table (`src/support/patch.h`): where, what the game has there, what goes in its place.

```c
static const PatchEntry k_dead_zone_bar_patches[] = {
    { SITE(ADDR_DRAW_BAR_CALL), CALLS(ADDR_DRAW_BAR), CALL_TO(DrawFittedBar) },
    { SITE(ADDR_DRAW_LINES), HOLDS(0xD9, 0xEE, 0xD9, 0x5C, 0x24, 0x1C), JUMP_OVER(DrawBarLinesStub, DRAW_LINES_HEAD) },
};
```

Shared code checks every site, writes the patches and logs the outcome. A feature or entry whose `.setting` is 0 is neither
checked nor written. `.prepare` runs before the patches and can call them off, `.finish` runs after them. The grass and emitter
tables move while the game runs, to addresses worked out then, so they use a `PatchGroup` directly.

If a site does not hold the game's bytes at start, the log names the site and, if it jumps into another DLL, that DLL; then
nothing is patched. When the first level runs, `CheckPatches()` compares every site again and names the ones that something else has replaced. It only logs.

## Releasing

The version lives in `VERSION` and is embedded in the build (the log starts with `SagaTweaks <version>`).
To release: add a `## <version>` section to `CHANGELOG.md`, bump `VERSION`, push to `main`. The
`release` workflow builds `SagaTweaks.7z` and publishes it with that changelog section as the notes
(a manual run is a dry run unless its `publish` input is true). If the `NEXUSMODS_API_KEY` secret and the `NEXUSMODS_MOD_ID` / `NEXUSMODS_FILE_ID` variables are
set, the same archive is also uploaded to Nexus Mods.

## Debug keys

Debug-only keys, all off by default: `LogFPS` (frame rate in the log), `Profile` (per-second lock, texture, shader and Present timings plus per-area MAIN/worker load and activation durations), `LogInput` (log every change of the input / player state), `LiveIni` (rereads `LogicHz`, `MaxFPS` and the fix switches once a second and logs the changes), `ProbeSweep` (logs the hero's collision sweeps), `ProbeHero` (one log line per logic update of player 1 near the log of Speeder Showdown: position, velocity, flags, input; read with `tools/audit/trace_jumps.py`), `ProbeButtons` (a log line whenever a floor button changes: triggered flag, animation state, hold timer), `ProbeLever` (a line per frame with the crank angle while a crank, the "Spinner" class, is held), `ProbeHatch` (a line per frame while crawling through a hatch or tunnel: path point, floor query height and result), `ProbeAnim` (per second: how often each animation list is stepped and the sum of the step), `ProbeConsts`, `ProbeDraw` (three reports in the log, 3 s each, starting 8 s after the first frame and 20 s apart: every vertex / pixel shader constant write per frame, which components change from frame to frame and by how much, with the shader hashes and primitive count of the draw it belongs to; `ProbeDrawX`, `ProbeDrawZ`, `ProbeDrawR` in centimetres keep only draws whose world matrix lies within R of (X, Z); run it at two frame rates), `DumpTextures`. They exist for reverse engineering; see [REVERSING.md](REVERSING.md) and, for object classes and per-frame rolls, [CLASSES.md](CLASSES.md).

| Key | Default | Meaning |
|---|---|---|
| `ProbeCamera` | 0 | Debug: log the main camera and the projection built from it every 20 frames. |
| `ProbeEffects` | 0 | Debug: log the flying sprite effects (picked-up studs) every frame. |
| `ForceAspect` | 0 | Debug: lay out for this width / height (e.g. 2.37) on any screen; the picture looks stretched on a screen of another shape. |
