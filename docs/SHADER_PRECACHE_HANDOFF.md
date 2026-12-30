# Shader pre-cache handoff

## Current state

The mod has a working **persistent D3D9 bytecode cache** populated from every GHG/GSC material in the seven game archives.

- Cache entries: **8,564** total.
  - **5,316** `vertexProgram` / `vs_3_0`
  - **3,248** `fragmentProgram` / `ps_3_0`
- Cache payload: **238,334,276 bytes** (about **227 MiB**) uncompressed.
- `make dist` includes the cache; the complete release archive is **2,037,424 bytes** (about **2.1 MB**) compressed.
- Normal startup preloads the cache into memory. No runtime harvesting, restart loops, or extra black-screen delay remains.
- New shader variants compile on demand and are added to the cache.
- Save-load portrait shader compilation is cached; the separate portrait timing patch was reverted after an FPS-behavior regression report, so visual behavior needs retesting.
- The dynamic area pool with validated transition-record IDs is enabled by default and passed the user's initial runtime test. Memory limits, other chapters, and long-session stability remain open.
- The full manifest harvest completed: **1,477 scenes, 49,155 materials, 294,930 successful builds, zero failed scenes or builds**.

`HarvestShaders` and `HarvestStart` were removed from the runtime configuration. The runtime harvester was deleted because it was slow and inconvenient. Do not restore the restart-per-material workaround.

## Verified implementation

Relevant files:

- `src/shaders/`: persistent cache and compiler hook.
- `src/framerate/clock.c`: portrait slide-in delta is capped at 60 Hz.
- `src/settings.c`: `FastShaderCompile=1`, `ShaderCache=1`, `Profile=0` on the Deck.
- `Makefile`: release archive includes `ShaderCache`.

Cache behavior:

- Uses the game's original `D3DX9_35` compiler and constant-table format.
- Cache hits recreate an `ID3DXBuffer` and call `D3DXGetShaderConstantTable`.
- Key input: source bytes, entry point, shader profile, and compile flags.
- Filename hash: 64-bit FNV-style hash. Every hit also validates complete source, entry point, profile, and flags, so a hash collision cannot silently select the wrong shader.
- Disk writes use a temporary file followed by `MoveFileExA(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`.
- Cache format starts with `SAGASH01`, followed by source length, function length, profile length, flags, and bytecode length. The payload stores source, function, profile, and bytecode.
- Releases ship `ShaderCache/shaders.pack` (`tools/pack_shaders.py`, built by `make dist` from the `.bin` files in the repo): hashes and bytecode, no source. Startup reads it after the frame hook is installed, then the `.bin` files that are not in it; later hits do not read disk. New shaders are still saved as `.bin`. Harvest with a cache folder without the pack, or its shaders are not written as `.bin`.

Measured results:

- Original worst shader-build stall: **487 ms**.
- After clearing `D3DXSHADER_AVOID_FLOW_CONTROL`: **75 ms** worst measured stall.
- Second cached startup produced **112 hits and zero new stores**.
- A fresh normal startup after the full harvest preloaded all **8,564 entries** and reached the main menu with cache hits and **zero new stores**. Preloading also revalidated every entry's filename hash and complete payload.
- Portrait stutter was caused by first-use shaders near the end of the portrait slide. Preloading fixed it. A separate hidden-frame workaround caused a longer black screen and was removed.

Rejected compiler alternatives:

- `D3DX9_37`: much faster but breaks rendering, including when constants are rebuilt through `D3DX9_35`.
- `D3DCompiler_43`: compiled successfully and was fast (57 builds, **35.5 ms total**, **1.0 ms worst**) with `D3DX9_35` buffers and constant tables, but caused severe rendering corruption. Rejected after a cold runtime test.
- `D3DCompiler_47`: crashes on these generated shaders.
- `D3DX9_36`: on a 260-entry screen, output matched `D3DX9_35` byte-for-byte, but mean compile time changed only **10.355 → 10.264 ms**. No benefit.
- `D3DX9_38` through `43`: roughly **91% faster** on that screen, but all 260 output blobs differed from `D3DX9_35`; rendering compatibility is unverified.
- `D3DXSHADER_SKIPVALIDATION`: all **8,564** cached inputs compiled successfully with identical bytecode. Total time changed **92.211 → 92.290 seconds**, effectively no improvement. Device-side validation was not included.
- `D3DXSHADER_SKIPOPTIMIZATION` and `D3DXSHADER_PREFER_FLOW_CONTROL`: no useful speed improvement.

D3D9 bytecode is portable across GPUs with matching shader-model support. Driver/DXVK native pipelines are still generated locally and are not part of this cache.

## Area transition investigation and fix

The completed bytecode cache does not fix the tunnel stall by itself. A profiled run caught one `sub_601E20` scene texture load taking **982 ms**, with **113 texture API calls** in the same one-second report. The loader calls `Sleep(10)` after each texture at `0x6020D7`; the scene therefore spends roughly a second in deliberate per-texture delays. D3D shader creation and compilation showed no corresponding spike.

The first removal attempt NOPed only the six-byte call at `0x6020D7` but left its `push 0x0A` at `0x6020D5`. Because `Sleep` is stdcall and normally pops that argument, the incomplete patch leaked four stack bytes per texture and explains the subsequent crash. The corrected patch removes all eight bytes (`push` plus call), preserving stack balance. A separate `Sleep(1)` test preserved the call but did not improve the stutter; the complete, stack-balanced removal is now active for gameplay verification.

The `WaitForStreaming` experiment was removed. It held gameplay in `RunLogicFrame` and skipped `sub_4927F0` while streaming; `sub_4927F0` is the renderer, so skipping it directly produced the reported black screen. Neither suppression addresses the texture-loop delay. The separate portrait delta-cap patch was also reverted to restore the original FPS behavior.

`Profile=1` now initializes safely and logs per-second lock, texture, shader and Present timings if another stall remains. It logs each `area load begin/end` with area ID, thread ID, elapsed milliseconds, and `MAIN` versus `worker`. It also logs `area activate begin/end` for the main-thread `sub_5601A0` setup. Hooks patch the main call at `0x4930D1`, the queued worker pointer at `0x560A1B`, and activation call at `0x4930F0`, then call the original addresses directly. An earlier trampoline over `sub_560630` was invalid because its first instruction is a relative call; that profiler bug caused a startup crash and was removed.

Live measurements showed worker loads of **185–218 ms**, activation of only **0–1 ms**, no main-thread loads, and no shader misses. Area 221 was already preloaded while standing in area 222. NOPing the `dword_951388` gameplay-update skip at `0x493453` did not improve the symptom and was reverted. Whole-frame profiling found no frame over 30 ms and area cleanup of at most 15 ms, so the visible pause is not a single blocked main frame. Enhanced Graphics was observed at mode `2`; a standard-graphics A/B uses mode `1` for subsequent area loads.

`src/areas/pool.c` and `src/areas/preload.c` contains a dynamic pool controlled by `PreloadAllAreas` (default **1**); 0 installs no hooks and preserves original two-buffer behavior as a rollback. Initial activation reads the current area's validated transition-record pointer/count (`+0x4698/+0x469C`), deduplicates only the IDs present in those records, and skips the titles level. It does not probe a guessed global table range. Buffer headers are page-aligned 20,908-byte allocations. `PreloadMemoryMB` limits additional committed memory (default **512**, clamped 64–2048 MiB); if process-memory reporting fails, at most eight areas are preloaded. Buffer selection reuses matching loaded IDs, uses empty buffers, then evicts the least-recently-used inactive area. Reset frees the pool and cleanup releases its resources. The user confirmed the dynamic build works in an initial runtime test; chapter reset, other levels, device resets, and extended sessions still require verification.

The compiler hook also logs every eligible runtime cache miss before compilation, including its filename hash, entry point, profile, compile flags, and source length. A second line records the compiler HRESULT and elapsed milliseconds. No scene/material name is available at this hook; the hash identifies the resulting cache file.

Measurement priority is a normal playthrough with zero runtime misses. `D3DXSHADER_SKIPVALIDATION` was measured as above and is not useful. Async D3DX compilation is premature until runtime misses show it is needed; D3D object creation must remain on the rendering thread.

## Remaining optimization options

1. **Runtime cache coverage.** Play normally and collect `shader cache miss` lines. This identifies work that still reaches D3DX rather than assuming any remains.
2. **DXVK native pipelines.** Stock DXVK's `dxvk.enableGraphicsPipelineLibrary = Auto` already compiles optimized pipelines in the background when supported. `DXVK_ASYNC` is not a stock-DXVK fix. Native pipeline coverage is machine-specific and cannot be shipped as portable D3D9 bytecode.
3. **WineD3D A/B.** `PROTON_USE_WINED3D=1 %command%` selects a different translation path and may avoid Vulkan pipeline stalls, with performance/compatibility risk.
4. **Enhanced Graphics off.** Lowest-risk symptom-matched fallback, at the cost of the enhanced renderer.
5. **Texture scheduling.** The worker-only `Sleep(10)` is removed using an eight-byte patch covering both its argument push and stdcall call. The earlier crash came from removing only the call and corrupting stack balance.
6. **Async D3DX compilation.** Useful only for actual misses; it cannot hide D3D object creation or DXVK pipeline work and is pointless for cache hits.
7. **Repair replacement-compiler compatibility.** This remains a valid research direction despite the failed drop-in tests. The runtime `43` test changed both vertex and pixel shaders together. Next isolate them independently: `D3DX9_35` vertex + `43` pixel, then the reverse. Compare reflected constants, semantics, register assignments, sampler bindings, and default values against `35`; exact bytecode equality is not required for correctness. If only one shader stage corrupts, a hybrid may work. This is high-effort and does not accelerate existing cache hits, but it could reduce cold-miss stalls.

## Important binary addresses

All addresses are for the unpacked 32-bit executable with image base `0x400000`.

### Compiler and builder

- `0x743DA0`: builds vertex/pixel shaders and calls `D3DXCompileShader`.
- `0x7422A0`: thin setup wrapper used by the builder.
- `0x745410`: **normalizes material flags before building**. This was the key missing step in the initial harvester.
- `0x745760`: main HLSL build function used by the harvest test.
- `0x748D00`: generates vertex and fragment HLSL source.
- `0x749570`: converts material configuration into shader macros.
- `0x744B70`: generates the shader key from the filter block.
- `0x744010`: releases D3D shader objects.
- `0x7422D0`: base cleanup thunk; does not free the object allocation.
- `0x743930`: base destructor that only writes `-1` to the first field.
- `0x297CC6C`: global `ShaderManagerHLSL` pointer.
- Manager + `0x7918C`: HLSL builder pointer used as `ECX` for `sub_748D00`.

`sub_745760` uses a filter array with these fields:

```c
filter[0] = material_descriptor; // mtl + 0xB4
filter[1] = object;              // NULL is accepted for the test path
filter[2] = 0;
filter[3] = shadow;
filter[4] = normal_output;
filter[5] = motion_output;
filter[6] = depth_output;
filter[7] = render_target_count;
```

The six configurations currently used are:

```c
{ shadow=0, normal=0, motion=0, depth=0, targets=1 }
{ shadow=0, normal=0, motion=0, depth=1, targets=3 }
{ shadow=0, normal=0, motion=0, depth=1, targets=2 }
{ shadow=0, normal=1, motion=0, depth=1, targets=3 }
{ shadow=0, normal=0, motion=1, depth=1, targets=3 }
{ shadow=1, normal=0, motion=0, depth=1, targets=1 }
```

Call the builder with:

```c
char result = build(manager, filter, (char)config.shadow, shader_object, 0);
if (result)
    shader_free(shader_object);
memset(shader_object, 0, 1240);
```

Call normalization first:

```c
uint8_t state[68] = { 0 };
normalize(manager, filter[0], state);
```

### Scene loading

- `0x5EF7F0`: normal scene loader.
- `0x5EF1D0`: parser with a custom `ECX` input pointer.
- `0x5EF880`: scene destructor.
- Scene + `12`: material pointer array.
- Scene + `16`: material count.
- Material + `0xB4`: shader descriptor consumed by the generator.

The descriptor contains many flags and byte fields. Calling `sub_745410` is required to mask unsupported combinations before source generation.

## Normalization evidence

The initial harvester skipped `sub_745410`. It crashed after many materials and was incorrectly worked around with process restarts.

After adding normalization:

- `DOOKU_INTRO_PC.GSC` completed **152 materials × 6 configurations** in one run.
- No restart-per-material or restart-per-scene batching was needed.
- The full scene destructor also completed in that test.

This is the correct direction. Do not bring back chunked restart batches.

`DROIDTRIFIGHTER_PC.GSC` subsequently completed all **27 materials × 6 configurations** with no failed builds. Its separate crash was inside `sub_5EF880` scene destruction, not normalization or shader generation. `VULTUREDROID_PC.GSC` and the bonus gunship scenes were also included in the clean full harvest.

## Assets and manifests

The game has:

- `GAME.DAT`
- `EPISODE_I.DAT` through `EPISODE_VI.DAT`

A QuickBMS manifest was generated for all seven archives. It contains **1,477 GHG/GSC assets**.

QuickBMS tooling used:

- Local: `/tmp/quickbms/quickbms`
- Script: `/tmp/ttgames.bms`
- Deck: `/tmp/quickbms` and `/tmp/ttgames.bms`

Example listing command:

```sh
/tmp/quickbms -l /tmp/ttgames.bms "/path/to/GAME.DAT" > /tmp/saga-game-files.txt
```

`tools/shader_assets.py` accepts all seven listing files and emits sorted unique `.GHG`/`.GSC` paths. Generate the manifest beside the game executable:

```sh
tools/shader_assets.py /tmp/saga-manifests/*-files.txt > "/path/to/game/shader_assets.txt"
```

The generated manifest was checked against the previous Deck copy: both contain the same 1,477 paths byte-for-byte.

Character assets load through the normal scene loader. Episode level assets require loose-file overrides because those episode archives are not mounted by the character loader. The override used was:

- `mods/Harvest/LEVELS` pointing to the extracted `LEVELS` directory.
- `mods/priority.ini` containing `Harvest`.

Those temporary overrides and extracted files were removed during cleanup.

`ALLTXT.PAK` contains text resources, not a keyed HLSL corpus. GHG/GSC materials generate the HLSL variants. The executable contains one 158 KB uber-shader template, not a finite variant list.

## Decompilation table caveat

The OpenSaga decompilation has tables for:

- 417 program variants
- 368 unique vertex shaders
- 558 unique pixel shaders

Those are not a reliable PC total and should not be used for completion percentages. The current cache already contains more entries than that table.

Useful external source: `https://github.com/opensagadev/saga`

A sparse checkout exists at `/tmp/opensaga` on the development machine.

## Offline cache generator

`make harvest` now builds `build/SagaHarvest.asi` from `tools/harvest.c`. It is a separate executable module, not part of `SagaTweaks.asi`, and has no `HarvestShaders` or `HarvestStart` settings.

The tool:

- Reads `shader_assets.txt` beside the game executable and uses the normal scene loader.
- Supports the existing loose-file mod overrides for extracted episode `LEVELS` assets.
- Reuses a 192 MB arena and processes every scene without per-material or per-scene restarts.
- Normalizes every material descriptor before each of the six render configurations.
- Releases successful shader objects, zeroes the 1,240-byte object after every build, and extends the existing cache through the normal compiler hook.
- Logs failed scene loads individually and reports materials, successful builds, failed scenes, and failed builds in progress/final summaries.
- Exits with status 0 after a clean pass or status 1 if any load/build failed.

Three known companion scenes (`DROIDTRIFIGHTER_PC.GSC`, `VULTUREDROID_PC.GSC`, and `BONUS_GUNSHIP_B_PC.GSC`) build successfully but have out-of-context `sub_5EF880` destructor failures. The tool skips only that full destructor, retains the old arena so outstanding resource pointers stay valid, and allocates a fresh arena for the next scene. No material or shader build is skipped.

## Completed harvest

The Deck's temporary-storage capacity required six sequential archive partitions. The final successful runs processed every manifest asset once, without per-scene restarts:

| Partition | Scenes | Materials | Successful builds |
|---|---:|---:|---:|
| Characters, bonus levels, Episode I | 1,253 | 20,289 | 121,734 |
| Episode II | 44 | 6,704 | 40,224 |
| Episode III | 46 | 3,768 | 22,608 |
| Episode IV | 51 | 5,780 | 34,680 |
| Episode V | 46 | 5,213 | 31,278 |
| Episode VI | 37 | 7,401 | 44,406 |
| **Total** | **1,477** | **49,155** | **294,930** |

Every partition reported **zero failed scenes and zero failed builds**. The extended cache was merged into the repo, structurally validated, packaged with `make dist`, and loaded by a fresh normal startup with no new stores. The normal `SagaTweaks.asi` was restored on the Deck and the temporary harvest overrides/extracted assets were removed.

To regenerate later, generate `shader_assets.txt` with the command above, copy `build/SagaHarvest.asi` into the ASI loader's game/plugin directory, and restore the extracted `LEVELS` override. Load `SagaHarvest.asi` **instead of**, not alongside, `SagaTweaks.asi`; both hook the same compiler and frame call sites. Inspect `SagaHarvest.log`, then remove the harvest ASI and temporary overrides before normal play.

## Remaining work

1. Confirm normal FPS behavior with profiling disabled and the portrait timing patch removed.
2. Test save-load portraits again with the completed cache.
3. Play through normally and collect any `shader cache miss` lines with their compiler timings; do not change compiler flags until misses are identified.
4. Exercise area transitions in other chapters and during longer sessions to check three-buffer memory use and reset/cleanup behavior.

## Explicitly unfinished / unverified

- Complete driver/DXVK native pipeline precaching; D3D9 bytecode caching cannot provide this.
- The dynamic pool passed its initial runtime test; chapter reset, other chapters, device resets, memory limits, and extended sessions remain unverified.
