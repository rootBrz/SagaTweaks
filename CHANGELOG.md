# Changelog

Each release needs a `## <version>` section here matching `VERSION`. The release workflow publishes that section as the GitHub release notes and fails if it is missing.

## Unreleased

- Fixed: Yoda's hops stopped after a few jumps, because a short fall at the end of a spin put his lightsaber away.

## 3.1

- Restored: Yoda's hops from the first LEGO Star Wars. Click the left stick (T on the keyboard) and with his lightsaber out he spins from jump to jump instead of walking. Click again to walk. Not available on Dagobah in Story and Super Story.
- Changed: Yoda's hover seat is not available on Dagobah in Story and Super Story.

## 3.0.1

- Changed: Ambient Occlusion is on by default. If you already used 3.0, turn it on in Effects Settings.

## 3.0

- Restored: Yoda's hover seat from the first LEGO Star Wars. Click the right stick (Y on the keyboard) to get in or out, or jump to get out. When updating, copy the new `Saucer` folder too.
- Restored: sounds echo in the cave on Dagobah and in parts of Hoth Battle and the asteroid chase, as in LEGO Star Wars II on PlayStation 2. `Echo=0` turns it off.
- Restored: the cave on Dagobah is darker, closer to LEGO Star Wars II. `DarkCave=0` turns it off.
- Restored: Darth Vader breathes when he stands still, as in LEGO Star Wars II. `VaderBreathing=0` turns it off.
- Restored: missing sounds of General Grievous (backflip, slam and spinning block), the AT-AT (power-up) and battle droids (blaster).
- Changed: Jar Jar, General Grievous and other high jumpers jump as high in Episodes IV to VI as in I to III. This can skip parts of levels. `FullHighJump=0` brings the old limit back.
- Changed: `SagaTweaks.ini` now lists every option with its default and a short explanation. Your own values stay.
- Changed: the fix for freezes caused by controller checks was rewritten.
- Changed: the download contains only the files needed to install.
- Fixed: Indiana Jones had no voice.
- Fixed: a turned-off feature could keep the mod from loading beside another mod.

## 2.10

- New: Ambient Occlusion in Effects Settings. Soft shadows where bricks and characters meet. Off by default, no restart needed.

## 2.9

- New: Remember Extras in Tweaks. Extras you turned on stay on the next time you play. Off by default.
- Fixed: neighboring areas load in advance again, which shortens the freezes at area changes. This had not worked since 2.2.1.
- Fixed: moving on quickly after entering an area could crash the game while the next one loaded in advance.

## 2.8

- Fixed: the game could miss a controller completely when Steam Input was on.

## 2.7

- Fixed: on slow disks or with an active virus scanner, controller switching, Skip Title Screen and other features could stay off for minutes after launch, until the whole shader cache was read.
- Changed: the shader cache is now one 14 MB file instead of 8,564 files (244 MB). It loads faster and uses about 225 MB less memory. When updating, the old `.bin` files in `ShaderCache` can be deleted.

## 2.6

- New: third-party PS4 and other unknown controllers now work right away. If a button is wrong, change it in Control Setup.
- Fixed: controllers could stop responding when used with DS4Windows or Steam Input.
- Fixed: one controller could join as both players.
- Fixed: player 2 couldn't join a level after pressing Start in the main menu.

## 2.5

- New: DualShock 4 and DualSense controllers work without Steam Input or manual button setup.
- Fixed: player 1 could get stuck on the keyboard instead of switching back to a PlayStation or other non-Xbox controller.
- Fixed: the wrong button could join player 2 on non-Xbox controllers, such as R2 instead of Options.
- Fixed: above 60 fps, jumps could be too low in co-op, some effects ran slightly fast, and levers could wobble wrongly after a pause.

## 2.4

- Changed: Render Scale is now limited by the maximum texture size your GPU reports (usually 16384 pixels per side) instead of a fixed 8192. High scales on 4K and ultrawide displays now render at their full size, which needs much more video memory.

## 2.3

- New: **Effects Quality** in Video Settings (1x, 2x, 4x). Sharper shadows and heat haze, and shadows visible twice as far at 2x and 4x. Needs a restart; 4x uses a lot of video memory.
- Fixed: a controller connected during startup or while playing could stay undetected.

## 2.2.3

- Fixed: floating plants in levels with preloaded areas, such as the start of "Invasion of Naboo". The area preloader filled the game's grass and plant memory, which is sized for two loaded areas, so plants were drawn at wrong positions. That memory is now large enough for every preloaded area, up to 64 at once.
- Fixed: with more than eight preloaded areas, the extra areas could have no grass or plants.

## 2.2.2

- Fixed: crash in the cutscene after Episode I, Mission 4 (Mos Espa Pod Race), which also lost the mission's progress. The area preloader now loads in place for levels that require it, as the original game does.

## 2.2.1

- Fixed: regression that caused crash on load in 2.2

## 2.2

- New: SagaTweaks creates a 4 GiB large-address-aware executable on first launch and installs it when the game closes. The original executable is backed up.
- New: fixed periodic freezes caused by controller and device checks. Device lists now update in the background. `FixDeviceFreezes=0` disables this fix.
- Credits: device-freeze fix adapted from [LEGO Games Freeze Fix](https://github.com/pooka-v1/lego-games-freeze-fix) by pooka-v1.
- Performance: added a persistent shader cache and faster shader compilation, reducing loading and in-game shader stutter.
- Performance: neighboring areas now preload into a 512 MiB pool, reducing area-boundary freezes and repeated loading. `PreloadAllAreas=0` restores the original behavior.
- Fixed: stutter caused by background texture loading, character portraits, and controller-prompt detection.

## 2.1.2

- Fixed: with the boot logos on, the opening quote ("A long time ago...") was stretched on widescreen.

## 2.1.1

- Fixed: the scale lines of the dead zone bar disappeared with Render Scale above 100%.
- Fixed: with "Ultrawide HUD" on, studs paid out in a lump flew to where the counter used to be.

## 2.1

- Fixed: long hints ran off the right edge of screens wider than 16:9. Wrapped text now breaks its lines at the 16:9 width, and with "Ultrawide HUD" on the hint stays in the 16:9 middle instead of moving to the left edge.
- Fixed: with "Ultrawide HUD" on, each player's stud count on the end of level screen stayed behind when the portraits moved to the edges.
- Fixed: the joypad dead zone bar of Control Setup was not under its column on screens wider than 16:9.
- Fixed (original game bug): Speed Blur turned itself back on every time the game started.
- Fixed (original game bug): Jawas made a menu sound every few seconds.

## 2.0.1

- Changed: mod priority is now stored in `mods\priority.ini`, one mod folder name per line, instead of `ModPriority` in `SagaTweaks.ini`.

## 2.0

- New: loose files in `mods\<mod folder>\` override DAT resources, including new files, different-sized replacements and archived WAVs. No DAT unpacking or repacking is needed; loose files directly under `mods\` are ignored.
- New: a dedicated **Mods** menu in main and Pause reorders mod priority and saves it as `ModPriority`. The entry is hidden when no mod folders are detected.
- Changed: Control Setup, Video Settings and Effects Settings are consolidated under **Options** in main and Pause.

## 1.5.1

- Renamed: "Wide Cutscene FOV" and "Wide HUD" on the Tweaks page are now "Ultrawide Cutscene FOV" and "Ultrawide HUD" (the ini keys are unchanged).
- Fixed: with Input Hot-Switch on, a second player could not join with Start on a gamepad while player 1 used the keyboard: the gamepad was given to player 1 instead. Start (and F1 / F2) now joins whenever a player can join; any other button still moves player 1 to that device.
- Fixed: with Input Hot-Switch on and two players on one keyboard, player 1 lost their controls and walked up and left on their own.
- Fixed (original game bug): after a short hop R2-D2, R4-P17 and R2-Q5 could no longer zap with action or special until they hovered for a full jump. `FixHoverAttack=0` turns it off.
- Fixed: particle effects thinned out above 60 fps: the hover flames of Jango Fett, Boba Fett and the astromech droids (which also flickered), water spray and splashes, slam dust and the other effects that emit a number of particles per second. One-off bursts (hits, lost pieces, crank sparks, bursts tied to an animation) were thinner too.
- Fixed: "Ultrawide HUD" did not move the corner portraits and the button hints (Accept / Back) of the character select screens (Free Play) and of the end of level screen.
- Fixed: at high frame rates a small character crawling through the tunnel of the secret room near the end of "Escape From Echo Base" climbed onto the top of the tunnel on the way back, and could end up stuck on top of the dome.

## 1.5.0

- Fixed: cutscenes cropped the top and bottom of the shot on screens wider than 16:9 (21:9, 32:9). A cutscene now keeps its 16:9 vertical view and widens sideways like the gameplay camera. "Wide Cutscene FOV" on the Tweaks page (`CutsceneFOV`) turns it off.
- New: "Wide HUD" on the Tweaks page (`HudWide`, off by default) moves the character portraits, hearts and stud counters to the edges of a screen wider than 16:9. The studs that fly to the counters follow.

## 1.4.1

- Fixed: the title screen still jumped in size when the main menu opened on wide screens.

## 1.4

- Fixed: wide and narrow screens (16:10, 21:9, 32:9, any window shape). The picture, text and HUD now follow the screen's real shape instead of a fixed 16:9 look: no squeezing or stretching, and the HUD, counters and character selector keep their 16:9 layout. The Aspect row of Video Settings is hidden; "Aspect Ratio Fix" on the Tweaks page (`FixAspect`) turns all of this off.
- Fixed: the zipline carried you too far at high frame rates.
- Fixed: the title screen jumped in size when the main menu opened on wide screens.
- Fixed: picked-up studs started smaller than the one on the ground and jumped on wide screens.

## 1.3

- Fixed: wall levers wobbled constantly at high frame rates, as did the hat machine. Wobble and spark effects now start as often as at 60 fps. `FixGameplayRates=0` turns the fix off.
- Fixed (untested): the same problem for crank sparks, Force Lightning shake and rumble, and a rare ambient sound.
- Fixed: the title screen ("press any button") was stretched sideways on wide screens. It is now drawn with the correct proportions, and the logo no longer jumps when the menu opens. `FixTitleAspect=0` turns it off.
- Fixed (untested on Windows): the game opens in the chosen Windowed mode right away, and Borderless mode takes keyboard focus.

## 1.2.0

- Fixed: Episode IV "Death Star Escape": the row of five buttons you light with the cart can be completed at high frame rates again. A button now lets go 33 ms after its hold time ends at every frame rate, as it does at 60 fps.
- Fixed (untested): the zipline, loose LEGO pieces on the ground, the running speed boost, lightsaber clashes and the player's steering after a drop behaved differently at high frame rates. `FixGameplayRates=0` turns these fixes off.
- Changed: debug logging and the debug keys are off by default.

## 1.1.7

- Fixed: with two players, dropping the second player from the pause menu's "drop out" row left the Tweaks and Quit rows swapped: pressing Tweaks opened the Quit confirmation and Quit opened Tweaks. The Tweaks row is now located from the rows that are actually drawn, and the menu's cursor range follows them.

## 1.1.6

- Fixed: skipping a cutscene in the middle of a level skipped what comes after it. In "Invasion of Naboo" Jar Jar did not join the party after the skipped cutscene, and the same cutscene could be triggered again after going to the next part of the level and back. A skipped cutscene now ends the way a played one does: Start moves it to just before its end and the game ends it itself.
- Changed: skipping a cutscene now uses the game's own "Star Wars" screen wipe, instead of a fade to black. The cutscene's last picture stays on screen while the cutscene (and any parts that follow, including level changes) is skipped, then sweeps away over the gameplay. The black fade is gone.
- Fixed: the game always opened in exclusive fullscreen and only switched to the saved window mode on the main menu; on Windows the borderless mode then came out as a framed window while Video Settings said Borderless. A borderless mode is now set up before the first device is created, and the window style is restored if Direct3D overwrote it.
- Fixed: the keyboard did not hot-switch to a gamepad when only its analog sticks or triggers were used. They count as input now.
- Changed: the render scale is a backbuffer size (the video mode's size times the scale) instead of hooked render targets. This fixes the heat distortion, doubled shadows and the doubled HUD on the pause screen with a scale above 100 %, and does not depend on DXVK. Fullscreen is not offered while the scale is not 100 %.

## 1.1.5

- Fixed: after pausing at a render scale other than 100 %, setting the scale back to 100 % and pausing again showed the frame from the earlier pause behind the menu.

## 1.1.4

- Fixed: the lightsaber sparks were 14 times rarer at 850 fps than at 60 fps (and 2 times at 120 fps). The random roll that starts a spark burst used the frame time, and the burst itself also lasts one frame. The roll now uses 1/60 s at most, like at 60 fps. `FixGameplayRates=0` turns it off.
- Fixed: with a render scale above 100 % the HUD showed twice (a blurred second copy) on the pause screen. The game copies the backbuffer for the pause background; it got the previous frame, HUD included, instead of the scaled scene. The pause background is now a copy at the scaled resolution, so it stays as sharp as the live picture.

## 1.1.3

- New: skipping a cutscene fades to black (a quarter of a second, the cutscene keeps playing) and fades gameplay in from black, instead of cutting.
- Fixed: the player 2 join prompt ("Press F2 or START to start") wrapped to two lines and overlapped the stud counter. It now reads "F2 or START" on one line.
- Fixed: a dropped gamepad could be released immediately instead of after one second, and the window mode and button-prompt timers could fire at once. The elapsed-time checks added in 1.1.0 were wrong about every other millisecond.

## 1.1.2

- Fixed: the lightsaber trail disappeared for good after the first swing when the frame rate is unlocked. The saber added one trail segment per frame to a pool of 128, which ran dry within one swing at high frame rates. Segments are now added 60 times per second at any frame rate, like at 60 fps. `FixGameplayRates=0` turns it off.

## 1.1.1

- No functional changes. The release archive is a .7z instead of a .zip, because Nexus Mods quarantined the zip of 1.1.0.

## 1.1.0

- New: **VSync** and **Window Mode** (fullscreen / windowed / borderless windowed) rows in Video Settings. `VSync` and `WindowMode` in the ini. Changes apply at once.
- New: **FPS Limit** values below the display's refresh rate now work, and every value of the Tweaks list holds exactly (90 used to give 97 fps).
- Changed: `LogicHz` defaults to 0 (game logic runs every frame). The old cap of 120 is no longer needed.
- Fixed: the fallen tree in Episode VI "Speeder Showdown" can be climbed at any frame rate. At very high frame rates only about one jump in three worked; the jump now behaves like at 60 fps (10 of 10 jumps at 850 fps in tests). Causes: the ledge probe of the step-up used tolerances meant for one 60 fps step, and the velocity kept after a contact at short steps was too low.
- Fixed: jumps at high frame rates. The first frame of a jump lifted the player too little, so jumps from platforms were cancelled and jump height was up to 4 % lower. The jump now has the same first-frame lift and the same height as at 60 fps.
- Fixed: grass and foliage ran about 14 times too fast at high frame rates (constant wobble when standing still). Wind, sway, wobble, grass chains and the effect timeline are now stepped 60 times per second of real time.
- Fixed: many more per-frame gameplay rates found by a code audit of the whole game loop: slow or stalled turning, spinning and sliding entities, the lightning arc kick, rope damping, hero knockback and object pushes, particle lifetimes, the wall-push timer, and several hero physics terms that decayed per frame instead of per second. `FixGameplayRates=0` turns the audit fixes off.
- Fixed: the audio of a skipped cutscene kept playing over the level.
- Fixed: a dropped or unplugged gamepad was released after 60 frames, which is 60 ms at 1000 fps; it is now 1 second. The window mode is applied 0.5 s after start instead of after 30 frames.
- Fixed: the join prompt text could overwrite memory the game had reused. The prompt scan no longer runs while `HotSwitchInput` is off.
- Fixed: invalid ini values (`ButtonPrompts` outside 0-2, negative `MaxFPS` or `RefreshRate`) are clamped instead of crashing the Tweaks page; the window mode code checks the display mode table before using it.

## 1.0.2

- No functional changes. Fixes the release workflow's Nexus Mods upload (wrong zip path).

## 1.0.1

- No functional changes. First release published to Nexus Mods; the license, release workflow and Nexus upload were added.

## 1.0.0

First public release.

- Startup: skips the boot logos and the "Press any button" title screen.
- Cutscenes: Start skips a cutscene and every following part straight to gameplay.
- Display: no 85 fps cap, runs at the desktop refresh rate, render scale 50-300 % (native row in Video Settings), FSAA row removed (render scale replaces it).
- Frame-rate independence: clock counters, blink timers and jump physics behave as at 60 fps.
- Input: player 1 hot-switches between keyboard and gamepad; extra gamepads join as player 2 with Start; lost pads drop out cleanly and never lock the pause menu.
- Prompts: Xbox or PlayStation button glyphs, selectable per player.
- Tweaks page in the main and pause menu; Back (B / Esc) leaves it like the stock options pages.
- Fixed: characters disappearing after changing the render scale while the game is running.
