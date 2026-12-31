# How SagaTweaks was reverse engineered

Personal notes: the methods, the tools, and how each feature was found. All addresses are for the
unpacked `LEGOStarWarsSaga.exe` (image base `0x400000`, no ASLR). Names like `sub_4FD050` are
IDA's auto names; I never had symbols, every meaning below was inferred.

---

## 1. The working loop

Everything ran as a tight edit / deploy / observe loop against the real game on the handheld,
driven from my PC over SSH.

```
edit src/ -> make -> scp SagaTweaks.asi -> kill + relaunch game -> drive it -> read log / screenshot
```

* **Build**: `i686-w64-mingw32-gcc`, one C file, no runtime dependencies. 32-bit because the game is.
* **Deploy script** (piped with `ssh deck@... 'bash -s' < script.sh`, because the remote shell is fish):
  kill the game, move the new `.asi` into place, delete the log, relaunch through
  `steam steam://rungameid/32440`, wait, `tail` the log. Never `pkill -f` over ssh: it matches the
  ssh shell's own command line and kills the session.
* **The mod writes its own log** (`SagaTweaks.log`, flushed per line). That is the main
  observability channel: one-line state dumps, "hook installed", and temporary traces. Cheap,
  survives crashes, and a log that stops mid-line tells you exactly which call crashed.
* **Driving the game**: a fake keyboard through `/dev/uinput` (Python, `struct.pack` of
  `input_event`s, hold times per key). The Deck user can open `/dev/uinput`, no root needed.
  I scripted whole menu walks (new game, walk to a door, choose chapter). Caveat learned the hard
  way: if the game is not the focused window the keys go to the Steam UI, so check the screenshot
  and that the process exists before sending input.
* **Looking at the game**: gamescope hides the window from X11 capture (`x11grab` is black), so
  screenshots come from PipeWire:
  `gst-launch-1.0 pipewiresrc target-object=gamescope num-buffers=3 ! videoconvert ! videoscale ! video/x-raw,format=RGB,width=1280,height=720 ! filesink location=/tmp/cap.raw`
  then `ffmpeg -f rawvideo` to PNG (the box has no PNG/JPEG encoders in gst).
  Frames are delivered late, so a screenshot is "a recent frame", never "this exact moment".
* **Frame-accurate analysis**: record raw RGB frames (`filesink`, 320x180, hundreds of frames in
  one file), load with numpy and look at per-frame mean brightness. That is how I verified the
  "black while skipping, then wipe" behaviour numerically instead of by eye (section 6).

## 2. Getting analysable code out of a packed exe

The Steam exe is wrapped by **SteamStub** (a `.bind` section). On disk `.text` is encrypted, so
static analysis of the shipped file is useless: IDA sees garbage.

Technique: let the stub do the work, then **dump the decrypted image from the running process**.

1. Start the game, find the Wine process, read `/proc/<pid>/mem` for the `.text` range
   (a few lines of Python: `open(...,"rb")`, `seek(addr)`, `read(n)`). gdb attach works too.
2. Patch those bytes into a copy of the exe at the same file offsets
   (`orig/LEGOStarWarsSaga_unp.exe`). The header/section layout is unchanged, so the file stays a
   valid PE and IDA analyses it normally (imports, strings and data come from the original).
3. Open that copy in IDA (Hex-Rays decompiler on). Because the process has a fixed base
   (`0x400000`) every address in IDA equals the address in the live process, which is what makes
   the rest of the workflow possible: an address read in the decompiler can be poked in the live
   process unchanged.

I drove IDA through an MCP server (`decompile`, `xrefs_to`, `find_bytes`, `disasm`, `get_bytes`,
`insn_query`, `list_funcs`, `survey_binary`). Sessions die when idle, so "Worker not reachable"
just means re-open the database.

Pitfall: the *runtime* data also differs from the file. Example: the menu table has 31 entries in
the dumped file but 54 at run time (game init appends more), so some patches had to be applied
lazily from the frame hook once the table is complete.

## 3. Getting code into the process

* **Loader**: any ASI loader works; the mod is a plain DLL renamed `.asi`. I started with a
  ~70-line `dinput8.dll` proxy (export `DirectInput8Create`, forward it to the real system DLL,
  `LoadLibrary` every `*.asi` on attach) and later dropped it from the repo in favour of
  [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader). Wine/Proton only loads a
  native `dinput8.dll` if told to: `WINEDLLOVERRIDES="dinput8=n,b"` (or the same override in the
  prefix `user.reg`). The game already imports dinput8, so no injector is needed.
* **Timing**: the mod's DLL loads *before* SteamStub has decrypted `.text`. `DllMain` only starts a
  thread; the thread polls until the bytes at several known addresses equal the expected values
  (`Matches(addr, expected, len)`), then installs everything. The same compare doubles as a
  version check: wrong exe, no patches.
* **Patching primitive**: `VirtualProtect` RWX, `memcpy`, restore. Every patch verifies the
  original bytes first and logs success/failure.

## 4. How to find things (the actual techniques)

### 4.1 Static, in IDA

* **Strings -> code**: strings are the cheapest anchors. `"Episode_I.dat"`, `"FreePlay"`,
  `"MissionMode"`, `"WipeScreen"`, `"Buttons"` located the main loop, the level-enter menu and the
  fade code within minutes via string xrefs.
* **Data xrefs on globals** (`xrefs_to 0x951BE0`): the list of functions touching a global tells
  you what the global means. `dword_951BE0` is read by ~50 functions that all say "if a cutscene is
  playing then don't draw the HUD / don't take input", so it is "cutscene active".
* **Byte-pattern search for stores**: the decompiler lists readers easily, writers are what matter.
  `find_bytes "D9 1D 80 07 95 00"` (`fstp dword ptr [0x950780]`) found the five instructions that
  *write* the wipe progress; one of them sits in the per-frame function, which is how I learned the
  frame function already force-completes wipes in some cases.
* **Decompile the caller chain**: start at the thing you can see and walk up. Menu row ->
  draw function -> table entry -> table base. Main loop `sub_492B40` (the `do/while` with the
  inner frame loop) explained load / transition / fade ordering that no single small function did.
* **Struct recovery by access pattern**: offsets in the pseudo-code (`*(int*)(game+296)`,
  `*(short*)(inst+236)`, `*(_DWORD*)(menu+0x5C)`) are enough to write a reliable struct in the mod
  without ever knowing the original type; I only name the fields I use.
* **Calling conventions matter**: IDA's header line tells you (`__thiscall`, `__usercall`). I once
  called `sub_694490` (a `__thiscall`) as `__cdecl` from a log helper; `ecx` held garbage and the
  game crashed on the first skip. Check before you call anything you did not write.

### 4.2 Static, scripted (`tools/`)

* `scan_framerate.py` (capstone + pefile): disassembles `.text` and reports three classes of
  frame-rate assumptions: globals incremented by a constant (per-frame counters), globals used in
  modulo / mask expressions (blink, alternate-frame logic), and uses of 1/60, 60.0, 30.0 style
  constants. `scan_report.txt` is its output. This is how the clock counters were found without
  playing the whole game.
* `find_disp.py`: "list every instruction that uses displacement `+0xNN`", grouped by function,
  to find users of a struct field when the base register varies.

### 4.3 Dynamic

* **A/B memory sampling** (`ab_sample.py`, `ab_compare.py`): snapshot the whole data range of the
  live process twice, 2 s apart, and diff. Do it at 120 fps and again at 60 fps. Any dword whose
  rate of change doubles at 120 fps is a per-frame counter. That is evidence, not guesswork, and
  it ruled things in and out (menu blink turned out to be time based; the clock counters were not).
* **Hardware watchpoints in gdb** (`gdb -p <pid> -batch -x cmds`):
  `watch *(int*)0x951B80` plus `commands ... bt 6; x/12i $eip-30; continue` prints every writer of
  a variable with a backtrace. Used to learn who sets the "next level" pointer during a cutscene
  transition. Hardware watchpoints are free (no single-stepping), so they are safe on a running game.
* **/proc/pid/mem peeking** (`cs.py`, `mi.py`, `an2.py`): tiny Python scripts that dump a set of
  globals or a structure (menu stack, playing animations, device table) from the live process.
  First tool I reach for to answer "what is this variable *right now*".
* **In-mod tracing**: because the mod is inside the process it can log what the game does.
  Earlier builds had `TraceRT` / `TracePasses` / `SkipPass` (log D3D9 calls, bisect the render passes by skipping
  pass N); `DumpTextures` writes textures to TGA. Per-frame state lines during
  a skip (`wipe 0.897 dir -1.333 pend 0/0 be0 0`) were what finally showed the whole transition.
* **Experiments with a falsifiable prediction**: write the prediction down, change one thing,
  look. Example: "if the gap is frame-count driven, stepping the game 8x per frame will shorten
  it" (it did not: the gap was a blocking level load).

## 5. Hooking techniques used (and when each is right)

| Technique | Used for | Why this one |
|---|---|---|
| Patch a **branch** (`jz` -> `jmp`) | boot logos (`0x4CA5E2`) | The game already has a "skip logos" path; make it unconditional. Smallest possible change. |
| Replace the **target of a call** | main loop frame call (`0x4934BF` -> `FrameHook`) | A once-per-frame entry point with all state valid. Almost every feature hangs off it. |
| Redirect **constant loads** | FPS cap | The limiter loads `85.0f` from four places; point them at the mod's own value. |
| **Inline detour** (5-byte `jmp` + trampoline) | clock update, vertical physics | Need to run before/around the original and sometimes call it back. |
| **Table entry** redirect | menus | The menu system is data driven: `[id, ?, ?, draw, update, ...]` x 28 bytes. Swap pointers, call the original from the wrapper. |
| **COM vtable** patch | Direct3D 9 | `IDirect3DDevice9` method indices: Reset 16, Present 17, CreateTexture 23, SetRenderTarget 37, SetDepthStencilSurface 39, SetViewport 47, SetTexture 65, SetScissorRect 75, SetVertexShaderConstantF 94, SetPixelShaderConstantF 109. |
| Replace a **callback pointer** | button glyph label builder (`dword_29755D8`) | The game stores a function pointer; swap it. |
| Patch an **immediate** | text splitter lower bound `0B1h` -> `0A1h` | One byte widens the accepted glyph range. |
| **Poke data** | pause owner `dword_802AF8` | State bug, not logic: fix the value. |
| Rewrite **heap strings** from a thread | join prompt text | Strings come from loaded text data, not `.data`; scan memory, edit in place, restore when option is off. |

Rules I followed: verify bytes before patching; keep every patch independent and individually
logged; prefer calling the game's own function with the game's own arguments over reimplementing it
(menu push `sub_509830(menu, flag, -1)`, device detection `sub_6D9120`, drop-out `sub_427CD0`).

## 6. Feature by feature

### Boot logos and title screen
Decompiled the sequence function `sub_4CA5B0`; it already tests `dword_87B51C` to skip the logos.
Patched that branch. The "Press any button" screen is menu 0 on the menu stack with its own update
function; when the titles level is running and the stack depth is 1, `FrameHook` calls the same
`sub_509830(MENU_MAIN, ...)` the title screen calls on a button press, and sets the title clock
`flt_92505C` to 4.0 so the main menu options are already faded in.

### FPS unlock and refresh rate
Frame limiter `sub_4FD050` targets `max(refresh, 85.0)` using constants at `0x75EC2C/30`; four
loads redirected. Separately the video mode table (`0x2976BE4`, 16-byte entries) is all 60 Hz and
`CreateDevice` (`sub_6E3940`) copies the entry's refresh into the present parameters (`0x6E3AE8`).
A stub overrides that with the desktop refresh and the table entries are rewritten so the Video
Settings screen shows the real number. Verified by an in-mod fps counter (`LogFPS`).

### Frame-rate independence
Two separate causes found by the scan + A/B tools: (1) clock objects with a frame counter at
`clock+12`, updated by `sub_548FE0`; detoured (`UpdateClock`) so counters advance at 60/s of real
time; (2) vertical movement. First attempt: gate `sub_4ABAC0` (vertical velocity) and the height
integration to 60 Hz ticks with an accumulator. It fixed the apex but was wrong in two ways found later:
the committed height still advances every frame by `vy * real dt`, so a jump impulse landing mid-tick lost up to
`speed / fps` of height (random +/- 0.02 of 0.46 at 120 fps), and the gated gravity made the hero slowly slide
on slopes at 850 fps (drift 0.015 units/s, exactly 0 with the gating off). The gating was removed.

What actually breaks at high fps (jump `vy` is `player+108`, committed height `+96`, candidate `+132`):
* The jump is `vy = v0` (2.3) set at the end of a frame; the next frame lifts the player by `v0 * dt`:
  0.038 at 60 fps, 0.002 at 850 fps. On a platform (the pallet in Speeder Showdown) the contact test
  tolerates that, lands the player again and resets `vy` to 0: the jump is cancelled one frame after it
  started (17 of 18 scripted jumps failed; the traced frame sequence was `vy 2.30, f641 0` then `vy 0, f641 2`).
  Ordinary ground does not have this check, which is why only platforms failed.
* With real-time integration the apex is `v^2 / 2g + v dt / 2` instead of the 60 fps value 0.4616
  (4 % lower at 850 fps).
Fix (`FixJumps`): when `vy` jumps up by >= 1 from <= 0.5 (at most once per 0.3 s, only above 63 fps) the
player is lifted at once by `v0/60 - v dt` (so after one frame it sits at the 60 fps first-frame height) and `v`
is solved from `lift + v^2/2g + v dt/2 = apex60` with the character's own gravity (`*(*(player+84)+36)+36`).
Verified: 8/8 jumps from the pallet at 0.46 (60 fps reference 0.4616), 0/6 without; ground jumps 0.459-0.460.
Test setup: write the level entry pointer into `dword_951B80` to load a level directly, poke the jump bit into
the controller (`player+3236`, +4/+8) and poll `player+96`. `LiveIni=1` re-reads `FixJumpPhysics`,
`FixFrameCounters` and `MaxFPS` once a second so the fixes can be flipped without restarting.

### Per-call systems in the logic update (grass, wind, wobble, hero damping)
The logic update `sub_491D50` is written as "one call = 1/60 s" in many places, not only the two causes above.
At 850 fps the grass wobbled about 14x too fast (the user's words: "constant wobble even when I stand still"), and
with `LogicHz=60` (logic update at most 60x per second) it was right, which proved the culprit is inside
the update and not in drawing. Finding it:

* A/B memory diff (`tools/ab_sample.py`, snapshots of `0x7EF000-0x29AB000` two seconds apart, uncapped vs
  `LogicHz=60`) lists every global that changes once per logic call: `0x2962B48` (effect timeline),
  `0x296205C/2060` (effect clocks), `0x2983A40/A44/A48` and `0x2983A4C/A54/A58` (wind and sway phase of the
  grass), audio spawn counters and housekeeping round-robins.
* Complete audit: IDA Hex-Rays pseudocode of every function reachable from `sub_491D50` (1626 functions) was split into
  77 shards of about 1300 lines and read by reviewers (one Haiku agent per shard, brief in `AUDIT_TASK.md`),
  who wrote one finding per line: location, quoted code, why it depends on the call rate, per-second form.
  Regex detectors were tried first and rejected: they flag every `+=` and say nothing about units. Every
  claim was then checked against the code and the live value before it was patched; many were false (below).

Foliage, all called once per frame from `sub_491D50` (call sites `0x4922AD..0x49233B`):
* `sub_546380` / `sub_545A80`: `dword_2983A40/A48/A44 += 501/133/377` and `dword_2983A4C/A54/A58 += 501/133/377`
  (wind and sway phase) plus lerps with literal factors 0.2 and 0.05.
* `sub_66CC60`: the wobble. Unit-step Euler spring (`v += -k x ... ; x += v`), countdown timers in calls
  (`--word`, set to 128 = 2.1 s at 60 fps).
* `sub_544420`: grass chain contact with a cooldown of 5 calls.
* `sub_686950(1.0)`: the effect timeline, `dword_2962B48 += (int)a1`.
* `dword_97390C` (`sub_60AFF0`, `add dword_97390C, 1` at `0x60B551`): wind phase read by `sub_5EC3D0`.

They are scripted at fixed steps, so the faithful fix is to keep the step and call each one as often as at 60 fps:
`TakeTicks` (before every logic frame, also while paused, when the game skips the call at `0x4922AD`) accumulates `dt * 60`, takes `n = (int)(acc + 0.05)` and stores it
in `g_ticks`; `sub_686950` gets `n`, and the call sites of `sub_544420`, `sub_546380`, `sub_545A80` and
`sub_66CC60` are redirected to wrappers that call the original `g_ticks` times (0 on frames where less than
1/60 s has passed, 2 or more below 30 fps). The wind phase at `0x60B551` has its own 60/s accumulator. Below
60 fps `g_ticks` is 1 on average and the game behaves as before.

Hero physics, per-call constants that were multiplied or added every call (all x87 constant operands, so the
operand address is patched to a variable `c^min(1, dt*60)`, updated every logic frame in
`ScaleCollision`):
* `sub_68EE40` step-up hit: vertical velocity `*= 0.75` (`0x68F5C5`). Velocity died 14x faster than at 60 fps
  while the hero pushes up the rounded shoulder of the fallen tree.
* `sub_4AB620`: speed multiplier `+3140 *= 0.5` (`0x4AB754`).
* `sub_4AC620`: platform terms `+3864` and `+3872` halved (`0x4AEB87`, one shared constant load) and multiplied
  by `1 - blend` where `+3480` is the time since landing (`0x4AEB53`; replaced by a stub that stores
  `(1 - blend)^min(1,dt*60)`, flags and caller-saved registers preserved because `je` at `0x4AEB7B` still uses the
  `cmp al,2` from before).
* `sub_550100` (heading approach): `rate * dt` was truncated to int by `sub_6E6B90`, so a turn slower than
  `fps` units/s never happened and every step lost up to one unit. The call at `0x550121` returns the integer part
  plus 1 with probability equal to the fraction (`TruncateHeading`), so the mean turn rate is exact.
* Collision (earlier): `veryClose` is a fraction of the step, so its constant is scaled up as the step shrinks; seven
  fixed push-out doubles (`0.0003 .. 0.01`, `.rdata`) are scaled by `dt*60`; the velocity rebuilt after a sweep
  (`0x4178D6`) is blended with the previous one (steady state = 60 fps).

Looked suspicious, were fine (do not chase again):
* `sub_434A20` `(dword_925068 + id) % v113`: `dword_925068` is the frame counter already advanced at 60/s by `UpdateClock`.
* `sub_4ABAC0` `flt_925018 < 0.016666668`: both formulas give the 60 fps result below 1/60 s.
* `sub_678410`: `velocity *= work+88` is a transform into ellipsoid space (`+88 = 1/radius`), not drag. `sub_678580`
  subtracts `+160` (the sweep tolerance fraction), not a timer.
* `sub_550070`, `sub_54FB40`, `sub_54FB80`, `sub_54FAD0` look like fixed-factor smoothers but multiply the factor by
  `flt_925018` inside.
* `sub_690610`: see the next paragraph.

The whole-loop audit that produced the list above (how the data is built, the reviewer briefs, the false leads and the
still open log-climb problem) is described in `docs/AUDIT.md`.

Test setup for all of this: `LogicHz=0` (logic every frame), `VSync=0`, `RenderScale=0.5`, level loaded via
`dword_951B80` as above, `LiveIni=1` to flip `FixFrameCounters` / `LogicHz` without restarting.

A wrong turn worth remembering: `sub_690610` (the 0x65xxxx-0x69xxxx "grass" cluster is the particle/effect
system and its editor) looks like a per-frame update with the constant `flt_8108E4` = 1/60 in the data
section, so I gated it to 60 Hz. But the game rewrites `flt_8108E4` with the real frame time every frame, so it
was already correct, and the gate made effects run slow at high fps. Check the live value, not the initial one.
The menu highlight blink turned out to be time based
already.

### VSync and window mode
`sub_6E3940` (device create / reset; Accept in Video Settings calls it) fills the present parameters:
`PresentationInterval` is the constant 1 (`mov [esi+16Ch], ebx` at `0x6E3A19`, redirected to a stub
reading `g_present_interval`) and `Windowed` comes from the byte at `device+65Ch`. With a windowed device
and argument 1 it moves the window to the globals `nWidth, nHeight, X, Y` (`0x82647C`, in that order;
X/Y < 0 centre). The style (`0xCF0000` overlapped, else popup) is picked at window creation, so a mode
change sets it with `SetWindowLong`, fills those globals, sets `+65Ch` and calls the same reset.
Borderless = windowed device + popup window at the desktop size. Menu rows reuse the Render Scale row
mechanism (three rows drawn before Back, update wrapper maps Back to row 4 for the original code).
Mistake worth remembering: I first assumed the globals were `X, Y, nWidth, nHeight` and overwrote other
settings; check the order in the data, not the decompiler's variable names.

### Render scale
The scale is a **backbuffer size**: `sub_6E3940` (device create / reset) copies the video mode's width and height into the
present parameters (`+138h`, `+13Ch`); the copy at `0x6E3AD7` is replaced by a call that multiplies them when the device
is windowed (clamped to the GPU's maximum texture size from `GetDeviceCaps`, keeping the aspect ratio). The game then runs at the larger size by itself, so every render target, depth
buffer, shader constant and the HUD agree, and Present stretches the backbuffer to the window (any windowed D3D9 does;
exclusive fullscreen cannot, so the Window Mode row skips Fullscreen while the scale is not 100 %). Changing the scale
resets the device through the same routine as a window mode change.

The game treats the backbuffer size as the window size in three places, and these get the unscaled size: the mode lookup
`sub_6E1B70` (windowed, it writes the size it is given into the mode table, which showed the multiplied resolution in Video
Settings and multiplied it again on every reset) at `0x6E3FC7`, and the saved resolution (`sub_6DAEF0` / `sub_6DAF00`,
`0x6E409A` / `0x6E40AB`).

History: the first implementation kept the game at the native size and redirected pieces: the three effect render targets
(`0x605813` ...), a depth surface twin, the `c45` screen constant, viewport / scissor rescaling and a scaled virtual
backbuffer for the HUD pass. Every effect that reads "the screen" its own way (pause snapshot, heat distortion, shadows
on the pause screen) was another place where the sizes could disagree, and it was removed in favour of the backbuffer size.
Lessons that still apply: the game saves and restores the surfaces it gets from `GetRenderTarget` / `GetDepthStencilSurface`;
on pause it copies the swap chain's backbuffer into a snapshot (`StretchRect` in the middle of a frame) and draws that under
the menu; the paused background is shifted by 3-5 px against the running game even at 100 %, which is the game's own behaviour.

### Menus: settings, Tweaks and Mods
The menu system: table at `0x800AA8`; menu stack depth `0x800944`; menu objects at
`0x921440 + 224 * depth` with the current row (`+10`), row count (`+18`), left/right/select
flags (`+0x5C/0x60/0x64`). A page = a draw function + an update function. Row helpers:
`sub_50F740(menu, text, alpha)` (draws and counts a row), `sub_574DE0` for the pause and Options menus.
* Options consolidation: main-menu Control (`21`), Video (`0x401`) and Effects (`0x402`) draw calls at
  `0x495218/236/255` are hidden, as are the Pause calls at `0x495BC0/BDD/BFB`. The Options Back call
  (`0x4947A0`) draws those three rows first; they become rows 2-4 and Back becomes 5.
  `UpdateOptionsPage` detours `sub_494300` directly with a six-byte trampoline and opens the same menu IDs;
  it presents Back as stock row 2. Main (`sub_494E20`) and Pause (`sub_495900`) also use direct detours,
  so custom entries cannot fall through to shifted stock rows when a table hook is missed. Main Quit maps
  to stock row 6. Pause area-specific and Drop Out rows map back three rows; Pause Quit maps to its
  original dynamic index plus three.
* Render Scale row: the call that draws the *Back* row of Video Settings (`0x5120E6`) is redirected
  to a stub that draws the extra row first; the update wrapper presents "row 5 = Back" to the
  original as "row 4". Video (`sub_50EF80`) and Effects (`sub_50F0D0`) use direct detours like the
  front menus. The spare Tweaks/Mods callbacks at `0x509480/90` are direct jumps; no menu table-pointer
  patches remain.
* Tweaks page: a spare table entry (`0x406`) gets my draw/update; rows are plain `sub_50F740` calls.
  Entries for main/pause menu are patched so Tweaks sits before Quit (the Quit-row call is replaced
  by a stub that draws Tweaks then Quit; an index map sends the shifted row back to the original
  handler). The main menu fades its rows in; Tweaks uses the same alpha (`dword_921D60[0]`) so it
  fades with them.
* FSAA row removal (since replaced by the Ambient Occlusion row): the row-draw call (`0x51242C`) becomes a no-op and the cursor row is shifted
  by one in the wrapper.

### Input
Slots (`dword_297E044[3*slot]` device, `...48` assigned), raw device ids 0-9 pads / 10-13 keyboard
layouts, device records at `0x917000 + 132*dev`. The game's own "which device is pressed"
routine `sub_6D9120` is reused for hot-switching. Bugs found with state dumps in the log:
* held key re-took P1 every frame (log showed ~1700 "switched" lines) -> edge-triggered detection;
* P2 pad disappears -> the game parks slot 1 on keyboard layout 13 and leaves it as owner of the
  pause menu (`dword_802AF8`), so P1's pad controls nothing. Release the slot, clear the owner;
  hook the device re-seat `sub_6DA970` so a lost pad is not handed a keyboard;
* "join with Start": the join code calls `sub_6D9120` at `0x4280D3`; hooking that call lets only
  Start (code 7) through. The "Press F2 or any button" text lives in heap memory, rewritten in place.

Hot-switch and a shared keyboard: raw ids 10..13 are the four layouts of the one keyboard (slot 0 uses 10 or 11, slot 1 uses 12 or 13,
`sub_6D9510(10, slot)`; the game's scans always report 10, `sub_6D5040`) and `sub_6D8490` copies the same key state to each layout it
polls. Hot-switch enumerated every pressed raw id and mapped each as if it were raw 10, so a key seen on raw 12 / 13 (polled once player 2
plays on the keyboard) put player 1 on layout 13 or on device 14, which does not exist. The four ids are now folded into one "keyboard"
bit that is ignored while either player uses the keyboard. Start on a gamepad and F1 / F2 are left to the join code `sub_427EC0` whenever
player 2 can join (no menu page, `dword_87B738` clear), otherwise player 1 on the keyboard took the gamepad before the join code saw it.

Hot-switch and DirectInput pads: `sub_6D8490` calls an axis pressed beyond +-0x4000, and `sub_6D5390` sets every DirectInput axis to
-32768..32767, so the resting triggers of a DualShock / DualSense (Rx, Ry = axes 3, 4) read as pressed on every frame. With one pressed
bit per device the pad never had a new press and player 1 could not go back to it from the keyboard. Buttons and axes are now scanned
apart and an axis counts only when it is lower than the one reported before (`NewlyUsed`, `make test-input`).

Start per pad: the bindings of a device are 32 entries of 4 bytes (type, 0, code word) at `*0x2975144 + 20130 + 380 * dev`, filled by
`sub_6D45F0` from the built-in table (24 records of 156 bytes at `0x824FC0`, keyed by product / vendor id) or `Mappings.dat`. The order is
that of `sub_6D96B0`; entry 23 is button bit `0x800` = Start. A pad that is in neither has only 0 entries and does nothing in the game;
`StartButtonOf` then falls back to `StartButton`. For an unknown DirectInput pad with at least 4 axes, 10 buttons and a D-pad, `FindLayout`
(hook of the lookup `sub_6D43E0`) returns the record of the Logitech RumblePad 2 (`0x825980`): DualShock 4, DualSense and their copies have
the same numbering (checked against SDL_GameControllerDB). The player's own layouts (source bit 2, `Mappings.dat`) are searched first.

Pads without even a guess: the title screen update `sub_495770` opens menu 22 (first-time button setup, table entry `0x7FAF54`) instead of
the main menu. `SkipTitle` bypasses this, so `SetUpUnknownPad` opens it from the main menu. Closing the main menu re-initialises the title
menu, which releases all slots (`sub_4F4920`), so the pad is assigned again before the page opens.

One controller seen twice (the pad itself as DirectInput, device 4+, and the virtual Xbox pad of DS4Windows / Steam Input, device 0-3): either
copy can report a press first. `IsBetterCopy` moves player 1 from a pad with a guessed or missing layout to one with a known layout while both
are pressed, and `JoinReady` holds back a Start for 100 ms and drops it if player 1's pad reports Start too. Tested with uinput pads on Proton.

XInput pads and DirectInput: `sub_6D9DF0` fills the XInput slots only from its `EnumDevices` callback, for each listed device whose product id is
in the WMI list with `IG_`. A user log (Windows, Steam Input) had the virtual pad `28DE:11FF` in WMI and no controller in DirectInput, so the
game had no pad. `AddUnlistedPads` (`src/freeze/freeze.c`) adds the pads XInput reports beyond the listed ones, as `045E:028E`. Reproduced on Proton by
hiding all controllers from DirectInput.

Player 2 and the main menu: the menu update `sub_494E20` marks slot 1 as assigned when its pad presses Start, and the join code `sub_427EC0`
leaves the devices of both slots out of its scan, so that pad could not join in the level (original game bug). `ReleaseMenuPlayer2` releases
the slot once, when the player objects of the first level after the main menu exist; later level changes keep an active player 2.

### Hover (astromech droids, jetpacks)
- Hover phase byte `+3634`: 1 rising / flying, 2 hovering (timer `+3428`), 3 falling. Types with flag `0x40` (astromech) or `0x8000` keep it
  between frames (`sub_498A40` clears it for everyone else). The astromech jump is `sub_562570` mode 4 (jump type `+1976` = 5); `sub_4ABAC0`
  moves 1 to 2 at the top of the rise only while jump is held, so a short hop lands with 1 and the zap `sub_4A6160` (which treats 1 as
  airborne) does nothing: the original "R2 cannot attack after a jump" bug. `HoverAttackFrame` (`src/features/small_fixes.c`) sets 3 on a grounded droid
  outside the jump state. Not tried in the game yet.
- Flames and other particle rates: `sub_62C350(rate, dt)` / `sub_62C300(rate per 1/60 s, dt)` roll a number of events for the frame. Where the
  count goes to an emitter (`sub_684C90` / `sub_62C680` / `sub_62C760` -> `sub_656DC0` -> `sub_6561D0`) each event emits `30 x count x window`
  particles and the window is the frame time `flt_8108E4`, so particles per second fall with the frame rate. All 31 callers were sorted:
  22 feed an emitter (lists in `src/framerate/effects.c`) and roll with dt of at least 1/60 s; 9 gate one
  sound / rumble / one-shot effect / spawned object per event (`0x403A83`, `0x42FD83`, `0x42FFD2`, `0x46A8EF`, `0x4909EF`, `0x4C8B13`,
  `0x547CDA`, `0x58B7BB`, `0x59C727`) and are already right per second, so they are left alone.
- Fixed counts: a call with a fixed count made every frame is right as it is (30 x count per second: `sub_410A10`, `sub_411470`,
  `sub_583030`, `sub_4EE4C0`). A burst made once per event is not: `sub_5A99E0` (80), `sub_4364E0` / `sub_4D3800` (30 per lost
  piece), the spinner sparks of `sub_5568E0` (2), `sub_46C400` (15, `sub_62C760`). Those calls go through `EmitBurst` / `EmitMovingBurst`,
  which hold `flt_8108E4` at 1/60 s or more for the call. `sub_62C7E0` (animation effect records: flag 4 = every frame, flag 8 = every
  frame of a range, neither = once at an event time; rate at `+16` or fixed count at `+27`) mixes all kinds on shared call sites, so
  the rate check at `0x62CF74` is replaced by a call that sets the window per record (burst = no rate and no flag 4 / 8) and the call
  at `0x63042D` restores the frame's window. Not sorted: the points queued in `+654` of a character (`sub_62FBF0` at `0x630573`, one
  particle call per point) and `sub_432E20` (rate 10 with an explicit frame-time window).
- Menu pages that replace the HUD (page table at `0x7FACEC`: 28 bytes, id `+4`, init `+8`, draw `+12`, update `+16`; `sub_4BAE40` skips
  `sub_4B9110` for ids 8, 12, 13, 14, 15, 16, 17) draw the corner portraits themselves at `+-flt_7FC31C`, so `HudWide` did not reach
  them: page 8 `sub_497000`, 12 `sub_4265A0`, 13 `sub_496650`, 14 `sub_4967B0`, and the character select pages 15..17 (`sub_47B160`,
  `sub_47B450`, Free Play `sub_47BB70`, through the stubs at `0x47E780..0x47E7A0`). The end of level screen is one of 8 / 12 / 13 / 14
  (not told apart). Their 27 `fld ds:flt_7FC31C`, plus the one of `sub_485030` (two corner portraits), read a copy (the hint `sub_457F70`, an icon with its text, reads the constant too at `0x457FE9` but is left in the 16:9 middle; its icon slides in from `-1.1`: the two pooled doubles at `0x4582CA` / `0x4582D8` read copies moved out by the screen's extra half-width, whatever `HudWide` says) that `AspectFrame` shifts (`g_portrait_x`), which also moves the ends of the portrait
  flights. The button hints of `sub_4B79A0` (`+-flt_7FC350`, bottom corners, 9 screens) move the same way: its one load at `0x4B7B16`
  reads `g_button_hint_x`.

### Speed Blur setting, Jawa idle sound
- `pcconfig.txt`: key table at `0x825F20` (name, reader), settings object `dword_826070`, writer `sub_6DB1C0`. `SpeedBlurEnabled` is
  `+1110` (`byte_8264C6`); the file is read by `sub_6DB990` and then `sub_6DBB30` calls `sub_6DB060(1)` at `0x6DC0B3`, which turns it on again
  at every start. The 12 bytes are NOPs now. It runs before the window exists, so the patch may land too late: `RestoreBlurSetting` also reads
  `SpeedBlurEnabled` back from the file (path at settings `+4`, else `off_800478 + 172` + `pcconfig.txt`). Not tried in the game.
- The Jawa update `sub_4B3B80` (types `word_7F197C`, `word_7F1A30`) ends with `sub_547CB0(character, 0, 0.0)`: idle sound number 0 of the
  sound table, every 3 to 5 s. The common update `sub_4B6B80` passes the type's own sound (`type + 0x24`: word `+0xE8`, byte `+0x11E`).
  The call at `0x4B3D2C` goes to `PlaySoundOfType`, which does the same. That sound 0 is the menu sound is inferred from the report.

### Hatches for small characters
`sub_4CE830` (called for types with flag `0x40000`), state 15, path records "TLT_" (keys `spline`, `duration`, `range`, `1_way`, `crawl`,
`flap1` / `flap2`; parser table at `0x7FD1E4`), 4 path points at `*(*(tlt + 64) + 8)`. Crawl in (points 0 -> 1 or 3 -> 2, timer
`+1916` / `+1924`), 2 s hidden leg with a fade (`+1971` = 1), crawl out. During a crawl every frame does: `sub_54FB80(pos, pos, point,
10)`, floor query `sub_5506F0(0, pos, 5.0, -1)` (`sub_673730` -> `sub_6729E0`), `y = floor - offset + t * 0.0025`. `sub_6729E0` prefers a
walkable surface above the asked height within the given range (5) when no ceiling is between, else the floor at or below it. At 60 fps
the pull toward the path point (below the floor) keeps the asked height under the floor; at a short frame the pull loses to the
`0.0025` rise and the query returns the next surface up (the dome's top in the secret room of Escape From Echo Base: stuck).
`PullToPath` (`src/framerate/counters.c`, call `0x4CEC76`) gives the height the pull of one 60 Hz frame. Reported detail that fits: it only
happens once the breakable dome next to the hatch is destroyed, i.e. once the ceiling that blocked the step up is gone.
That fixed the start and end of the crawl, but the character still rode on top of the tunnel during it. A `ProbeHatch=1` trace at
~750 fps showed why: tunnel floor 3.719, path 3.726 (above the floor here, not below), and in a strip about 0.006 wide at x = 53.33
the query has no tunnel floor and returns the tunnel top at 4.093. Toward the dome nothing blocks the step up, so the character
stays up there for the rest of the crawl. Dense frames always land in the strip; 60 fps frames (0.0105 apart) land in it on about
half the crossings. `CrawlFloor` (call `0x4CECA7`) keeps the last floor when the answer jumps up by more than 0.1 in one frame and
lies 0.1 above the path. All 7 jumps in the trace match that rule, and no other frame does.

### Button prompts
Prompts are glyphs in a font called "Buttons": a 256x128 DXT5 atlas, glyph table (12-byte records
x,y,w) at `font+0x34`, code table at `font+0x38`. The mod builds a 256x256 atlas (Xbox art on top,
procedurally drawn PlayStation art below), swaps the texture at `SetTexture`, adds glyphs at
U+0521..0528, and patches the splitter's lower bound so they are recognised as glyphs. The label
callback learns which device the *player* uses (hook on `sub_6D87F0`), so P1 can show Xbox and P2
DualShock at once. First attempt used U+0541+ and rendered tofu: the splitter only accepted
`D4 B1..BF`, which I found by reading `sub_50C780`.

### Cutscene skip (the long one)
Notes because it took many wrong turns:
1. Found "cutscene active" `dword_951BE0` and the running instance `dword_951BE8` (`+4` = animation
   object). Tried to jump the animation time: wrong fields, nothing happened.
2. Fast-forwarding (stepping the frame 8-12x with a big dt) "worked" but is not a skip, and it left
   gameplay sped up for ~1.5 s after the end. Rejected.
3. Decompiled `sub_57EF50` (cutscene update): an animation is finished when bit `0x1000` of its flag
   dword (`anim+136`) is set (`sub_500210`). Setting that flag on every playing instance makes the
   game run its *own* ending code, including chaining to the next part (`inst+236`).
4. Level handover is in the main loop (`sub_492B40`): the inner frame loop exits when a wipe
   (`flt_950780`, 0..1) reaches 1.0 with a transition pending (`dword_951B80`/`87658C`), then the
   outer loop loads the next level (blocking, ~0.2 s) and wipes it in (`flt_950780` falls 1 -> 0
   at 1.333/s).
5. Per-present logging during a skip showed exactly that sequence. The visible "3 frames of the
   next cutscene" were the wipe-in. Fix: while a skip window is open, force the wipe to 0 as soon as
   nothing is pending, keep the screen black (`ColorFill` in the `Present` hook) until then, and end
   the window after 200 ms of "nothing pending, no wipe, no cutscene".
6. The remaining wait is the real level load; it cannot be skipped, only hidden.

7. (1.1.6) Skip = move each part's animation time to `length - 1 - 1.5 * step` (`anim+144`, data `anim+88`,
   `+8` = length) and let the game end it; marking it finished (`0x1000`) skips the completion callback
   (`anim+180`), which is what makes things like Jar Jar joining happen. The screen wipe is the transition
   manager at `0x95077C` (`+0` style bits, `+4` progress, `+8` rate, `+36` id): capture the picture with
   `byte_950740`, `sub_5B1220(&2)` + `sub_5B11B0(1)` start a wipe-in that sweeps the captured picture away;
   hold it with rate 0 (and rewrite the style, the end of a cutscene clears it) until gameplay is back.

Verification trick: brightness-per-frame from raw capture proved no non-black frame is presented
between pressing Start and gameplay.

## 7. Mistakes worth remembering

* Calling a `__thiscall` as `__cdecl` (crash). Always read the signature line.
* Trusting guessed struct offsets (cutscene time) instead of finding a consumer of the field first.
* "It works on my test" is not "it works": the first cutscene fix passed on the intro I used and
  failed on the user's. Log enough state to tell a skipped scene from a lucky one.
* Latching state with a timer ("keep skipping for 1.5 s") hides bugs and creates new ones. State
  based exit conditions (pending flags, wipe value) are better.
* Debug code that touches freed objects (`DumpTextures`) crashes after a while; keep such tools
  behind ini flags, default off.
* Screenshots lie about timing; numbers from logs and raw frame captures do not.
* Ask before experiments that can take down the user's desktop session (a test dxvk config
  was refused, rightly).

## 8. Address cheat sheet

| What | Address |
|---|---|
| Main loop (`sub_492B40`), frame call | `0x492B40`, call at `0x4934BF` -> `sub_491D50` |
| Game object ptr / current level | `0x802C54` / `*(game+296)` |
| Titles level ptr, menu depth, open menu | `0x951B88`, `0x800944`, `sub_509830` |
| Menu table | `0x800AA8` (stride 28), objects `0x921440 + 224*depth` |
| Frame dt | `flt_925018` |
| Frame limiter | `sub_4FD050`, consts `0x75EC2C/30` |
| Cutscene: active / instance / list | `0x951BE0` / `0x951BE8` / `*(game+10928)` |
| Cutscene update / end | `sub_57EF50` / `sub_57EEC0` |
| Wipe progress / speed / style | `0x950780` / `0x950784` / `0x95077C` |
| Next-level request | `0x951B80`, `0x87658C` |
| Input slots | `0x297E044`, `0x297E048`, per-slot input `0x9253B0 + 96*slot` |
| Pause menu owner | `0x802AF8` |
| Device detect / re-seat | `sub_6D9120` / `sub_6DA970` |
| Buttons font | `dword_921EA4` |

## 9. Doing it again for a new feature

1. Write down what you can observe in the running game (a string, a number, a visual).
2. Find an anchor: string xref, a global the symptom touches, or a diff of memory with and without
   the symptom (A/B sampling).
3. Decompile upward until you see who decides; find the cheapest place to change the decision.
4. Prefer calling the game's own routines; patch the smallest thing; verify bytes first.
5. Log state around it from inside the mod, run, look at numbers, then at pixels.
6. Test the unhappy paths (other chapter, other device, held key, device unplugged).

## Tried and dropped: fixed 60 Hz logic with interpolated drawing

Logic at exactly 1/60 s per step plus blending the c16 world x view x projection matrix of each mesh draw between the
last two steps was built and tested on the Deck (Speeder Showdown, 850 fps). The user judged the picture "really bad" and
the log was climbable with the variable step anyway, so it was removed. Findings worth keeping: every mesh draw is
preceded by one `SetVertexShaderConstantF(16, 4)` (the matrix), then `40x1`, `28x11` (bones), `111x1` per draw; at 60 fps
all 10 jumps rose to the full height while at 850 fps they split into 0.50 (fail) and 0.535 (success) rises.

## Title screen aspect (1.3)

While the title screen ("press any button", menu depth 1, id 31) is up, the scene is drawn with the title camera of the level data.
Its projection has y scale / x scale = 1.333 where the menus and levels have 1.778, so on a wide viewport the logo (a 3D object in
that scene, it is not a 2D sprite), the characters and the ships are stretched sideways: the LEGO box of the logo is 1.34 times as
wide as high. Seen in the vertex shader constants (register 0, the view x projection matrix of the scene: |row 1| / |row 0| =
1.333 on the title, 1.778 elsewhere); the viewport is the full backbuffer all the time.

`sub_5FA330(view, projection)` sets the scene camera (view, projection, their product at `0x97E230`, the current projection at
`0x280D820`) and has three callers (`0x5F6B77`, `0x5F6ED4`, `0x603B44`). `SetCamera` (`src/display/aspect.c`) replaces those calls: while
the titles level is current (`*(game + 296) == dword_951B88`), the viewport is wider than 1.45 and the projection ratio is about
1.333, it passes a copy of the projection with `m[0] = m[5] / aspect`. Everything of the title scene is then right and fills the
whole width (the stars), no bars.

The cut to the menu camera (no blend, one frame) changes only the field of view: title y scale 2.5415 (43 degrees), menu y scale
2.9379 (37.4 degrees), the same position, so the logo jumped 1.156 times bigger when the menu opened (box 103 -> 119 px at 640 wide).
`SetCamera` also replaces the title y scale by the menu one, so the logo is identical before and after. The title scene is shown
16 % closer than the artists made it. Switch: `FixTitleAspect`.

The menu zoom is not a constant: every camera projection is baked from the main camera struct (`dword_925164`; `sub_5ED540` ->
`sub_604A80`: y scale = cot(fov / 2) with the field of view at `+0x40`, x scale = y scale * the aspect at `+0x44`), the title camera
at the 4:3 values and the menu camera is the live one. `SetCamera` therefore takes `1 / tan(cam[16] / 2)` from the live camera
(fallback: `flt_80B748[5]`, the projection `sub_5ED540` last built), applies it only while the game's widescreen layout flag
(`byte_8668D7`) is on and the projection was baked narrower than the screen, and sets x from the real ratio (`CurrentAspect`).

Why it still jumped (measured on the Deck): the title runs with `byte_8668D7` (widescreen layout) = 0, so `sub_565470` gave the live
camera fov 0.75 (y scale 2.5415) and `SetCamera`, gated on that flag, never fired; opening the menu sets the flag and the fov drops to
0.6562 (y scale 2.9379), a 1.156 times jump. `SetCameraAspect` (`src/display/aspect.c`) now uses the widescreen fov on the titles level too.

Dead ends: patching the aspect floats found in the heap (`0x59D8748`, `0x59D8754`) or the finished matrices (`0x280D820`,
`0x2857088`) after the fact only disturbs the characters, the camera is rebuilt from the projection every frame. A centred 4:3
viewport (first version) also works but leaves black bars and needs a black clear of the target.

## Aspect ratio (unreleased)

The game has one setting, `dword_826494` (0 4:3, 1 16:9, 2 16:10, 3 "From Screen Res"; the Video Settings row is `dword_921D04`,
the saved key is "Widescreen"). The class `dev + 0x62C` (nearest of 4:3 / 16:9 / 16:10 for the backbuffer, `sub_6E1D00`) and the ratio
`dev + 0x630` (width / height of the backbuffer) are what setting 3 reads; `byte_8668D7` (widescreen layout) is `class != 0`. Code that
switches on the setting handles 3 with the real ratio (`sub_6DF290`, `sub_40A520`, the logo fade in `sub_4CA5B0`, Bink videos in
`sub_631940`, the screenshot in `sub_6E28E0`), so the mod keeps the setting at 3 (`AspectFrame` writes it and the row's value every
frame) and every ratio is handled the same way. The row itself is hidden (`src/menus/video_page.c`: the draw call at `0x512033` becomes
`HideFsaaRow`, the cursor range follows the rows drawn, and the update wrapper handles the stock toggle row, now index 2, itself). What did not use the ratio:

- `sub_565470(wide)` runs every frame from `sub_492B40` and sets the main camera: aspect `+0x44` (9/16 for any widescreen ratio but
  16:10 when setting == 2) and field of view `+0x40` (widescreen (aspect + 0.75) / 2 = 0.65625 rad at 16:9), and the glyph x scale
  `sub_50E6D0(0.75, 1)` (`flt_8015B4`, 0.75 = (4/3) / (16/9)). `SetCameraAspect` (`src/display/aspect.c`) replaces it: aspect 1 / ratio, the
  widescreen field of view of 16:9 at every ratio (so HUD icons keep their 16:9 size and the world widens sideways), glyph scale
  (4/3) / ratio (the same pixels as 0.75 at 16:9: glyph widths are in screen-width units).
- HUD icons are placed in camera units at depth 1 (`flt_87B938 * x`, +-1 is the screen side at 16:9) and sized in camera units, so with
  the 16:9 constants they are the 16:9 layout, centered, on any ratio. Scaling `flt_87B938` (the canvas `flt_7FC3C4/C8` read by
  `sub_4BADD0`), moving elements to the edges (`HudX`) or changing the field of view all gave gaps between hearts, uneven character
  selector grids or overlaps: group spacing is in the same units that are scaled. Dropped.
- Text lines are anchored in screen-width units (x = 0 middle, edges about +-1). Every line goes through `sub_50C780` (79 callers);
  `DrawTextStub` (entry patch, 10 bytes: `mov eax, 141Ch; call __chkstk`) pulls the x anchor in by (16/9) / ratio, so text keeps its place
  next to the icons. The coin and stud counters place their icons from the measured text width `flt_921D00` (read at `0x45B847`,
  `0x45B8CB`, `0x4B81E5`, `0x4B8285`); those reads are scaled back to the 16:9 width (`TextWidthAt16To9`), or the icons sit on the digits.
- Dead ends: a ratio-fitted backbuffer with a letterboxed Present (bilinear stretch at non-integer sizes left dark edges on icons, and
  bars were not wanted); 21:9 / 32:9 rows in the menu (6 patches of the row, redundant once the real ratio is used);
  `dbl_7516A8` (0.8) is a pooled constant with 61 unrelated users, not the HUD scale.

- Flying studs: the sprite effect records (276 bytes at `0x947BC0`, spawned by `sub_560B60`, drawn by `sub_561400`, two calls in `sub_4BAE40`; flags `0x2012D` for a stud, `+216`; active byte `+248`; progress floats 47 / 48; end 34..36, start 37..39, current / start on the HUD plane 40..42, scales 43..46) start at the stud's world position, which the game turns into a screen fraction (float 40, +-1 at the screen sides, fixed for the flight) and then draws through the HUD mapping (HUD x * `flt_87B938`), the 16:9 one. On another ratio the start was compressed or stretched sideways. `FitStuds` scales float 40 and the start size, float 46 (also a fraction of the screen width: the stud began smaller than the one on the ground), by ratio / (16/9), once per record value; y (a fraction of the height) and z (the HUD plane) do not depend on the ratio (`ProbeEffects` logged the fields; the 16:9 and 21:9 logs differ only in that value). Not verified in game.

- Cutscene field of view (`CutsceneFOV`): during a cutscene the camera is set by `sub_40ADE0` (custom field of view flag `byte_921359`, lens `flt_921360`),
  not by `sub_565470`: `sub_5D6CC0` turns the lens (focal length) into radians (x87 return value) and the result is scaled by `(4/3) / sub_40A520()`
  (`0x40AF3C`; `sub_40A520` returns the ratio of the setting, with setting 3 the real one). That keeps the horizontal view of 4:3 and a wider
  screen crops the top and bottom. `CutsceneRatio` (`src/display/aspect.c`) replaces the call and returns at most 16/9, so the vertical view of 16:9 stays. Found with
  a gdb watchpoint on `cam + 64` during `Negotiations_Intro` (writers: `0x40AF37`, `0x40AF51` and our own `SetCameraAspect`). `SetCameraAspect` itself used the
  lens value (45.5) as radians in this custom field of view path, because it ignored the x87 return of `sub_5D6CC0`; the camera was rebuilt from the
  right value by `sub_40ADE0` before drawing, so it was not visible. It now uses the return value. `ProbeCamera` logs `cam[16]` / `cam[17]` and the projection scales.
- Wide HUD (`HudWide`): the per-player HUD `sub_4B9110` (called from `sub_4BAE40` at `0x4BB17B`) places each side element at a fixed `x = +-const`
  (portrait 0.775, hearts 0.65, counters 0.61 / 0.65 / 0.685, +-1 is the 16:9 side) through `sub_55B830` (x second argument), `sub_50D910` (second),
  `sub_552C10` (first) and `sub_4B88B0` (first, the player is in EAX), plus text through `sub_50C780`. Each of those call sites gets a thunk that
  passes x through `MoveHudElement`: an anchor with `|x| >= 0.4` moves outward by `ratio / (16/9) - 1`, a rigid shift, so spacing inside a group is kept (the
  earlier attempts changed the constants, which the code also adds together). Text is shifted only for calls made by `sub_4B9110` itself (return address
  check in `PlaceText`): the join prompt is drawn from inside `sub_4B88B0` from an anchor that already moved. The flying effects interpolate from
  `r[40]` to `r[34]` (flag 8) and `r[34]` is the counter icon, so `FitStuds` shifts it the same way (logged: end -0.983 = -0.65 - 0.333 at 21:9).
  Not touched: centered elements, the character selector, the free play and pause screens. Checked at `ForceAspect=2.37` on the Deck (stretched picture).

- Wrapped text: `sub_50D910` (80 callers; hints, descriptions, HUD labels) breaks lines at a width in screen-width units (argument 12 times
  `flt_8015F0`, or `flt_8015BC` when not positive) compared with measured glyph widths, which carry the glyph scale `(4/3) / ratio`. The width
  did not, so lines grew past their 16:9 length (a hint: anchor `0.09 - 0.775`, width `2 - (x + 1) - 0.15`, right end past the edge at 21:9).
  `DrawWrappedStub` (entry patch, same shape as `DrawTextStub`) scales the width by `(16/9) / ratio`.
- Control Setup (`sub_422730`, menu page 21, table entry at `0x7FAF3C`): text goes through `sub_422340` -> `sub_50C780`, the dead zone bar
  (row type 2) through `sub_420920`, raw vertices in screen-width units, so only the text was pulled in. The call at `0x422E5F` scales the
  bar's x and half width (mode 1 of `sub_600B20`: vertices are NDC, x = 0 the middle).
  The bar's axis and 40 ticks are a plain `D3DPT_LINELIST` through `DrawPrimitiveUP` (`sub_607D70` type 14, `sub_607880` case 0xE,
  24-byte vertices) on an untextured material (`this + 3772`, made in `sub_420220`): one pixel of the backbuffer. With Render Scale
  above 100 % the backbuffer is larger than the window and the stretch at Present dropped them (reported; the bar's quads stayed).
  `DrawBarLinesStub` replaces the line block (`0x420A45`..`0x420C19`, resuming at `0x420C1A`; 12 bytes of stale vertex arguments are on
  the stack at entry) and `DrawBarLines` draws the same lines as quads (type 13 strips, the background's path), `ceil(scale)` backbuffer
  pixels thick. Not verified in game. Other one-pixel line draws of the game (`sub_607D70` type 14) have the same weakness.
- End of level stud tally (`sub_45B290`): per-player counts at `+-0.75` times a fly-in scale, icon `sub_552C10` at `0x45B5F8`, digits
  `sub_482F40` (3D text, x third argument) at `0x45B689`; with `HudWide` both x are scaled by `(0.75 + shift) / 0.75`.
- The other status screen stage (`sub_460700`) draws each player's count at the HUD's own x: icon `+-flt_7FC2E0` (0.65) through
  `sub_552C10` at `0x4609BD`, digits `+-flt_7FC2EC` (0.61) through `sub_50C780` at `0x460A48`. Both calls shift x like the HUD.
  The other reads of `flt_7FC2E0` (`0x46B396` in `sub_46B1D0`, `0x46D06A` / `0x46D099` in `sub_46CF10`) are the end x of flying studs
  spawned through `sub_560B60`, flags `0x2012D` (picked up) and `0x12D` (paid out in a lump, `sub_46D270`). `FitStuds` tested
  `0x20001` and skipped the lump ones (start not scaled, end not shifted); bit `0x20000` only picks `sub_552D10` over `sub_552C10` in
  `sub_561400`, so the test is now `0x12D`. Not verified in game.
  In the `sub_570BB0` mode (level `dword_951364`, `dword_93B2A8`, level flag `0x100` or area flag `0x400`) the counter is the centered
  total of `sub_4B80E0` (text at x = 0, icons at the text's half width, read through `LoadTextWidth`); `sub_46AF00` rewrites the
  flight's end to `flt_87B9AC[player]` every frame, which is nearer the middle than `NEAR_MIDDLE`, so it stays.

`FixAspect=0` (Tweaks page row, live) makes `SetCameraAspect` replicate `sub_565470` (aspect 9/16, or 10/16 for setting 2; field of view and text scale as the game has them), `CurrentAspect` return the game's own ratio, the text hooks and `AspectFrame` do nothing, and the Aspect row drawn again (`DrawAspectRow` in `src/menus/video_page.c`; the Video Settings row indices after it shift by one).

`ForceAspect` (ini, debug) replaces the real ratio, class and mode, so the layout of any ratio can be seen on any screen (stretched).

## Sound effects (read for the Linux footstep crackle, cause not found)

Footsteps crackle on Linux (Wine / Proton) without the mod too. The path, read statically, nothing patched:

- DirectSound. `sub_696D00` creates the device (`DirectSoundCreate8`, cooperative level 2), sets the primary format to 44100 Hz stereo
  16 bit and the listener to position 0, front (0, 0, 1), top (0, 1, 0).
- A loader thread (`sub_697BC0`) loads each WAV into a master buffer (`sub_696FA0`): `DSBUFFERDESC` flags `0xB8` = software, 3D,
  frequency, volume; the format comes from the file, its sample rate is kept at `sample + 1032` (records of 1036 bytes at `dword_2973954`).
- A one-shot (`sub_681F40(name, position)` -> `sub_650F20` -> `sub_698100`): the game computes its own distance fade (`sub_6977B0`),
  duplicates the master buffer into one of 32 voices (`sub_697470`, `DuplicateSoundBuffer`), asks for the 3D interface and sets max and
  min distance 1e9, mode head relative and the listener-relative position (`sub_697880`, all immediate), then `SetVolume`,
  `SetFrequency` and `Play` (`sub_697580`). DirectSound's 3D is used for the panning only.
- The frequency is `48 * (rate * pitch / 4096) / (rate / 1000)` in integers (pitch 4096 = 48 kHz, the PS2 unit), so a 22050 Hz sample
  plays at about 22093 Hz: every one-shot is resampled, on Windows too.
- `sub_698CC0` (every frame) releases a one-shot voice when `GetStatus` no longer says playing (3D interface, `Stop`, `Release`).
  A playing one-shot is never updated. Voices 32..63 are the looping ones.

Wine's resampler, volume and 3D panning are not the cause: a test program with these calls and `FS_JWalkM1.wav`, 60 steps with random
pitch and position, recorded from a null sink (Wine 11.23), differs from an ideal conversion by -54 dB. With busy threads on the same two
cores some steps get gaps, so late mixing is the suspect, not proven in the game. The number of gaps varied from 13 to 50 of 50 between
equal runs, too much to compare `PULSE_LATENCY_MSEC` or a longer `IAudioClient` period. Next: a recording of the crackle in the game.

## Loose-file overrides

The resource VFS has four entry points that need the same `mods\` lookup. `sub_4FA3F0(path, mode, archive, flag)` is the central open and covers ordinary handle reads. `sub_4FD5D0(path, out, capacity)` tries the archive full-file reader `sub_4FB960` before calling that open, `sub_4FA690(path)` returns an archived entry's size before opening anything, and the WAV loader `sub_69A460(this, archive, path, format)` opens the DAT directly after finding the member offset through `sub_4FA740`. `src/mods/mods.c` detours all four. An override uses the original routine with the loose path and no archive, preserving the game's own loose-file handles and bookkeeping.

The mod folder comes from `GetModuleFileNameA(NULL)`, not the ASI path (which may be `scripts\` or `plugins\`). Resolution checks immediate `mods\<mod>\<path>` folders in the configured priority order (case-insensitive A–Z by default); loose files directly under `mods\` are ignored. The dedicated Mods menu entry shares the spare `0x406` native page with Tweaks, selects its contents before opening it, and moves folders with Left / Right. Its list reuses the Extras scrolling model: `menu+152 = -selected_row * flt_800994 * menu+144`, with row alpha faded between `flt_7FACD0` and `flt_7FACD4`. The pipe-separated order is saved as `ModPriority`; saved folders keep their order on restart, missing folders are dropped and new folders append in sorted order. Overrides do not need a DAT counterpart, but the game must request their path. No DAT parser is involved.
