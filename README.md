# SagaTweaks

A mod for **LEGO Star Wars: The Complete Saga** (Steam) that fixes the frame rate, widescreen and controllers, lets you
skip cutscenes, and adds the settings the game should have had. Made for Proton on a handheld, but it isn't tied to
Linux.

## What you get

**Less waiting**
- No boot logos and no "Press any button" screen
- Press Start to skip cutscenes, including the whole chapter intro
- Less stutter and shorter loading, thanks to a shader cache and preloaded areas

**Smooth at any frame rate**
- No more 85 fps cap, the game runs at your desktop refresh rate
- Jumps, timers, collisions and animations behave like they do at 60 fps

**Display**
- Works with any screen shape, from 4:3 to 32:9, without stretching
- Ultrawide cutscenes no longer lose the top and bottom of the picture
- Optional: HUD in the screen corners on ultrawide
- Ambient occlusion: soft shadows where bricks and characters meet. Turn it off in Effects Settings
- VSync, window mode and render scale (50-300%) in Video Settings. Render scale replaces FSAA

**Controllers**
- Player 1 can swap between keyboard and gamepad at any time
- A second gamepad joins with Start, and unplugging one never locks the pause menu
- Xbox or PlayStation button icons, separately for each player
- No more freezes caused by the game looking for controllers

**Cut content**
- Yoda's hover seat from the first LEGO Star Wars: click the right stick (Y on the keyboard) to get in or out, jump to get out
- Yoda's spinning hops from the first LEGO Star Wars: click the left stick (T on the keyboard) to hop instead of walking while his lightsaber is out
- Battle droids have their own blaster sound again
- The echo in the Dagobah cave, Vader's breathing, and lost sounds of General Grievous, Indiana Jones and the AT-AT

**Mods**
- Drop files into `mods` to replace the game's own, no unpacking needed

Most options are on the new **Tweaks** page in the main and pause menu.

## Install

1. Get the 32-bit `dinput8.dll` from [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) and put it
   next to `LEGOStarWarsSaga.exe`.
2. Copy `SagaTweaks.asi`, `SagaLAA.exe` and the `ShaderCache` and `Saucer` folders there too.
3. On Proton or Wine, set this as the Steam launch option: `WINEDLLOVERRIDES="dinput8=n,b" %command%`
4. Start the game. It closes once, because the mod replaces the exe with a copy that can use more memory. Start it again
   and you're done. Your original exe is kept as `LEGOStarWarsSaga.exe.sagatweaks-original`.

Only the Steam version is supported. With any other exe the mod does nothing.

## Using mods

Give each mod its own folder inside `mods`, with the same paths as in the game's files:

```
LEGOStarWarsSaga.exe
mods\
  Clone Improvement(s) 1.1\
    CHARS\
      CLONE\
        CLONE.TXT
```

Files placed directly in `mods` are ignored, and so are optional variants in deeper folders.

If two mods change the same file, the one higher in the **Mods** menu wins. Press Left to move a mod up and Right to
move it down. Reload the level or restart the game to see the change, and restart after adding a new mod. The order is
saved in `mods\priority.ini`.

## Settings

Everything is saved in `SagaTweaks.ini` next to the exe. The mod adds missing options to it, with their defaults and a comment. For on/off settings, 1 is on.

| Key | Default | |
|---|---|---|
| `SkipLogos` | 1 | Skip boot logos |
| `SkipTitle` | 1 | Skip the "Press any button" screen |
| `SkipCutscenes` | 1 | Start skips cutscenes |
| `SaveExtras` | 0 | Extras you turned on stay on the next time you play |
| `VaderBreathing` | 1 | Darth Vader breathes when he stands still, as in LEGO Star Wars II |
| `FullHighJump` | 1 | Jar Jar, General Grievous and other high jumpers jump as high in Episodes IV to VI as in I to III. Can skip parts of levels. Restart needed |
| `DarkCave` | 1 | The cave on Dagobah has no glow, which makes it darker, as in LEGO Star Wars II. Restart needed |
| `Echo` | 1 | Sounds echo in the cave on Dagobah, in one part of Hoth Battle and in one of the asteroid chase, as in LEGO Star Wars II on PlayStation 2. Restart needed |
| `HotSwitchInput` | 1 | Player 1 follows the last used device |
| `ButtonPromptsP1`, `ButtonPromptsP2` | 0 | Button icons: 0 auto, 1 Xbox, 2 PlayStation. `ButtonPrompts` sets both |
| `PromptGlyphs` | 1 | 0 keeps the original button icons |
| `StartButton` | 7 | Start button number for gamepads the game doesn't know |
| `FixDeviceFreezes` | 1 | Fix freezes from controller checks |
| `MaxFPS` | 0 | Frame rate limit, 0 is unlimited |
| `RefreshRate` | 0 | Refresh rate, 0 uses the desktop's |
| `VSync` | 1 | |
| `WindowMode` | 0 | 0 fullscreen, 1 windowed, 2 borderless |
| `RenderScale` | 1.0 | Internal resolution. Anything but 1.0 needs windowed or borderless |
| `EffectsQuality` | 1 | Shadow and heat haze resolution: 1, 2 or 4. 4 needs a lot of video memory. Restart needed |
| `AmbientOcclusion` | 1 | Soft shadows where surfaces meet |
| `FixAspect` | 1 | 0 brings back the game's own aspect ratio setting |
| `FixTitleAspect` | 1 | Don't stretch the title screen |
| `CutsceneFOV` | 1 | Don't crop cutscenes on ultrawide |
| `HudWide` | 0 | Move the HUD to the screen edges on ultrawide |
| `FixFrameCounters` | 1 | Timers run at the same speed at any frame rate |
| `FixGameplayRates` | 1 | Same for other gameplay that depends on the frame rate |
| `FixJumpPhysics` | 1 | Same jump height as at 60 fps |
| `FixContactVelocity` | 1 | Same collision response as at 60 fps |
| `LogicHz` | 0 | Limit game logic updates per second, 0 is every frame |
| `FixHoverAttack` | 1 | Fix R2-D2, R4-P17 and R2-Q5 not being able to zap after a short hop |
| `ShaderCache` | 1 | Load compiled shaders from `ShaderCache` and save new ones there |
| `FastShaderCompile` | 1 | Compile big shaders faster |
| `PreloadAllAreas` | 1 | Load neighbouring areas in advance |
| `PreloadMemoryMB` | 512 | Memory limit for that, 64 to 2048 |

If something doesn't work, look in `SagaTweaks.log`, also next to the exe.

Building and debug settings are covered in
[DEVELOPMENT.md](https://github.com/rootBrz/SagaTweaks/blob/main/docs/DEVELOPMENT.md).

## Credits

The controller freeze fix is based on [LEGO Games Freeze Fix](https://github.com/pooka-v1/lego-games-freeze-fix) by
**pooka-v1** (MIT, see `LICENSE-freeze-fix`).

[GPL-3.0](LICENSE)
