# Patch notes

Why each patch exists and how the game code around it works, by source directory. `sub_`, `dword_` and `flt_` names are IDA names. How it was all found is in [REVERSING.md](REVERSING.md), object classes in [CLASSES.md](CLASSES.md).

## Frame rate

`src/framerate/`

Replacement for "mov eax,[eax+8]; mov [esi+168h],eax": eax = refresh override or the desktop refresh, store it, resume at the jz that follows. pushfd/popfd keep the flags that jz depends on.

Jump. The game integrates the jump with the frame time. At high frame rates that has two effects:
- the first frame lifts the player by only speed * dt (0.002 at 1000 fps instead of 0.038 at 60 fps). Standing on a platform (the pallet in Episode VI "Speeder Showdown") the contact test still counts that as "on the platform" and cancels the jump on the next frame;
- the apex is v^2 / 2g + v dt / 2, so it is lower than the 60 fps apex the levels were built for. When a jump impulse is applied (vertical speed suddenly >= 1, from rest or falling) the player is lifted at once by the 60 fps first-frame lift and the speed is chosen so that lift + v^2 / 2g + v dt / 2 equals the 60 fps apex. The gravity is the character's own (physics block +36).

Collision tolerances are meant for 1/60 s steps.
- "Very close distance" is a fraction of the step (the hit time t = d0 / (d0 - d1) is a fraction of the movement vector): 0.5 % of a 60 fps step is 1e-4 units, 0.5 % of an 850 fps step is 7e-6, below the float resolution at the hero's coordinates. The fraction grows as the step shrinks so that the gap in world units stays that of 60 fps.
- The fixed push-out offsets are world units added per contact, i.e. per frame: they shrink with the step.

Per-call damping of the hero physics. These multiply a stored value by a constant on every call, so the decay per second depends on the call rate. Raising the constant to the power dt*60 gives the same decay per second at any rate. The steps below 1/60 s only; longer steps behave as in the original.

sub_59BD40: the timer +3524 (hero pushes against a wall candidate near the ground; at 0.25 the wall-push state starts) gains dt * (2 / dt / 30) = 2/30 per CALL when dt <= 1/30, so it fires after 4 calls: 67 ms at 60 fps but 5 ms at 850 fps, e.g. when a jump only brushes the log. 4*dt per call is the same 2/30 at 60 fps and the same 67 ms at any rate.

Per-call additions and decays of gameplay code, found by the whole-loop audit (docs/AUDIT.md). Each site loads a constant from memory; the operand is redirected to a variable holding the constant times the step scale (or raised to it for a decay). Sites are verified by opcode and constant address before they are patched.
- 4EB408: lightning arc, +-flt_8002D0 added to the hero's x and z velocity on every call (sub_4EAF30)
- 620911 / 620D11: -16 / +16 angle units added every call (sub_620870 / sub_620BF0), followed by an int conversion that has to keep the fraction (calls 620929 / 620D1E use the scaled dither)
- 631774: overlay timer reduced by 33.33 ms on every call (sub_631440)

Pushes added to a velocity on every call while two objects overlap: sub_58E4E0 (hero knockback) and sub_42C740 (object pushes player). The amount is loaded from the stack; the stubs scale it by the step.

Byte counters changed once per call. g_ticks (60 Hz ticks in this frame, 0 on most frames at high fps) says how many times the call would have happened at 60 fps. sub_4802E0 counts +4231 down from 50; sub_54EA40 moves +1972 by +10, -10 or -20.

Floor buttons (sub_557B90, 0x557FEC): "if (hold timer <= 0) release, else timer -= dt" runs once per call, and the release only sets the animation speed; the animation step runs before the obstacle class in the frame, so the button leaves the pressed state two calls after the timer reached zero: 33 ms at 60 fps, 3 ms at 600 fps. The game is balanced on that lag: the five buttons of the Death Star Escape row, 0.5 units apart, are crossed by the cart (1.8 units/s) in 1.111 s, the hold is 1.1 s, and only the 33 ms lag makes all five lit at the same time. The release now waits until the timer is
-(2/60)(1 - min(1, 60 dt)) (0 at 60 fps, 33 ms minus the two calls of lag at high rates), mode 2 only, so the lag is 2/60 s at any rate.

Rope / zipline grab (sub_4D6060, 0x4D6DBA..0x4D6DDD) is deliberately NOT patched: "rope vector = 0.9 * (a - b), height += 0.5 * hero+180" looks like a per-call decay, but it runs once, when the hero grabs the rope (the state is set to 71 just before, and the vector is assigned fresh at 0x4D6D8D), so it is the same at every frame rate. Scaling it with the step (1.2.0 to the version before this fix) changed the rope's rest offset at frame rates above 60 fps and the zipline carried the hero further.

Loose building-block pieces (GizBuildit, update sub_5912E0 via the class dispatch sub_559CD0): each piece that is not twitching rolls "random < p" on every call, p = 0.001 to 0.1, and twitches for 0.2 s on success, so the pieces on the ground twitched about 14 times as often at 850 fps. The roll's random number (call at 0x591F2B) is replaced by one that always fails on frames without a 60 Hz tick (g_ticks), so the roll happens 60 times a second.

Spinner sparks (class "Spinner", update sub_5568E0 with the 772-byte crank records, flags +172 & 0x22): every call rolls "random < 2048 of 65536" and spawns two effects at the crank on success, about 2 a second at 60 fps and 26 a second at 850 fps. Same fix as the building blocks: the roll can only succeed on frames with a 60 Hz tick.

Wall levers (gizmo class "Lever", render-prep hook sub_4903F0, called once per rendered frame, not per game update, so LogicHz does not reach it): an idle lever rolls "random < 2048" on every call (call at 0x49069A) and on success wobbles its handle for 0.15 s, so a lever at 850 fps wobbled about 26 times a second instead of 2. Same gate as the building blocks.

Found by scanning every call of sub_54FA60 in the exe (docs/CLASSES.md), same shape, outside the class hooks: 0x59C85A  hero turning a crank (sub_59BD40): "random < 2048" puffs sparks / sound (sub_554D70) on every call it does not turn; 0x4EA11C / 0x4EA43A  Force Lightning (sub_4EA110): screen shake "random < 2048" and pad rumble "random < 4096" every call; 0x547D80  ambient sound (sub_547D70): "random < 1024" every call once its 3-5 s cooldown has run out. All four treat a failed roll as "do nothing", which is what RandomOnTick returns on frames without a 60 Hz tick.

The "HatMachine" class (render-prep hook sub_472FE0) is a copy of the same code: roll at 0x4734A9, 0.15 s wobble.

sub_5A1480(anim, offset) adds a vector to the current position of an animated object (read the matrix, add, write it back). sub_468B50 (gizmo class with the "LegShake" animation objects) calls it on every call: a random +-0.025 shake per axis and the stack height, three sites. Per call, so the shake grew with the frame rate. The three calls now go through ShakeOnTicks, which makes it once per 60 Hz tick (g_ticks times). The other callers (sub_467200, sub_4688C0, sub_467580) place objects once and are left alone.

Speed boost +3448 of sub_4AC620 (a rate multiplier 1..5 on the velocity lerps). It ramps up by 5 per second, but on every call where the ground gate fails it was set straight back to 1.0, so a ground flag that blips for one call (1/850 s) threw away what 0.8 s of contact had built. It now drops by 240 per second (a 1/60 s blip still ends at 1.0, as at 60 fps). Saber clash push, sub_49FA50: table[+24] * direction is added to the other character's velocity on every call while the sabers overlap; scaled by the step like the other per-call pushes.

sub_54FB40(cur, target, rate) is the game's smoothing step used by 80 callers (hero velocity, cart/pushblock momentum, camera ...): cur + (target - cur) * min(1, dt * rate). That explicit Euler step converges faster than the exponential e^(-rate*t) it approximates, and the more so the larger dt is: 4 % faster at rate 5 and 21 % faster at rate 20 with dt = 1/60. Everything was tuned at 60 fps, so at 850 fps the hero accelerated visibly slower (the Death Star Escape cart takes 20 ms longer to get going and misses the 1.1 s window of the five floor switches by 10 ms). The step now keeps the per-second decay of the 60 fps version: 1 - (1 - rate/60)^(60 dt).

Particle emitter sub_410A10: lifetime counters +268 and +280 drop by one per call and the path position +216 moves by flt_7F15DC per step. The counters drop only on frames with a 60 Hz tick (as many ticks as the original frame would have counted, one at most), the path step shrinks with the frame time.

sub_550100 (heading approach) truncates rate*dt to a whole number of angle units each call. With small steps that loses up to a unit per call, or all of it: at 850 fps a turn slower than 850 units/s (4.6 deg/s) never happens. The fraction is kept in expectation by rounding up with a probability equal to it.

sub_550070(from, to, rate): moves a 16-bit angle toward the target by (to - from) * min(1, dt * rate) and returns the result as an integer (the step fraction matches the 60 fps response per second, see below). The original truncates, so with small steps a positive delta never moves (it stalls up to 1 / (dt * rate) units short) and a negative delta always moves a whole unit. Same rounding as above: the mean step is exact.

At 60 fps the step is the fraction rate/60 of the gap. Below 1/60 s the same response per second is 1 - (1 - rate/60)^(60 dt); dt * rate alone lags for big rates (a rate of 60 or more snapped at 60 fps).

Same, for the many "(int)(rate * dt)" truncations spread over the game (28 call sites of sub_6E6B90 that take a dt product). The value is proportional to dt, so what it would have been at a 1/60 s step is known. Where that is below 1 the original always truncated to 0 (also at 60 fps): that behaviour is kept. Where it is 1 or more, the fraction is carried on average instead of being lost.

Debug (ProbeSweep=1): trace of the swept collision for player 1, to compare frame rates. Logged: the step asked for, the contact that was found (hit flag, type, normal) and where the sphere ended up.

The walk/air speed eases to its target by SMOOTH60 of the gap per 1/60 s (0.2 of 1.2), a fraction that scales with the step. Against a wall the speed that enters the sweep settles at f*v/(s + f*(1 - s)) with the blend s; the 60 fps value (s = 1) is f60*v. s is lowered so that both agree (measured: 0.172 instead of 0.200 with s = 60 dt; 0.19 instead of 1/6 fits the measured jumps).

Step-up probe. sub_68EE40 drops a copy of the hero's ellipsoid by a fixed 2 * step height (0.2) to find the ledge under it; the hero is snapped onto it if it is within half a step (0.05) of the hero. The sweep stops short of the surface by "veryClose fraction * vector length" plus the push-out offsets. Both are scaled for vectors of move * dt, but this vector is a fixed length: at 850 fps the probe stopped 0.014 above the ledge instead of 0.001, so the hero had to rise 0.013 higher before the step-up fired (the apex of the jump on the fallen tree of Episode VI is 0.014 short of it). The probe runs with the 60 fps tolerances.

Frame limiter sub_4FD050 aims at max(refresh, limit) (the 85.0 constants, redirected to the MaxFPS value), so a limit below the refresh rate was ignored. Its four calls of the refresh getter return min(refresh, limit) instead: a limit under the refresh rate then wins, the other cases come out as before.

Trails (the lightsaber streak). sub_5A3730 adds one segment per call, each living 0.25 s, from a pool of 128 segments; the saber code calls it once per frame. At 60 fps that is 15 segments per trail, at 850 fps 212: the pool ran dry during the first swing and the trails never came back (the segments were left unreachable: free list empty, no active trail). A frame without a 60 Hz tick only marks the trail as still in use (field +16, and the colour field +24 which the full call sets as well) instead of adding a segment.

Particle rates. sub_62C350(rate, dt) rolls how many events a rate per second gives in one frame, and each event emits particles over a window of one frame (sub_656DC0 passes the frame time flt_8108E4 as the window: 30 x count x dt particles). The roll shrinks with the frame time and so does the window, so the particles per second fell with the frame rate: 14x fewer at 850 fps. The rolls that feed an emitter use the time of one 60 Hz frame at least, as at 60 fps. sub_62C300 is the same roll with the rate per 1/60 s: the astromech hover flame is exactly one event per frame at 60 fps and became a coin toss per frame above it.

One-shot bursts. An emitter call makes 30 x count x window particles (sub_6561D0) and the window is the frame time, which is right for a call made every frame and for the rolls above, but a burst made once per event shrank with the frame: 4x fewer particles at 240 fps. Those calls run with a window of one 60 Hz frame at least.

Effects tied to animations (sub_62C7E0 walks the effect records of the playing animation). A record emits every frame (flag 4), every frame of a time range (flag 8) or once when the animation passes one of its two event times; it has a rate (record + 16, rolled as above) or a fixed count (byte + 27). Only "once" with a fixed count is a burst: the check that picks rate or count sets the window for the record, and the call of sub_62C7E0 puts the frame's window back.

Hatches for small characters (sub_4CE830, state 15). While the character crawls along the hatch's path the code, every frame, pulls the position toward the path point (sub_54FB80, rate 10), asks for the floor there (sub_5506F0 -> sub_6729E0) and puts the character on it, plus a rise of 0.0025 over the crawl. The floor query returns the floor at or below the asked height unless there is a walkable surface above it within 5 units with no ceiling between, which it prefers. The path points lie a little under the floor, so at 60 fps the pull (1/6 of the way per frame) keeps the asked height under the floor and the floor itself is the surface "above". With a short frame the pull is too small to beat the rise, the height ends up on the floor, and the query answers with the next surface up: in the secret room of Escape From Echo Base that is the top of the dome, where the character is stuck. The height that goes into the query gets the pull of one 60 Hz frame; the sideways motion is left as it is. Measured in that room (ProbeHatch): the tunnel floor is at 3.719, the path at 3.726, and in a strip about 0.006 wide at x = 53.33 the query finds no tunnel floor and returns the tunnel top at 4.093. On the dome side of the strip nothing blocks the step up, so once the character is up there the query keeps answering with the top. At 60 fps a frame lands in the strip on about half the crossings, at 850 fps on every one. CrawlFloor keeps the last floor when the answer jumps up by more than MAX_FLOOR_RISE in one frame and lies that much above the path: a crawl climbs a slope by a few thousandths per frame, never by a tenth.

Debug (ProbeHatch=1): one line per crawl frame. from = where the last frame left the hero (y = floor result + rise unless something moved it since), to = path point, ask = height the floor query gets, floor = last query result.

sub_54FA60 (random 0..65535) for the twitch roll: a number that is never below the chance when there was no tick.

60 Hz step count of the logic frame. sub_686950(1.0) (script/effect timeline) is called once per frame in the original, here once per 1/60 s of real time, however many frames that takes. The foliage systems that follow it in sub_491D50 are written the same way (per-call phase counters, fixed lerp factors, unit-step springs and call-counted timers), so they run g_ticks times per frame as well, which is exactly what they did at 60 fps. Counted before every logic frame and not in TickScripts: the game skips that call while it is paused, and the render hooks (lever, hat machine) that roll on g_ticks then kept the last value, a roll on every frame or none.

Debug (ProbeAnim=1): once per second, per animation list handed to sub_5F4B90, how often it was stepped and the sum of the step argument (dt * 60). A list stepped once per frame with dt*60 shows ~60 per second at any frame rate; more means it is advanced from more than one place.

Game logic rate. The game's update (sub_491D50: input, movement, collision, effects) is written for frame times around 1/60 s. With tiny steps its contact handling breaks: at 850 fps the hero reaches the fallen tree of Episode VI "Speeder Showdown" but does not slide up its rounded top as it does at 60 fps, and per-frame constants (idle drift, grass wobble) run too fast. The update therefore runs at most g_settings.logic_hz times per second with the accumulated frame time; drawing and presenting still happen on every frame, so below that rate nothing changes.

Presses and releases are one-frame pulses. Game pads: the per-frame device poll sets word 5 (pressed) and word 6 (released) of the raw device record (0x917000 + 132 * dev) and clears them on the next frame; the translation into the player's buttons happens inside the game update. Keyboards: key messages. A frame that carries any such pulse always runs the logic, otherwise most presses would fall between two updates.

Debug (ProbeButtons=1): obstacle records (160 bytes, list of the current group at game+10952) of type 2 and 6 (buttons). A line whenever one changes: triggered flag +152, animation state (*(+52)+12: 0 up, 1 pressing, 2 down, 3 releasing), hold timer +64 of +60, trigger object +56, flags +156.

Debug (ProbeLever=1): while player 1 is in the lever state (id in dword 0x802850) a line per frame with the crank angle of the object (+124, 65536 per turn), its previous angle +128, flags +132 and the hero's grip state.

The game's limiter sleeps whole milliseconds (truncated), so it overshoots: a limit of 90 gave 97 fps. This waits for the rest of the frame period once per frame: Sleep(1) while more than 2 ms are left, then a spin on the performance counter. It only ever adds time, so a limit above what the game itself allows changes nothing.

## Aspect ratio and HUD

Source: display/aspect*.c, dead_zone_bar.c, flying_studs.c

Aspect ratio: the layout follows the real shape of the backbuffer, whatever it is (4:3, 16:10, 16:9, 21:9, 32:9, a window). The game knows one setting, dword_826494: 0 4:3, 1 16:9, 2 16:10, 3 "From Screen Res" (class dev + 0x62C and ratio dev + 0x630 from the backbuffer; every code that switches on the setting handles 3 with the real ratio: sub_6DF290, sub_40A520, the logo fade, Bink videos). The setting is kept at 3. The pieces that did not use the ratio are replaced:
- sub_565470 (called every frame, sets the main camera) used 9/16 for every widescreen ratio but 16:10, and the width of every glyph (sub_50E6D0) was the 16:9 value 0.75: SetCameraAspect takes both from CurrentAspect(). UI (HUD icons, text, character selector) is placed in camera units at a fixed size, which is the same number of pixels at the same screen height, so with the 16:9 constants (vertical view, text scale) it is exactly the 16:9 layout, centered; only the world widens. 16:9 is the base at every ratio. A 4:3 screen keeps the game's own 4:3 layout. Two options widen more: CutsceneFOV (a cutscene keeps its 16:9 vertical view instead of cropping top and bottom) and HudWide (the corner HUD moves out to the edges of a screen wider than 16:9).

Width / height the picture is laid out for. With FixAspect off: what the game's own setting says (sub_6DF290).

A stud flying to a counter: 0x2012D picked up (sub_46B1D0), 0x12D paid out in a lump (sub_46CF10); bit 0x20000 only picks the draw call.

Debug: the sprite effect records (276 bytes, sub_560B60 / sub_561400): flags +216, progress +188 / +192, positions at floats 34 (end), 37 (start), 40 (current), scales at 43..46.

Debug: the main camera (fov cam[16], h / w cam[17]) next to what sub_5ED540 last built from a camera (flt_973728, flt_97372C, y scale flt_97313C, x scale flt_966378).

Menu pages that take the HUD's place (sub_4BAE40 skips sub_4B9110 for them) draw the two corner portraits themselves at x = +-flt_7FC31C, the HUD's portrait anchor, with the texts under them: pages 8 (sub_497000), 12 (sub_4265A0), 13 (sub_496650), 14 (sub_4967B0) and the character select pages 15..17 (sub_47B160, sub_47B450 and the Free Play one, sub_47BB70, which also fly the chosen characters to and from the corner). The end of level screen is one of them. Their loads of the constant read this copy, which HudWide moves outward like the HUD's portraits. The page table is at 0x7FACEC: 28 bytes per page, id at +4, draw function at +12. The hint (sub_457F70, an icon and its text placed from the same constant at 0x457FE9) is left out: it stays in the 16:9 middle.

The button hints of those screens (Accept / Back, sub_4B79A0, used by 9 screens) sit in the bottom corners at x = +-flt_7FC350.

sub_457F70 slides its icon in from x = -1.1, just outside a 16:9 screen: sin(t) * (end - -1.1) - 1.1, with the two 1.1 as pooled doubles. On a wider screen that point is inside the picture and the icon popped up there. The two operands read these copies, which hold the same distance outside the real edge (this follows the screen's shape, not HudWide).

sub_565470 with the ratio taken from CurrentAspect(). Camera: +0x44 is the y / x scale ratio, +0x40 the field of view in radians. Widescreen keeps the vertical view of 4:3 shrunk halfway towards the new ratio (the original's (9/16 + 3/4) / 2 at 16:9).

widescreen: the vertical view of 16:9 at every ratio (the view widens or narrows sideways), so the HUD keeps its 16:9 size

The title ("press any button") runs with the 4:3 layout flag (wide = 0, fov 0.75); the menu then sets wide and the fov drops to the widescreen one, so the logo jumped 1.156 times bigger. The title takes the widescreen fov too.

Text is placed in screen-width units (glyph width: SetCameraAspect's text scale; line anchor: x = 0 is the middle, the edges lie at about +-1), while the icons next to it are in camera units that the 16:9 constants keep centered: on a wider screen the anchors would drift away from their icons. Every text line goes through sub_50C780, whose x anchor is pulled in to the 16:9 width (line contents are laid out from the anchor, so they keep their spacing).

HudWide: an anchor on a side of the screen moves outward by the width the screen has beyond 16:9 (x = +-1 is the 16:9 side).

x points at the x argument of sub_50C780 on entry, the return address is two words below it. Text drawn by a callee of the HUD (the join prompt inside sub_4B88B0) is placed from an anchor that was already moved, so only a call made by sub_4B9110 itself moves.

Wrapped text (sub_50D910, 80 callers: hints, descriptions, HUD labels) breaks its lines at a width given in screen-width units (argument 12, times flt_8015F0; flt_8015BC when it is not positive) and compares it with measured glyph widths, which shrink with the ratio like the anchors do. The width did not: on a wider screen the lines grew past their 16:9 length and a long hint ran off the right edge. The width is scaled like the anchors.

Control Setup (sub_422730) draws the joypad dead zone bar with raw vertices (sub_420920: x, y, z, half width, in screen-width units) under a text column that PlaceText pulls in, so the bar sat beside its column. Its x and half width are scaled the same way.

The bar's axis and 40 ticks are one-pixel D3D lines (sub_607D70 type 14): one pixel of the backbuffer, which Render Scale makes larger than the window, so the stretch to the window dropped them. The line block of sub_420920 (0x420A45..0x420C19) is replaced: the same lines are drawn as quads, a whole number of backbuffer pixels thick and at least one window pixel, through the calls the bar's background uses. args is the function's argument block at that point: x, y (already -y - 0.06), z, half width, height, fill brightness, alpha scale, value.

On entry 12 bytes of the last vertex call's arguments are still on the stack; below them the frame is 0x28 bytes to the return address.

The coin / stud counters place their icons from the measured text width (flt_921D00, in the same screen-width units as the glyphs, so it shrinks with the ratio) in camera units, which do not shrink: the icons would sit on the digits. They read the width at four places (sub_4B80E0, sub_45B290); each now gets it scaled back to its 16:9 value.

Flying studs (sprite effects, sub_561400 draws them from sub_4BAE40): a picked-up stud starts at its screen position, stored as a fraction of the screen (record float 40, +-1 at the screen's sides: the log of ProbeEffects shows it fixed for the whole flight) and flies to the counter's icon. The effect is drawn through the HUD mapping (HUD x * flt_87B938), which is the 16:9 one at every ratio, so on a wider screen the start was pulled toward the middle and the stud began smaller than the one on the ground (its start size, float 46, is a fraction of the screen's width too) and then jumped as it flew. The start x and the start size are scaled by ratio / (16/9) once per record (a record whose value the game rewrote is scaled again; one that is unchanged is left alone). y and z are not: y is a fraction of the screen's height and z is the HUD plane's depth, both independent of the ratio.

A cutscene sets its own field of view (sub_40ADE0: the lens at flt_921360 through sub_5D6CC0) and scales it by (4/3) / ratio, with the ratio from sub_40A520: the horizontal view stays that of 4:3 and a wider screen crops the top and bottom of the shot. The ratio is held at 16:9 from there up, so the vertical view stays that of 16:9 and the shot widens sideways, like the gameplay camera.

The per-player HUD (sub_4B9110) draws every side element at a fixed x = +-const through a handful of sprite calls; each of those calls gets a thunk that passes its x argument (the first or the second stack argument) through MoveHudElement. An element moves as a whole, as its parts are placed relative to the anchor. Text goes through PlaceText.

The end of level stud tally (sub_45B290) draws each player's count at x = +-0.75 times its fly-in scale, next to the corner portraits (sub_485030, +-flt_7FC31C) that HudWide moves: the icon through sub_552C10 and the digits through sub_482F40 (x is its third argument). Both x are scaled so that the end position moves out by the same distance as the portraits.

The other status screen (sub_460700) draws each player's count like the HUD does, at the HUD's own x (icon +-flt_7FC2E0 through sub_552C10, digits +-flt_7FC2EC through sub_50C780), outside the HUD pass: both calls move like the HUD's.

The opening quote of the boot sequence (sub_54BF20) is drawn straight by the engine's wrapped text (sub_5F69C0) with the 4:3 glyph scale, before any camera exists to set the text scale: wider screens stretched it. Glyph width, anchor and wrap width are all in screen-width units, so all three shrink by (4/3) / ratio and the 4:3 layout stays in the middle.

## Window and render scale

Source: display/window.c, display/render_scale.c

Render scale by backbuffer size: the present parameters of a windowed device get the video mode's size times the scale, so the game itself runs at the larger size (every effect, depth buffer and HUD agrees on it) and Present stretches the backbuffer to the window. sub_6E3940 copies the mode's width and height into the parameters (+138h, +13Ch); the copy is replaced by a call that scales them. Flags are kept: a jz further down still tests the compare before it.

The game treats the backbuffer size as the window's size: sub_6E1B70 looks up the video mode for it and, for a windowed device, writes that size back into the mode table (so Video Settings showed the multiplied size and every reset multiplied it again), and sub_6E3940 stores it as the saved resolution. These three calls get the unscaled size instead.

A new render scale: the device is reset with the new backbuffer size (borderless instead of fullscreen when scaled).

The first device is created by sub_6E42D0 (called from sub_6DF080), and its "windowed" flag starts at 0: the game always opens in exclusive fullscreen, whatever the mode is set to, and the mode was only applied by a reset afterwards. A borderless mode is now set up before that first creation, so the window opens that way.

Brings the window to the foreground with keyboard focus (SetForegroundWindow alone is refused for a background process).

Style first, size second: on Windows the style change sends WM_SIZE at once and the game's handler stores the old window's size in nWidth / nHeight, which gave a wrongly sized window (HUD stretched against the backbuffer) until the first device reset.

Sizes the window for the chosen mode and asks the game to apply it with its own device reset (sub_6E3940, what Accept in Video Settings calls). The reset moves the window to nWidth/nHeight/X/Y when the device is windowed; X = Y = -1 centres it.

The style change comes first: it sends WM_SIZE at once (on Windows; Wine defers it), and the game's handler stores the old window's size in nWidth / nHeight, which would replace the size set below and give a small window in the top left corner after the reset.

Leaving exclusive fullscreen, D3D9 puts back the window style it saved when the game went fullscreen (on Windows; Wine does not), which undoes the style set above: the first switch to borderless left a framed window. The window is then set up again.

## Title camera and rendering

Source: display/title_camera.c, probes/

D3D9 device hooks: Present (frame statistics), SetTexture / CreateTexture (button prompts, texture dump), shader constant probe (debug), and the video mode table's refresh rates. The render scale itself is a backbuffer size and lives in window.c.

Debug (ProbeConsts=1): which vertex shader constants change from frame to frame, and how fast. The first value set for a register in a frame is compared with the one of the previous frame; a constant that moves the same amount per frame at any fps is a per-frame clock.

Debug (ProbeDraw=1): per rendered frame, every vertex / pixel shader constant write is recorded in call order together with the number of draws done so far and the shaders in use; three seconds later (starting 8 s after the first frame, three reports 20 s apart) the log lists, per write, which components change from one frame to the next and by how much, with a stable hash of the vertex and pixel shader bytecode and the primitive count of the draw the write belongs to. Run it standing next to the object in question at two frame rates and compare the two reports.

FNV-1a of the shader bytecode, cached per shader pointer; shader objects: IUnknown(3), GetDevice, GetFunction = slot 4.

the translation is in v[3], v[7], v[11] (column form) or v[12], v[13], v[14] (the transposed form D3D receives)

Title screen. While the game shows "press any button" (and the first moments after it) the scene is drawn with the title camera of the level data, a projection with a 4:3 aspect (y scale / x scale = 1.333; the menus and levels have 1.778), so on a wide viewport the logo and characters are stretched sideways. The camera is set up by sub_5FA330(view, projection) from three call sites; while the titles level is current, a projection narrower than the game's menu aspect gets its x scale set to that aspect (a copy is passed), and the title camera's field of view is replaced by the menu camera's, which is the same view zoomed 1.156 times: without it the logo pops bigger when the menu opens. (The cut between the two cameras has no blend, the original did not blend either.) The aspect fix applies to every projection of the titles level that is narrower than the menu aspect, so it also holds if the cameras ever blend.

The menu camera's y scale, read from the game. Every camera projection is baked from the main camera struct (sub_604A80: y scale = cot(fov / 2) with the field of view at +0x40, x scale = y scale * the aspect at +0x44), and the menu camera is the live one, so the title camera's zoom is replaced by the live camera's. Its projection (flt_80B748, [5]) is the fallback.

Effects quality (ini EffectsQuality, read once at start). The effects share one screen copy, capped at 512x512 whatever the resolution is: heat haze and other refraction sample it and the shadow mask is drawn into it. The shadow map is always 640x2048 texels. Both sizes are multiplied. The shadow distance comes from the level data and is doubled for any value above 1; the map has to cover more ground then, so 2 keeps about the original texel density and 4 doubles it.

## Ambient occlusion

Source: display/ambient_occlusion.c

Depth. The game's materials only write a depth target when depth of field is on, so the pass reads the depth buffer itself: the surface at device + 6ECh, which every view binds (sub_6E33A0, sub_6E3650) and sub_6E2170 releases before a device reset, is replaced by one in the INTZ format, which can also be sampled. The first frame after a start or reset only makes the swap. With FSAA on (an old setting, its row is gone) the depth buffer is multisampled and nothing is drawn.

When. sub_4927F0 queues the world and closes its view with the call at 0x492A8A; the HUD (sub_4BBBF0) and menus are later views, so remembering that view's draw list number keeps the effect off them. sub_60AFF0 draws the views, sub_5F02E0 one draw list: parts in the order of their sort key, from all scenes, dynamic objects included. A part names its materials (scene + 50h, first at + 22h, count at + 20h), and the low four bits of a material's flags (+ 40h) are its blend mode: 0 none, 1 to 3 blended, 10 alpha tested. The pass runs after the last part with an unblended material, so glass, glows and particles stay on top of it. Objects made only of blended materials therefore get no occlusion. Bloom and the other post effects (sub_5E6A80) come later.

How. Half resolution: 12 samples around the pixel within 0.3 world units, turned by a 4x4 pattern; then a 4x4 depth-aware average that removes the pattern and multiplies the scene. The projection in use is at 0x280D820 and the viewport at device + 170h: the game creates a pure device (flags 10h | 4 | 40h), on which Windows does not answer GetViewport and other state queries. The scene's alpha is left alone, it holds the glow. The game caches device states, so a state block and the targets are put back afterwards.

## Input

`src/input/`

The game keeps 32 bindings of 4 bytes per device (type, 0, code word), filled from its table of known pads or from what the player set in Control Setup (sub_6D45F0). Entry 23 is Start, the button bit 0x800 (order of sub_6D96B0). The code is the raw button number, the same one the scans report: 7 on an Xbox pad, 9 on most DirectInput pads.

Pads newer than the game are not in its table of known pads and had no bindings: they did nothing until every button was set in Control Setup. Most of them (DualShock 4, DualSense, their copies) number buttons, sticks and D-pad like the Logitech RumblePad 2, which is in the table, so the lookup returns that entry for a pad it does not know that has the parts of a gamepad.

Player 1 follows the device that was used last (keyboard or gamepad). If player 1 is already on a gamepad, other gamepads are left to the game so they join as player 2.

If player 1 gets dropped (controller removed, remote play glitches, ...) the game keeps their device assigned. Its join code only looks at devices that are not assigned to a slot, so the dropped player could never press a button to come back. After a short debounce the slot is unassigned so the normal join works again.

Player 2's gamepad can go away (Remote Play guest leaves, pad unplugged). The game keeps the device assigned to slot 1, so nobody could join as player 2 again. Once the device has been reported disconnected for a short while the slot is released.

One controller can be there twice, as itself and as the virtual Xbox pad of DS4Windows or Steam Input, and either can report a press first. Start on another pad therefore joins only when player 1's pad has not reported Start too within DOUBLE_REPORT_MS. device = pad with Start down or -1; returns the pad that joins or -1. A gap between calls (pause, menu) drops a waiting press.

The game lets any gamepad button press join as another player, while a keyboard has to use F1 / F2. Gamepads are held to the same standard: only Start joins. Devices that pressed something else are left out of the scan so other devices can still be found.

When a gamepad disappears the game re-seats the devices of the players and hands the orphaned player a keyboard layout, so a Remote Play guest who leaves turns into a keyboard player 2. Player 2 should drop out instead: keep slot 1 unassigned and drop the player the way the pause menu's "Drop Out" does.

The pause menu reads its input from the slot that paused. When player 2 drops out (gamepad lost) the game parks player 2 on a keyboard layout nobody uses and leaves them as the pause owner, so the menu can no longer be driven by player 1. Release player 2's slot once their pad is gone and hand the pause menu to player 1.

Devices used on this frame that were not on the last one. buttons = devices with a button or key down, axis = for each device the lowest axis past half way. One "pressed" bit for both is not enough: the triggers of a DirectInput pad (DualShock, DualSense) rest at the end of their axis, so such a pad counted as pressed on every frame and player 1 could never go back to it from the keyboard. Only a lower axis than before counts as moved: a stick (axes 0..2) comes before those triggers (3, 4), and letting go of the stick is no input. A pad that has just appeared only sets what its axes look like at rest.

On a button press the title screen opens the first-time button setup instead of the main menu when the pad has no layout (sub_495770). SkipTitle passes that by, so such a pad reached the main menu and did nothing. The page opens a moment after the press: the same controller may also be there as an Xbox pad, which then has taken over. The main menu is closed first; the setup page opens it again when it is done.

Player 1 is on a pad whose layout is a guess or missing and a pad with a known one was pressed: the same controller seen twice if both are down, and with no layout at all player 1 could not play anyway. Otherwise the other pad is a second player.

Start in the main menu gives a pad slot 1, but nobody plays as player 2 yet, and the join code skips a pad that has a slot: it could not join in the level. The slot is released once, when the first level after the main menu is there. Later levels keep it, there it belongs to a player 2 who goes on playing.

Collect every raw device with a pressed input, then only react to the ones that were not pressed on the previous frame. A key that stays down (a stuck key after a Remote Play guest drops, a held key on another keyboard layout) would otherwise take player 1 back from the gamepad every frame.

One keyboard: a layout id of its own per raw id sent player 1 to a layout that does not exist (raw 13 maps to 14) as soon as player 2 played on the keyboard too.

Start on a gamepad and F1 / F2 are how a second player joins: while they can, the press is left to the game's join code.

Player 1 is on a gamepad and another gamepad was pressed: that is a second player. The game's own join code (sub_427EC0) picks up any pressed device that is not assigned to a slot yet, assigns it and joins player 2, so assigning it here would hide it from that check. Leave it alone.

The join prompts ("Press F1 / F2 or any button to start") come from the game's text data and live in heap memory. While gamepads need Start to join they are rewritten in place (same length or shorter) and restored when the option is turned off.

After WM_DEVICECHANGE the game rescans devices three times, 2 s apart, and never again. The cached lists can be refreshed later than that, so the same rescans are requested again once they hold something new.

## Menus

`src/menus/`

Menus: Render Scale row in Video Settings, the Tweaks and Mods pages, hidden FSAA and Aspect rows, and the Tweaks and Mods entries in the main and pause menu.

Native "Render Scale", "Window Mode", "VSync" and "Effects Quality" rows on the Video Settings page (menu id 0x401), placed just above the Back / Accept row. The page's draw routine (sub_511EA0) draws its rows with sub_50F740, which also counts them for the cursor range; a call is patched in right before the Back row to draw four more. The rows push Back down (see the row indices below), so the update wrapper handles the new row itself and shows the original update routine Back as row 4 again. The stock Aspect row (index 2) is not drawn (HideFsaaRow replaces its draw call, the cursor range follows the rows drawn), so the stock row after it is index 2 and the update wrapper does what the stock routine would do for it itself. Changing the value resets the device with a new backbuffer size (SetRenderScale) and stores the choice in the ini.

"Tweaks" and "Mods" pages: they share menu table entry 0x406, a placeholder with empty callbacks. The row used to open it selects which content the callbacks draw and update.

The FSAA row (first row of Effects Settings) is the Ambient Occlusion row: the render scale supersamples the whole frame, and the game's own multisampling cannot work together with its shadow / bloom targets. The single call that draws the row draws ours, and the update wrapper handles row 0 itself; the other rows keep their places.

The Aspect row of Video Settings: hidden while FixAspect is on (nothing left to choose), the game's own row when it is off.

Move Control Setup, Video Settings and Effects Settings out of the main menu into Options. Options draws its rows with sub_574DE0; its stock rows are volume, subtitles and Back (row 2).

"Tweaks" and "Mods" are drawn right before the last row (Quit) of the main menu and the pause menu. The first inserted row index is taken from the live draw counter, not from the menu's max-row word: the game computes that word once when the menu opens, but the pause menu's optional "drop out" row comes and goes with the second player, which would swap the custom and Quit rows.

Stock rows 2-4 are hidden. Remap every remaining action before Tweaks/Mods: area-specific stock row 5, optional Drop Out stock row 6, then final Quit below.

the Aspect row of Video Settings is gone while FixAspect is on: the layout follows the screen's shape (src/display/aspect.c)

## Button prompts

`src/prompts/`

The Buttons font (dword_921EA4) maps Unicode points U+0531..U+053F to glyph cells of the atlas. Eight more glyphs (PlayStation cross / circle / square / triangle / L1 / R1 / L2 / R2) are added as U+0521..U+0528: the glyph table is moved to a bigger block, the code table gets its unused tail entries, and the font's idea of the atlas size becomes 256x256.

## Cutscene skip

`src/features/cutscene_skip.c`

Cutscene skip: Start brings the running cutscene to its end. The game ends it itself, at normal speed, so its own ending (what follows the cutscene, the transition) runs as after a cutscene played to the end.

Pressing Start during a cutscene skips it: every playing cutscene animation (dword_951C3C[], count dword_951C80) is moved to just before its last moment, so the game's own end-of-cutscene handling (placing the actors, the completion callback, returning control, loading the next level) runs on the next updates.

Bring a playing cutscene animation close to the end of its timeline. The animation update (sub_508340) then ends it the way it does at the end of a normal play: it runs the animation's completion callback (+180, one shot), stops it and lets the cutscene code run its own ending. The earlier "mark it finished" shortcut skipped the callback, which is what the game uses for things that follow a cutscene, so the skipped cutscene could be played again from its trigger box. The actors (the characters, a character that joins the party) are placed by the update steps that do not end the animation; the step that ends it does not place them. So the time stops a step and a half short of the end: the next step places everything where the cutscene leaves it, the one after ends the animation.

Bring every playing cutscene animation of the level to its end. When a step did not end them (force: an animation that never reaches the end by itself, a looping one) they are marked finished instead.

A skip lasts while a cutscene plays and for NEXT_PART_MS after one ends, so the parts that follow it (each one is a cutscene of its own) are skipped too: one press goes to gameplay.

The transition manager (byte_95077C) is the game's own screen wipe, the "Star Wars wipe": +0 = style bits (1/2 = sideways, 4/8 = up and down), +4 = progress (1 = covered, falls to 0), +8 = rate per second, +36 = wipe style in use (-1 = none). A wipe-in (sub_5B11B0(1)) shows the picture that was captured with byte_950740 (taken at the end of the frame) covering the screen and sweeping it away over the live scene. The skip captures the cutscene's last picture, holds it (rate 0) while the cutscene ends behind it, and lets the sweep run once gameplay is back, like the stock end of a cutscene.

The cutscene's music and dialogue are streams of the audio object at 0x924DF8 (two slots). The game stops them with sub_693FD0 (thiscall, one argument) when a level changes; skipping inside a level never did, so the cutscene's sound went on over the gameplay.

## Smaller fixes

`src/features/small_fixes.c`

Astromech droids (type flag 0x40: R2-D2, R4-P17, R2-Q5) jump by hovering. The jump (sub_562570, mode 4) sets the hover phase, byte +3634, to 1 = rising; the gravity code sub_4ABAC0 moves it on to 2 = hovering at the top of the rise, but only while jump is still held, and from 2 to 3 = falling. A jump released before the top (or ended by a ledge) lands with the phase still 1, and the zap sub_4A6160 takes phase 1 as "in the air": it then wants the air attack animation 60 instead of the zap, so action and special did nothing until a full hover moved the phase on. A droid that stands on the ground outside the jump state gets the phase a finished hover leaves. Found by reading the code; not yet tried in the game.

Speed Blur could not be kept off: the start-up code (sub_6DBB30) calls sub_6DB060(1) right after it has read pcconfig.txt, which sets SpeedBlurEnabled (settings + 1110, byte_8264C6) whatever the file said. The call (push 1; mov ecx, settings; call) is removed. That code runs before the window exists and may be over by the time the patch lands, so the value is also read back from the file, found the way sub_6DB990 finds it: the path at settings + 4, else pcconfig.txt in the directory at off_800478 + 172.

Jawas made a menu sound every few seconds: their update (sub_4B3B80, also the type at word_7F1A30) ends with sub_547CB0(character, 0, 0.0), the idle sound routine with sound 0 of the table, where the common update sub_4B6B80 passes the sound and the pause of the character's type (type + 0x24: word +0xE8, -1 = none; byte +0x11E). The call now does what the common update does.

Darth Vader's breathing: his character file lists the loops VaderBreatheLp and VaderBreatheLpFar (same wav) under sfx_misc, which only makes the game load them (list built around 0x4BFB9B). No code, level script, .sfx emitter or level text plays them. LEGO Star Wars II (PC) still has the code, at 0x49A8AC: while the character is Vader and his animation is 1 (idle) or 25 (weaponidle), it plays VaderBreatheLpFar if he is a boss (bit 0x1000000 of character + 0xDCC, set by the script command SetBoss), else VaderBreatheLp. Its audio.cfg gives them "Near 1 Far 5" and "Near 10 Far 50"; The Complete Saga has the same two lines without the ranges, so both would fade from 2 to 15. Breathe does the same with the same ranges (sample + 36 and + 40, plain distances). Here the boss flag is bit 0x8000000 of character + 0xEEC (SetBoss = sub_4448C0) and the animation numbers are the same.

On Dagobah, ai_darthvader.scp still calls SetBoss when Dagobah_D loads and parks Vader at Vader_OffScreen (-8.3, 3.3, -9.1), about 4 units from the fight and 37 from the entrance: the breathing is faint at the entrance and grows on the way to the fight.

The loop is refreshed next to the idle update sub_4B6B80, at both of its per-tick calls: 0x418B98 in the full update sub_416D60 and 0x435465 in sub_434A20, for the frames where a character out of view is skipped (it gets 1 in 10). A loop stops 133 ms (dword_810DC8) after its last refresh. sub_650F20 rolls pitch_rnd and volume_rnd on every call, so both are cleared, or the pitch would change every frame. The id is compared (character + 4196, word_7F199C) and not the sample list, because ANAKIN_VADER.TXT lists the sample too.

General Grievous's sounds: GRIEVOUS.TXT loads GrievRollBack, GrievJumpSlam, GrievX2Slam and GrievSpinBlock (sfx_misc), nothing plays them for him. sub_547F30(character, move) plays the jump sounds (0 jump, 1 double, 2 backflip, 3 lunge, 4 slam) and sub_548020(character, move) the landings (1 lunge, 2 slam, 3 big jump) from the common table at 0x7FC5B8, the same for every character. Both are hooked and give him his own backflip, slam and slam landing; the volume is that of a played character (others get half). GrievSpinBlock is a loop: it is refreshed next to the idle update while his animation (sub_62F1A0(character + 8), names at 0x7FB780) is 26 = block1. The ComboSaber2 effects of that animation are dropped for him where sub_62C7E0 reads the sound of an effect (0x62D290, esi = character). Grv_GrievAngryJump is not his alone, it is every character's big jump landing; Grv_Death is his sfx_die.

The AT-AT standing up: ATAT.TXT loads AT_AT_Activate (sfx_misc), nothing plays it. LEGO Star Wars II plays it when the animation "activate" starts (0x49FBF4), "Near 10 Far 40". Here sub_4327A0(character) starts that animation (128); it is hooked and plays the sound for the AT-AT (id at word_7F1914) with those ranges. Not lost, though LEGO Star Wars II's code also names it: Yoda_IntoHover belongs to the animation "hoverup", which Yoda has in neither game.

Indiana Jones's voice: HANSOLO_INDY.TXT asks for IJ_Grunt, IJ_Hurt and IJ_Death and the wav files have those names too, but Audio.cfg defines IJ__Grunt, IJ__Hurt (with IJ__Hurt2) and IJ__Death, two underscores in the names and in the paths, so neither the sample nor its file is found. sub_6520B0 reads that file line by line with sub_4FC5B0(file) (line buffer at file + 50Ch, calls at 0x6520D0 and 0x6520FE); each line loses the second underscore before it is parsed. Works on a mod's Audio.cfg too.

Source: features/cut_content.c

Battle droid blaster: Audio.cfg still has BDBlast (GLOBAL, so always loaded), but BATTLEDROID.TXT has no sfx_shoot, the word at type data + E4h (-1 = the sound of the weapon, "Blaster"). It is set for every type whose file name starts with "battledroid" before its text is parsed, so an sfx_shoot in the text wins.

Yoda's hover seat: the model SAUCER and Yoda's HOVER animations are in GAME.DAT, but chars.txt does not list the model and YODA.TXT not the animations. sub_6307C0 reads chars.txt line by line; four lines are added at its end (the list has room for 340 types, stock uses 319). A character's text is a string in memory when sub_589410 opens it (call at 0x5896C3, buffer of 4000h bytes at 0x9270B8), so Yoda's lines are appended there. Feeding them line by line does not work: the anim_start handler sub_585760 reads its lines itself. The ghost shares YODA.TXT through txt_file; its own text is parsed second (0x9553D0 set) and gets nothing.

The table at 0x7F17D8 (pairs of pointers to type ids: owner, attachment) makes the level loader sub_489150 and the area loader sub_573CA0 load Indiana Jones's whip with him. A longer copy adds Yoda and the seat. The Cantina loads visitors one at a time (sub_419FB0) and knows only one such pair, 0x7F17D4 and 0x7F17C4, which are swapped for the call while Yoda is there without the seat.

Sitting uses the "extra" animations made for Grievous without sabers: sub_4A9B80 and the jump code sub_562570 ask the callback sub_428EF0 and then take 113 (tiptoe, the only walk Yoda has), 116 (fall), 117 (idle), 120 and 121 (jumps). Getting in and out borrows the names hoverup (72) and hoverdown (73). A lightsaber stays out after a fight, so the switch then puts it away (sub_58D930) and he sits down. The switch is button bit 400h: a click of the right stick on known pads; the game has no use for it. The WASD layout (device 11) binds nothing to it, so on the keyboard the mod reads Y itself.

In the first game the seat was his "jetpack": jump in the air got him in (hoverin), jump while hovering made him jump off with a somersault (hoverout, full jump speed, 0x466870 in its exe) and land with hoverland. Here the switch makes him jump off with sub_562570; hoverland is loaded as 122.

Without the lightsaber the game moves Yoda at tiptoe_speed (0.144, sub_4AC620), so that is changed while he sits: the first game used his run_speed (1.66 there) in thirds of the stick (0x461F60 in its exe). He floats only in the picture: the call at 0x41F523 draws him with a raised matrix (+B8h; +138h is the reflection), 0.175 as in the first game (0x770988). Lowering the bottom of his box (+FF0h) does not work, a character is drawn from there up.

The seat's own animations are the first game's files (Chars/Saucer/*.ani, unchanged, not covered by this project's license), in the folder Saucer beside the game; seat_motion.c reads them. A file is a memory image: its pointers count from the address at +4. For each of 9 channels (position, angles, scales) it has a number or a curve of keys (s16 value, s8 slope, u8 frame) with a scale for each. Without a file the seat shows but does not move. PoseSeat takes time and blending from Yoda's animation state (+8). Pitch, yaw and z are mirrored compared with the files. The Force while sitting is HOVERUSEFORCE, loaded as 115.

On Dagobah he has no seat in Story and Super Story (dword_93B2A4, the game's FreePlay flag, is 0 in both; sub_55C650 starts Super Story and clears it; Free Play and challenges set it): the game keeps its levels Dagobah_A to Dagobah_E at 0x87B238 to 0x87B248 (filled at 0x48EF08), and the mod compares them with the current one. Only the switch and the answer of sub_428EF0 change there, so that the height and speed of a Yoda who came in sitting still go back to normal.

As in the first game a jump throws him off. The game has chosen the seated jump (120) by the time SwitchSeat sees it, so AnimateSwitch replaces that one too.

Yoda's hops: in the first game his update (0x477E20 in its exe) calls the jump function 0x4651D0 with the flags 18h. With the lightsaber out, flag 10h makes him jump without the button whenever he is on the ground (state -1) and the stick is pushed, with a random one of spin, spin2 and spin3 (byte +2000, animations 4, 26 and 33), at run_speed (1.66). This game's sub_562570 has lost that, but YODA.TXT still loads the three as run, run2 and run3 (3, 23, 29). JumpJedi, at the call for Jedi (0x4B364C), presses jump for him and then replaces the jump animation (+7AAh). Jumping he moves at 1.2 (in the code of sub_4AC620) times jump_move_speed_scale (type data + 84h), so that is changed while the switch is on. In the first game a strike during a spin is an ordinary combo, not a lunge: sub_4A10C0 starts one later in the same tick for a Jedi on the ground in state -1, so he is put there. Different on purpose: a switch (button bit 200h, a click of the left stick; T on the keyboard). Blocked on Dagobah like the seat. A spin that ends before he lands turns into FALL, which YODA.TXT marks gun_off (animation flag 400h): sub_58DD90 then puts the lightsaber away, and he walked on. FollowGunMarks, at its only call (0x418F86), skips it in states -1 and 0 while he hops.

There is no reverb code to turn back on, only its switch (see the PS2 version below): the exe has the DirectSound effect GUIDs only as unreferenced SDK constants, no EAX, and no reverb or echo setting in its level keywords. Both places that create its sound buffers (0x69910D, 0x69A03E) pass the flags 0x10080, without DSBCAPS_CTRLFX, so no buffer can take an effect. A video that compares the games (youtube.com/shorts/IXJQihuLY0I) says the cave has an echo and Vader's breathing in LEGO Star Wars II, and that a programming error removed the echo from the PC version of The Complete Saga; it gives no source, but the unused switch below fits. The PC version of LEGO Star Wars II has no effect GUIDs, EAX or reverb setting either, neither in the exe nor in game.dat. Its sound buffers cannot take effects either (flags 0xA0 at 0x59460B, 0xA8 at 0x594B6E), its text, script and sound files for the cave (Dagobah_D) name no echo, its exe never singles that level out, and the cave's three music and ambience files are the same recordings in both games. The PSP version has none either: it never calls the reverb type, parameter and volume functions of sceSasCore, switches the wet signal off at the start (0x4FE0C) and gives every voice an effect volume of 0 (0x4F85C).

The PS2 version of LEGO Star Wars II (SLES_542.21) has the echo. At the start it sets the sound chip's reverb to type 5, HALL, at depth 0x3FFF of 0x7FFF (sub_245818 -> sub_182B18 -> sub_194A68). When a level starts, sub_2B6CC0 clears the flag dword_3DF5EC and sets it for three levels only: HothBattle_B, AsteroidChase_B (when byte_5BAE11 is 4) and Dagobah_D. The sound effect play functions (0x193F48, 0x194208, 0x1953B0) send each new sound to the reverb while the flag is set (sub_195F78); streamed music does not go through them. This game still has the switch: sub_4BDDD0 (pointer at 0x7FC5BC) tests the same three levels, sub_548690 stores the answer through sub_697A30 in byte_297395C, and nothing reads that byte. So the mod adds only the sound part. HALL from the disc's LIBSD.IRX, registers in the usual SPU order (FB_SRC_A first, IN_COEF_R last): 01A5 0139 6000 5000 4C00 B800 BC00 C000 6000 5C00 15BA 11BB 14C2 10BD 11BC 0DC1 11C0 0DC3 0DC0 09C1 0BC4 07C1 0A00 06CD 09C2 05C1 05C0 041A 0274 013A 8000 8000.

`Echo` (echo.c): every sound effect starts in sub_697580, which has three callers. While the game's flag is set, the hook there keeps a reference to the voice's DirectSound buffer. A thread reads the samples of these buffers with their current volume, frequency and place, runs the sum through the console's reverb and plays only the echo in a buffer of its own; the game's sounds stay as they are. The thread writes 40 ms ahead, and the comb taps are read 40 ms early to make up for it (HALL's first echo comes after 41 ms). It sleeps when nothing has sounded for a second. On a Ryzen 7 7840HS under Wine the echo takes 1.3 % of one core with 15 sounds, the most seen in the cave, and 2.7 % with all 64. Recorded there, it comes about 30 ms after the sound instead of 41, because the sound itself starts a little late.

The reverb follows the chip as PCSX2 describes it (Reverb.cpp, ReverbResample.cpp): left and right in turn, one per 48 kHz step, with its 39-tap filter before and after. It calculates in floats; against a whole-number version of the same formulas, noise differs by 4 steps of 1/32768 at most. The rest cannot match the console: its sounds are ADPCM with the chip's own interpolation.

Panning as in LEGO Star Wars II (0x193690, table at 0x3DF668): left cos(45 + a/2), right sin(45 + a/2) for the direction a, with what is behind counted as in front in stereo; sounds without a place go to both sides in full. The original also moves sounds closer than 0.2 to the camera to the middle, which is left out. The chip's two halves do not echo each other: libsd sets their routing (MMIX) to FF0h and FFCh, the driver to FC0h and FCCh, and in both the first half only reaches the second one's dry side.

The cave on Dagobah: every level loads <level>.bur (0x5959E0 -> sub_6412B0), the settings of the glow; the level keeps them at +2AACh. LEGO Star Wars II has no such file for Dagobah_D, here it asks for strength 0.564 (+14h, a copy to blend from at +68h) above a brightness of 0.196 (+24h). `DarkCave` sets the strength to 0 after loading; one view in the cave went from an average brightness of 57 to 37. The level's text and the colors and positions of its lights are the same in both games; the lights' multiplier (+6Ch in the .rtl) is halved for all lights.

High jump: characters with high_jump (Jar Jar, Grievous, Bodyguard, Captain Tarpals, Gungan) jump to the height in flt_802D94, which sub_48F9B0 sets when a level starts: 1.14 in episodes I to III (or when dword_93B324 is set), 0.75 otherwise. `FullHighJump` makes it 1.14 everywhere. That is the height above the ground where the jump began, whatever the jump speeds in the character file say. An ordinary double jump (Vader, Yoda: 2.3, then 3.0, gravity -6) gets to 1.19 at best, so 0.75 is lower than that and 1.14 about the same.

## Areas and grass

`src/areas/`

sub_560630 loads in place (no slot swap) when the level record has flag 8; levels like PodSprint_Status rely on it.

Grass and hand-placed plants for preloaded areas. Every area's .gra (sub_55FE90 -> sub_690F60) loads into global pools and per-set arrays that game start sizes for the two stock area buffers: 512 records, 32 chains of placed plants (64 each), 8 sets (one per loaded area). With the area preloader:
- the chains ran out; sub_690F60 then keeps the record with a stale chain index and at least 4 plants, drawn at another chain's offsets: floating plants (issue #3);
- a ninth area with a .gra gets no set (sub_690F60 returns -1): no grass or plants there. The per-set arrays move to MOVED_SETS entries (every instruction that indexes them is patched, the three functions that unroll or loop over 8 are replaced) and the pools get the stock budget for every set. All of it happens on the main thread, in LoadArea, while no set is loaded.

sub_689F70. The stock one activates every loaded set, which with only the two stock buffers drew at most the area being streamed in. Here only the sets that were active are activated again, so preloaded areas' plants never draw in the current one. The others are still marked for placing again when they are activated.

The preloader. `PreloadFrame` runs after every frame. Once an area is new and the game loads nothing, it plans the area's neighbors (its exits' areas in the same level) and loads them one at a time through the game's loader thread queue, sub_4FECF0. The game's two buffers and up to four more hold the areas; the least recently used one makes room. 0x93D840 stops the load that runs: the player went through another door.

The game stops a background load itself (0x560A89) when it is not for the area behind the nearest door. That stays, except when that area is loaded already.

sub_690D40 moves the points of the plants nearest to the camera to the end of their buffer, after every .gra load. It treats the space from those plants to the end of the last loaded set (0x29629FC) as one buffer. With areas in separate buffers it shifts everything in between: loading Gungan_C right after entering Gungan_B wrote over Gungan_B's AI scripts, crash at 0x4F1444. Only the storage order changes, so it returns at once now.

Tables that all loaded areas share, and the most that one area puts in them (122 areas measured): effects 45 of 512 (about 150 are global), placed effects 218 of 512 (Dogfight_A, all others 127 or less), emitters 62 of 128 (55 are global), placed emitters 24 of 40, bridges 0 of 64. An area takes 1.3 to 5.8 MB.

The emitter table (128 entries of 376 bytes at 0x2913A58) was too small for the neighbors in Tatooine and Endor. `areas/emitters.c` moves it to 512 entries, on the game's thread once no area loads: 126 operands hold the address of a field of the first entry, 18 one behind the last, 8 the count and 2 the size. All uses are by index.

## Extras

`src/features/extras.c`

The game never saves which extras are on. 0x8032C4 points to the list (32 bytes per extra, byte +8 = on), 0x86E4C8 has a bit for every bought one. sub_56E130 turns one on or off; the only call for the player is 0x494852 in the Extras menu, so what the game itself turns off (story restarts, challenges) is not saved. sub_56E1D0 and sub_56E240 turn the list into bits and back, sub_56E080 derives the active flags. They are restored in the first level after the titles, bought ones only.

## Loose files

`src/mods/`

Loose-file overrides. For reads, try mods\<mod>\<path> in the configured priority order (A–Z by default). Only immediate mod folders are searched, so optional variants nested inside a mod stay optional. Besides the central open, hook the whole-file reader, size query and WAV loader: their archive fast paths bypass the central open.

## Device freezes

`src/freeze/freeze.c`

The game searches for controllers on its main thread (sub_6DACB0 at the start, sub_6DA200 for a rescan): EnumDevices for the classes 3, 2 and 4, attached devices only, and for every device the callback sub_6D9DF0 asks sub_6D5080 whether its product is an XInput pad. That function goes through all Win32_PNPEntity objects over WMI, which can take seconds. A thread now keeps the answers: it compares the ids of the present devices and the connected XInput slots every 1.5 s, and reads DirectInput's lists (three times, a device may be late) only when they changed. EnumDevices, hooked in the vtable all DirectInput objects share, answers from its lists, and sub_6D5080 is replaced by a look at the ids with "IG_". When a list changes the frame hook asks the game for a rescan.

The game finds XInput pads only through DirectInput: a listed device whose product id is in the WMI list as "IG_" takes the next XInput slot. With Steam Input on Windows the pad can be in XInput and WMI while DirectInput lists none, so the game had no pad. Pads that only XInput reports are added to the list as Xbox 360 pads.

## Large address aware executable

`src/laa.c`

SteamStub rejects an LAA header while .text is still encrypted. Once the stub has decrypted the process, write clean .text to a copy and set LAA there.

## Addresses and game data

Source: game/ and the files that patch them

Shared resource I/O. The whole-file reader, size query and WAV loader have archive fast paths that bypass the central open, so loose-file overrides must cover all four.

Frame limiter in sub_4FD050: target fps = max(display refresh, 85.0), where 85.0 comes from a float (0x75EC2C) and a double (0x75EC30) constant. With vsync on a 120 Hz display the 85 fps target makes frames land on every other vblank (60 fps). The four instructions that read those constants are pointed at our own copies.

Refresh rate. The game builds its video mode list with every entry at 60 Hz and sub_6E3940 copies the selected entry's refresh into the D3D present parameters (mov eax,[eax+8] / mov [esi+168h],eax). That load is redirected to a stub that uses RefreshRate from the ini, or the desktop refresh rate the game already queried (this+610h). The mode table entries are rewritten to match so the video settings screen shows the real value.

Frame counters. sub_548FE0(clock) advances a clock struct once per call: time, previous time, seconds accumulator and an integer frame counter at +12. Blink / flicker code takes that counter modulo something (e.g. the body disappear flash in sub_4191D0: (dword_925068 & 3) >= 2), so at 120 fps it flickered twice as fast. The detour keeps everything else and makes the counter advance at 60 per second of real time.

Collision tolerance. The swept-sphere "collide and slide" routine sub_68F940 (character vs world) loads two constants into its work block: the "very close distance" 0.005 (flt_7597A4, block +160) and 5e-6 (flt_76E818, block +164). The first is a FRACTION of the step (hit time t = d0 / (d0 - d1)), so its size in world units is 0.005 x step: 1e-4 at 60 fps, 7e-6 at 850 fps, below the float resolution at the hero's coordinates. The two loads read the mod's values; the fraction is scaled up for short steps.

Effect / script timeline. sub_491D50 ticks sub_686950(1.0) once per logic frame; the function adds (int)a1 to the tick counter dword_2962B48 and steps its effect spawns by a1 / 60 s. With logic frames at 860 per second the timeline ran 14x fast. The call goes through a wrapper that passes whole 1/60 s ticks from a time accumulator.

Per-call systems of sub_491D50 that assume one call per 1/60 s: grass chains (sub_544420), wind strands (sub_546380), sway phase (sub_545A80), wobble springs (sub_66CC60).

Velocity after a collision. sub_416D60 moves the player with velocity * dt through the swept collision and then rebuilds velocity = resolved movement / dt (sub_5B3830(player + 104, move, 1 / dt) at 0x4178D6). A wall removes the push into it every frame and the next frame the velocity only eases back by rate * dt, so the steady push into a wall (and the slide up a slope) is proportional to the frame time. The call goes through a wrapper that keeps (1 - 60 dt) of the pre-collision velocity, which is what makes 60 fps behave as it does.

Contact response offsets. Every time the character slides along a surface the collision code pushes the movement away from it by fixed world units (double constants shared from .rdata): 0.0003 along the plane normal in the projection helpers sub_677FB0 / sub_678010 and in sub_6786F0, 0.0006 / 0.0009 / 0.0015 / 0.0035 in the slope and wall responses of sub_6786F0, 0.01 x normal.y as an upward kick there, and 0.004 x normal.y lifted after a hit in sub_678F60. They are per contact, i.e. per frame: at 850 fps they push the hero off the tree 14x harder per second than the game was tuned for (and make it creep on slopes). Each load is redirected to a double scaled by the step length.

Foliage wind. sub_5EC3D0 (the sway offsets of plants) takes its phase from dword_97390C, which the renderer frame function sub_60AFF0 increments once per frame (add dword_97390C, 1). The wind therefore blew at fps / 60 times its speed. The add is replaced by a stub that adds 60 steps per second of real time.

Jump height. See FixJumps in framerate/jump.c: the jump impulse is corrected so the apex matches the 60 fps one at any frame rate. Player objects are dword_93D7F0[slot]; +108 is the vertical speed, +84 the type whose physics block (+36) holds the gravity at +36.

VSync and window mode. sub_6E3940 (device create / reset, Accept in Video Settings calls it with 1) fills the present parameters: PresentationInterval is the constant 1 (mov [esi+16Ch], ebx) and Windowed comes from the requested-windowed byte at device+65Ch. When windowed and the argument is set it moves the window to nWidth, nHeight, X, Y (globals), X / Y < 0 centre it. The window style (overlapped for windowed, popup otherwise) is chosen by the creation code, so it is set again here when the mode changes.

Its calls whose count goes on to a particle emitter (sub_684C90 / sub_62C680 / sub_62C760 -> sub_656DC0): lightsaber sub_49FA50 and sub_4B1AB0, jetpack sub_4A9320, astromech water spray sub_4A9F60, splashes sub_42F5E0 / sub_46AE30 / sub_4DB740, sub_49A5F0, sub_4A89F0, sub_4AC620, sub_4B2CB0, sub_4B5120 (2), the slam of sub_562570 (2), sub_56E710 and the effect player sub_62C7E0. Not listed on purpose: the calls that gate one sound, rumble, effect or object per event (0x403A83, 0x42FD83, 0x42FFD2, 0x46A8EF, 0x4909EF, 0x4C8B13, 0x547CDA, 0x58B7BB, 0x59C727); their rate per second is right as it is.

One-shot bursts: an event (a hit, a lost piece, a spark roll that already runs at 60 Hz) emits a fixed count once.

Viewport / scissor scaling for the scaled render targets. The game sets its viewport from the native resolution, so with bigger targets the scene would only fill the top-left part. IDirect3DDevice9::SetRenderTarget, SetViewport and SetScissorRect are hooked through the device vtable; while render target 0 is one of the scaled targets the rectangles are scaled.

Hero physics that is applied once per call with a fixed factor (written for 60 calls/s). Each site loads its constant from memory, so the operand is redirected to a variable holding constant^(dt*60).
