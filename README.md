# OneeVorteX

<img width="1920" height="610" alt="oneevortex" src="https://github.com/user-attachments/assets/599dda79-b632-45a7-a8d6-b5d66dfd4ab0" />

<a href="https://recomplauncher.com/game/oneevortex"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>


A native PC port of the Xbox 360 game *Onechanbara: Bikini Samurai Squad* (title ID `445007EA`),
built by statically recompiling the game's executable with the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk).

This repository holds only the port's own code. It contains no game code or data: you need your
own copy of the game. The C++ that ReXGlue generates from `default.xex` is a translation of the game
and is git-ignored (`generated/`); never commit or share it, or anything from the disc or the DLC.

## Features & Improvements

OneeVorteX enhances the original Xbox 360 release with graphical improvements,
performance optimizations, and PC-specific quality-of-life features.

### Visual Improvements
- **Missing mipmap generation:** Automatically generates missing mipmaps
  for DXT textures, reducing shimmering and visual noise on distant surfaces.
- **Higher rendering resolutions:** Supports 1440p and 2160p internal
  resolutions, beyond the original 720p output.
- **Faster rendering above 720p:** Copies finished pictures straight to where
  the game reads them, instead of through a copy of the console's memory. The
  heaviest scene tested at 4K went from 52 to 93 frames per second.
- **AMD FSR 1 and CAS upscaling:** Upscales the picture to your screen with
  sharp edges, so the fast 720p mode looks close to native on a 1080p or
  1440p screen.
- **Anisotropic filtering:** Supports up to 16x texture filtering for
  improved texture clarity, especially at oblique viewing angles.
- **Proportional text spacing:** Improves the appearance and readability
  of Latin text by spacing characters according to their actual widths.
- **Optional depth of field:** The distance blur can be turned off for a sharp
  picture.
- **Adjustable field of view:** From 50% to 150% of the game's own view.
- **Adjustable camera speed:** The right stick turns the camera at 50% to 200% of the game's own speed.
- **Wider camera range (optional):** The camera can go higher, for a view from above, and lower, moving closer to look up at the character.
- **Camera in tight places:** Next to walls and fences the camera moves closer to the character, so it can turn all the way around instead of getting stuck. Raised high, it no longer goes through the walls of a room.

### Controls
- **Mouse camera:** The mouse turns the camera directly, as in other PC games, with adjustable sensitivity.
- **Rebinding:** Every key, mouse button and controller button can be changed in the setup's Controls tab,
  including the mouse wheel. Two layouts are ready to use: mouse and keyboard, or keyboard only.
- **Local co-op:** With two controllers, or with one controller and the keyboard and mouse.
- **Stick dead zones:** One for each stick, for worn controllers.

### Performance Improvements
- **Consistent 60 FPS:** Improved frame pacing eliminates accumulated
  timer delays, maintaining the game's intended 60 FPS update rate.
- **120 and 144 FPS (experimental):** The **Frame rate** option raises the frame rate during play
  without speeding the game up. Menus and story scenes stay at 60. If something moves too fast or
  too slowly above 60, please report it.
- **Faster high resolutions:** The SDK no longer copies each frame tile into the
  buffer the game is about to clear. At 2160p this saves about 2.6 ms of GPU
  time per frame: about 59 FPS instead of 52 on an RTX 4070 SUPER.
- **Faster Ecstasy mode:** The SDK no longer reloads whole textures, copies
  buffers the game has just cleared or saves depth nobody reads for each pass of
  its blur. At 2160p on an RTX 4070 SUPER, fights in Ecstasy mode run at about
  60 FPS instead of 38.
- **Less stutter when effects first appear:** The shaders the game is known to use are built while it starts,
  instead of one by one in the middle of a fight, where each could hold the picture for up to 0.1 seconds.
- **No freezes from a slow drive:** The whole program is read into memory as the game starts. Windows used to
  read parts of it in the middle of a fight, and a drive that was slow to answer froze the picture for half a second.
- **No missing sounds:** Shots, kicks and slashes could be silent while the music was being read from a slow
  drive. The music is now read in the background.

### Quality of Life
- **No storage selection prompt:** Skips the original Xbox 360 storage-device
  selection screen, which is unnecessary on PC.
- **Straight to the title (optional):** The legal text, logos and warning at the start can be
  skipped, along with the opening movie that plays when the title screen is left alone.
- **Optimized DLC checks:** Avoids unnecessary repeated DLC scans and
  skips the checking popup when the results are already available.
- **Main menu QUIT option:** Adds a dedicated QUIT option to the main menu,
  with a confirmation dialog, allowing the game to be closed normally. The menu
  is centred to make room for it.
- **PC wording:** Messages say "PC" instead of "Xbox 360 console".
- **Mods:** Files in a `mods` folder are used instead of the game's own, which stay untouched. The
  textures can be exported as DDS files and replaced one by one, which is still experimental (see *Mods*).
- **Translations:** The game's text can be exported, translated and put in the `mods` folder, in any
  language. Letters the game's font lacks are added to it (see *Translations*).
- **Save backups:** The last ten versions of your saves are kept, copied as the game starts.
- **Recomp Achievements:** Started from RecompLauncher, the game hands it its
  achievements and each unlock as it happens, through the
  [Recomp Achievements](https://github.com/elripalda/RecompAchievements) library
  (fetched at build time, under its own license). Outside the launcher it does nothing.

## Requirements

- Windows 10 or 11, 64-bit, with about 22 GB free.
- Your own disc of the game as an image (`.iso`), or its files already extracted (`default.xex` and `Media\`).
- Optional: your DLC packages.
- The build tools. The setup downloads a portable set for you: no Visual Studio is needed.

## Performance: what to expect

The game looks simple by today's standards, but the port needs a stronger graphics card than its looks suggest.
The game's code runs natively. Its graphics don't: the SDK imitates the Xbox 360's graphics chip, and much of
the work is copying and converting images the way the console did. **Faster rendering**, on by default, skips a
large part of those copies above 720p. The game also draws each frame in three
strips with 2x anti-aliasing, which repeats part of that work. All of it grows with the resolution and the
frame rate: 1440p at 120 FPS is about 8 times the pixels per second of the original 720p at 60.

Measured on one PC with an RTX 4070 SUPER, with VSync off and the frame rate set to 144:

| Resolution | Frames per second |
|---|---|
| 720p | About 142, the limit |
| 1440p | About 140, near the limit, with Himiko, the heaviest character: her aura is a full-screen effect that never stops (about 116 without **Faster rendering**) |
| 4K | 87 to 93 with Himiko (52 without), 125 to 142 in a quiet area with Saki (82 to 119 without) |

These are examples, not guarantees: big fights, full-screen effects and split screen are heavier.

**If it runs slowly**, in this order:

1. Set **Frame rate** to 60, the game's own. It is about half the work of 120.
2. Lower **Resolution**. 720p with **Upscaling** on AMD FSR 1 is the lightest way to fill a bigger screen.
3. With 120 or 144, a G-Sync or FreeSync screen makes small drops harder to notice.

**Limits of this kind of port**

- There are no lower shadow or detail settings to turn down: the game has one level of quality.
- The upscaler is FSR 1. DLSS and newer versions of FSR need motion data the game doesn't produce.
- The first start, and the first one after a graphics driver update, can take a few seconds longer while the
  graphics driver builds the game's shaders.
- Direct3D 12 is the renderer to use. The SDK's Vulkan one ran at half the speed or less at 4K, and lacks the
  port's visual fixes and upscaling.
- A renderer written for PC would be much lighter, but it means replacing how the whole game draws. This port
  doesn't have one.

## Setup

The setup (`OneeVorteXSetup.exe`) builds the port on your PC from your own disc. The game itself is
never downloaded or shared: everything that comes from the disc stays on your machine.

### With RecompLauncher

[RecompLauncher](https://recomplauncher.com/game/oneevortex) runs the same setup without its window
(`OneeVorteXSetup.exe --prepare`): pick your disc image or extracted folder, and DLC packages if you
have them, tick Microsoft's license for the build tools, and it builds the source of that release
(its `setup-v` tag). It needs the [Visual C++ runtime](https://aka.ms/vc14/vc_redist.x64.exe)
installed first, since its installer asks for administrator rights. Play starts the game through
`OneeVorteXSetup.exe --play`, and the launcher's settings are the ones below. Windows only: the build
uses PowerShell and Windows tools.

### 1. Get the setup

- Download the latest `OneeVorteXSetup_v….zip` from the [Releases page](https://github.com/d4rksp4rt4n/OneeVorteX/releases) and extract `OneeVorteXSetup.exe`, **or**
- build it from this repository: run `setup\build.bat`. It uses the C# compiler that comes with
  Windows, so no .NET SDK or Visual Studio is needed for this step.

### 2. Pick a folder

Put `OneeVorteXSetup.exe` in an empty folder (for example `D:\OneeVorteX`) and run it. Everything goes
in that folder:

```
D:\OneeVorteX\
  OneeVorteXSetup.exe
  OneeVorteX\          this source; the game is built in out\build\win-amd64\RelWithDebInfo\
  tools\toolchain\     the build tools
  tools\rexglue-src\   the ReXGlue SDK
  default.xex, Media\  the game files, extracted from your disc
```

If you run it from `setup\` in a clone of this repository, it uses that clone and puts the tools and
game files next to it instead.

### 3. The build tools

**SET UP** installs them first, if they're missing: a portable toolchain
(about 1.6 GB, 1.4 GB on disk) into `tools\toolchain`, without administrator rights and without
touching the rest of your system:

- LLVM 22 (Clang and lld), CMake, Ninja, Python and MinGit;
- the MSVC C++ runtime libraries and Windows SDK, fetched from Microsoft with
  [xwin](https://github.com/Jake-Shadle/xwin). They come under
  [Microsoft's license](https://go.microsoft.com/fwlink/?LinkId=2086102), which the setup asks you to accept first.

If your PC lacks a recent Visual C++ runtime, which the game needs, it installs that too, and Windows
asks you to allow it.

### 4. Set up and build

On **Home**, choose your disc image (`.iso`) with **Browse...**, or type the folder of an extracted disc,
then press **SET UP**. After the build tools it:

1. downloads this source (or updates it),
2. builds the patched ReXGlue SDK (first time only),
3. extracts the game files from the image and checks that `default.xex` is the expected version,
4. builds the game,
5. saves the options.

The first run takes a long time (the SDK and the game are large builds). The window shows which step is
running and for how long; the **Log** tab has everything they print. If the game files are already in the
folder (`default.xex` and `Media\`), you don't need the image.

### 5. DLC (optional)

On the **DLC** tab, choose the folder with your DLC packages. The setup lists the packages of this game and
**Install DLC** extracts them where the game finds them. The *Single Pack* bundle contains every pack,
so when it's there the individual packs are skipped (installing both lists each item twice).

### 6. Options and Play

The options are on the **Settings** tab; resolution, fullscreen and VSync are on **Home** too.

| Option | |
|---|---|
| Resolution | Internal resolution: 720p (original), 1440p or 4K. With fullscreen the picture is scaled to your screen, so 1440p also looks sharper on a 1080p monitor. |
| Frame rate | Frames per second during play: 60 (original), 120 or 144. Experimental above 60; menus and story scenes stay at 60. Your screen and graphics card have to keep up, and VSync limits it to your screen's rate (see *Performance: what to expect*). |
| Texture filtering | Anisotropic filtering, or the game's own. |
| Upscaling | How the picture is scaled to your screen: Bilinear, AMD FSR 1 or AMD CAS. |
| Sharpness | Sharpening of FSR 1 (90% is AMD's default) or CAS. |
| Anti-aliasing | FXAA or FXAA extreme, applied at the game's resolution before upscaling. |
| Missing mipmaps | Removes the shimmer on distant textures the game ships without mipmaps. |
| Faster rendering | Skips copies the console needed, for much more speed above 720p. It uses about 100 MB more video memory at 1440p and 200 MB at 4K, and does nothing at 720p. Turn it off if the picture has glitches. |
| Depth of field | The game's distance blur; off gives a sharp picture. |
| Field of view | 50% to 150% of the game's own; higher shows more around the character. |
| Camera speed | How fast the right stick turns the camera, 50% to 200% of the game's own speed. |
| Wider camera range | The camera can go higher, for a view from above, and lower, moving closer to look up at the character. |
| Closer camera near walls | In tight places the camera moves closer to the character, so it can still turn all the way around. |
| Proportional text | Spaces letters by their width; off keeps the console's even spacing. |
| VSync, Fullscreen | |
| Monitor | The one the game opens on. Shown when there is more than one. |
| Mute in the background | No sound while another window is in front. |
| Skip logos and movie | Starts at the title screen, without the legal text, logos and warning before it. The opening movie doesn't play when you wait there either. |
| Game launcher at startup | Off: `onechanbara.exe` starts the game directly. Hold **Shift** while starting it, or run it with `--launcher`, to see the launcher again. |

Press **PLAY**. The options are saved to `onechanbara.toml` next to the game when you press Play or
finish the setup. **Open the game launcher** opens the game's own launcher with the same options. **Desktop shortcut**
puts an OneeVorteX icon on your desktop that starts the game.

### Save backups

Each time the game starts, it copies your saves and achievements to `user\backups`, next to
`onechanbara.exe`, in a folder named after the date and time. It does so only when they changed since the
last copy, and keeps the last ten. **Save backups** on the setup's **Home** tab opens that folder.

To go back to one, close the game and copy what's inside its folder into `user`, replacing the files there.
To keep one for good, rename its folder.

### Mods

The game can use your own files instead of the ones on the disc, which stay as they are. Make a `mods`
folder beside `Media` (**Mods folder** on the setup's **Home** tab makes it and opens it), with a folder for
each mod, and put the files in it as they are in `Media`:

```
mods\My mod\Media\Movie\d3logo.wmv
```

Only files the game already has can be replaced. When two mods replace the same file, the last one by name
is used; put a number in front of the names to order them. The log (`logs`, next to `onechanbara.exe`) lists
the mods that were loaded and any file the game doesn't have. To remove a mod, take its folder out.

Movies are WMV files.

**Texture mods are experimental.** Most textures are inside the `.can`, `.cat` and `.bin` archives, but a mod
only needs the ones it changes:

1. Press **Export textures** on the setup's **Home** tab. It saves them all as DDS files in a `textures`
   folder beside `Media` (about 11,400 files, 1.8 GB). Without the setup, run
   `onechanbara.exe --export-textures=<the folder that has Media>`; it takes a few seconds and shows nothing.
2. Edit one in a program that saves DDS, such as GIMP or Paint.NET. Keep its width, height and format: DXT3
   (BC2) and DXT5 (BC3) can stand in for each other, and the rest, such as the characters' skin and faces,
   are 32-bit with alpha (A8R8G8B8).
3. Save it in the mod at the same place, in a folder named after the archive. The game reads only the `mods`
   folder, not `textures`:

```
mods\My mod\Media\Cast\m0000010.can\body00.dds
```

The next time the game starts, it uses a copy of the archive with your texture in it. The log says why when
one can't be used. A name with a number, such as `body00 (2).dds`, is another texture of the same name in the
archive. In play the game shows the one without a number; give the others the same change to be sure.
Textures of the title screen, part of the menus and the DLC costumes are not exported. The exported files are
the game's: don't share them, only your own work.

With RecompLauncher, achievements earned with a mod that replaces files count as Casual, not Ranked.

### Translations

A translation is one text file, `text.po`, in a mod's folder. To use one someone made, put its folder in
`mods`. To make one:

1. Press **Export text** on the setup's **Home** tab. It saves the game's 1,653 texts as `text.po` beside
   `Media`. Without the setup, run `onechanbara.exe --export-text=<the file to write>`.
2. Copy the file to `mods\My translation\text.po` and translate it with [Poedit](https://poedit.net) or a
   text editor that saves UTF-8. What isn't translated yet stays in English, so you can look at your work in
   the game as you go: it reads the file each time it starts.
3. Read the log (`logs`, next to `onechanbara.exe`) when a text stays in English. It lists the ones that
   can't be used and why.

Some things to know:

- Each text says how many characters it has room for. That is what the game can take, not what fits on the
  screen, so look at the longer ones in the game.
- Keep `%s`, where the game puts a name, and the line breaks. The game doesn't break lines by itself.
- Translate `A Yes B No` the same way everywhere, with the `A` and `B`: the game draws the buttons there.
- The font gets the letters it lacks, up to 160 of them, so accents, Cyrillic and Greek work. The pause menu, the
  options and the other menus in capitals have their own letters, only A to Z: accents are left out there,
  and other alphabets don't show, so leave those texts in English or write them with A to Z.
- The title screen, the main menu and the names of the chapters and quests are pictures.
- Translations replace the English text. They don't show when the game's language is French.

The exported file is the game's: don't share it as it is, only your translation.

### Updates

When there is a newer version of the port on GitHub, the setup and the game's launcher say *Game update
available*. **Open the setup** in the launcher closes the game and starts the setup; press **Set up and
build** there to download the changes and rebuild. To check, both ask GitHub's public API when they open,
sending only the commit your copy is at. Offline, nothing is shown.

### Controls

On the **Controls** tab, click a key or button and press the one you want instead. If something else
already uses it, the two swap. **Esc** cancels. For a controller, you can also pick the button from the
list, which works with PlayStation and other pads. The game's own prompts keep showing the Xbox buttons.

**Use them to play** turns the keyboard and mouse on. They play as an Xbox 360 controller, with one of
these layouts or your own:

| Action | Xbox 360 | Mouse and keyboard | Keyboard only |
|---|---|---|---|
| Move | Left stick | W A S D | W A S D |
| Camera | Right stick | Mouse, or I J K L | Arrow keys |
| Attack | X | Left click | L |
| Kick | Y | E | P |
| Special | B | F | Backspace or `'` |
| Evade | A | Space | Space or `;` |
| Special attack 1 | X + A | X | C |
| Special attack 2 | Y + B | C | V |
| Lock on | RB | Right click | 3 |
| Reload, clean the sword | LB | Middle click or R | 1 |
| Change weapon | LT | Mouse wheel or Q | Q or I |
| Right trigger | RT | Shift | E or O |
| Pause | Start | Enter or Esc | Enter or X |
| Items | Back | Tab | Tab or Z |
| Status / Map | D-pad down / left | Arrow keys | Shift + arrow keys |
| Stick clicks | | Z / V | F / K |

**Playing co-op.** Two controllers need no setting. To play with the keyboard and one controller, turn on
**Co-op with a controller**; otherwise both control the same player. The game offers its two-player mode
when it sees two controllers, or that. Whoever presses Start at the title screen is player 1; the other
presses Start when the game asks for it. The mouse turns the camera of the keyboard's player.

The game's **Options** menu has the switches for vibration and a reversed camera; the mouse follows the
reversed camera too.

By hand, these are the `keybind_*` lines under `[hid]` in `onechanbara.toml` (`keybind_x = "LMB"`, several
keys separated by commas; a key on two buttons presses both, as for the special attacks), `pad_remap` for the controller (`"a=x,x=a"` swaps A and X), and
`left_stick_deadzone` and `right_stick_deadzone` (0 to 0.5), and `mnk_own_user` for co-op. `mouse_camera` and `mouse_sensitivity` are
under `[onechanbara]`.

### Updating

Close the game and press **Set up and build** again: it pulls the latest source and rebuilds only what
changed.

## Build by hand

From PowerShell, in this repository:

```powershell
.\get-toolchain.ps1 -AcceptMicrosoftLicense   # first time: the portable toolchain into ..\tools\toolchain
.\build-sdk.ps1                 # first time: clones ReXGlue v0.13.1 into ..\tools\rexglue-src, applies patches\, builds it
.\build.ps1                     # generates the C++ from ..\default.xex and builds out\build\win-amd64\RelWithDebInfo
```

Without `..\tools\toolchain`, the scripts use Visual Studio 2026 with the C++ tools and Clang instead
(found with vswhere). Then copy `config\onechanbara.toml` next to
`onechanbara.exe` and set `game_root` to your game folder.

## What the port changes

OneeVorteX includes game-specific patches, hooks, and configuration changes to improve compatibility, rendering quality, performance, and usability on PC.

- **`onechanbara_manifest.toml`**: Configures the game's `setjmp`/`longjmp` behavior, allowing libjpeg's error-handling path to work correctly during startup.

- **`src/mods.cpp`**: Makes the game read the files in the `mods` folder instead of its own (see *Mods*).
- **`src/translation.cpp`**: Exports the game's text, puts a translation in its place and draws the letters the
  font lacks (see *Translations*).
- **`src/textures.cpp`**: Exports the textures in the game's archives, and puts a mod's in their place.
- **`src/shader_list.cpp`**: Adds the shaders and pipelines the game is known to use to ReXGlue's shader cache as
  the game starts. The shaders come from your own copy: `src/shader_list.bin` only says where they are, and is
  made by `bench/shader_list.py`.
- **`src/save_backup.cpp`**: Copies the saves as the game starts (see *Save backups*).
- **`src/onechanbara_hooks.cpp`**: Contains game-specific runtime hooks and fixes:
  - Removes a no-op timer APC that accumulates during movies in ReXGlue 0.13.1.
  - Guards against a movie-skip race condition.
  - Fixes a deadlock between the main and loading screen threads that could leave a black screen when a movie started.
  - Fixes the original game leaving a thread and its open files behind each time a level ended or restarted.
  - Keeps the game's arc-cosine from returning invalid numbers when rounding goes just above 1.
  - Fixes the original game's horizontal lines across blur, slash and splash effects.
  - Fixes holes in a character that fades out close to the camera.
  - Skips the original Xbox 360 storage-device selection screen.
  - Optimizes DLC scanning to avoid unnecessary repeated checks and loading screens.
  - Adds a QUIT option to the main menu, allowing the game to exit normally, and centres the menu.
  - Replaces "Xbox 360 console" and "your console" with "PC" in the game's messages.
  - `onechanbara.depth_of_field` off skips the depth-of-field pass (through SDK patch `0004`).
  - `onechanbara.fov_scale` widens or narrows the camera's field of view.
  - `onechanbara.camera_speed` changes how fast the right stick turns the camera.
  - `onechanbara.mouse_camera` turns and tilts the camera by as much as the mouse moves, and `onechanbara.mouse_sensitivity` sets how much.
  - `onechanbara.wide_camera_range` raises and lowers the camera's height limits, moves it in as it is lowered, keeps it 40 below the ceiling (the stage's ceiling map, `sub_8227F5B8`), and tilts it as fast as it turns.
  - `onechanbara.skip_intro` starts the game's front end at the title screen, loading the menus right away, and holds the title's idle timer that opens the movie.
  - `onechanbara.camera_pull_in` moves the camera in to where no wall is in between, where the game cancels the turn or swings the camera away. It also keeps a high camera on this side of the stage's walls; low fences it still looks over.
  - Loads and saves with the one profile there is, whichever controller player 1 pressed Start on. The game looks for one on that controller, and said to sign in when it was not the first.
  - Fills the open top of the sky in chapter 11 and at the start of chapter 12 with cloud grey instead of black.
  - Fixes frame-timing issues caused by Windows timer wake-up latency, maintaining consistent 60 FPS pacing.
  - Adds the frame rate option: lets the game's own time step go below a 60th of a second, and scales what still counts frames, such as hair, cloth, sword trails and vibration.

- **`patches/`**: Contains patches to the ReXGlue SDK:
  - `0001` adds `gpu.xenos.generate_missing_mips`, which generates missing mipmaps for the game's DXT textures, reducing shimmering and visual noise on distant surfaces.
  - `0002` decodes Xenos float16 vertex data with its extended range, which fixes the sky missing in stage 12.
  - `0003` adds `gpu.xenos.tiled_depth_resolve_fix`, which gives the depth-of-field mask the real scene depth. It removes the white haze that water splashes left above characters and the shadow seam near the ground (Xenia shows the same glitch). The port reserves 8 MiB of guest memory at launch for it.
  - `0004` adds `gpu.xenos.skip_pixel_shaders`, which skips the draws of the given guest pixel shaders, to turn an effect off.
  - `0005` logs an invalid resolve sample selection once instead of on every resolve; the game does it about 1600 times a second in some scenes.
  - `0006` adds `gpu.xenos.present_effect` (`bilinear`, `cas` or `fsr`), AMD FidelityFX CAS and FSR 1 presentation scaling ported from Xenia, with `present_cas_sharpness` and `present_fsr_sharpness_reduction`. D3D12 only.
  - `0007` makes the game use the high-performance GPU on laptops with integrated and discrete graphics, instead of the integrated one.
  - `0008` adds `gpu.xenos.skip_transfers_under_overwriting_rectangles` (on by default). The game clears each of its three 2x MSAA tiles with a rectangle drawn to a 4x MSAA view of the same EDRAM, and the SDK used to transfer the whole tile to that view just before the clear overwrote it. When a single rectangle draw is proven on the CPU to overwrite every bound render target in an area, that area is no longer transferred. D3D12 only, and only with `async_shader_compilation` off (the port's default). Measurements are in `bench/REPORT.md`.
  - `0009` adds `gpu.xenos.depth_bias_vertex_shaders` (`hash:slope:units` entries), a polygon offset for the draws of the given guest vertex shaders. The game draws the glow under the experience orbs as a flat quad at ground height with no depth bias, so on uneven ground the floor hid all or part of it and it flickered as the camera moved. The port biases only that shader (`1D105254AC07FFEB:-4:-1024`). D3D12 only.
  - `0010` adds `gpu.xenos.partial_resolved_texture_reload` (on by default). When a resolve overwrites only part of a resolution scaled texture, such as one tile of the frame, only the rows it covers are reloaded instead of the whole texture. It mostly helps the blur of Ecstasy mode. D3D12 only.
  - `0011` skips the 8 stencil draws of a render target transfer in areas the game has just cleared to zero stencil, where they write nothing. It follows `gpu.xenos.skip_transfers_under_overwriting_rectangles`. D3D12 only, on GPUs without stencil export from pixel shaders, such as Nvidia.
  - `0012` clears the new render target in hardware instead of transferring an area the game has just cleared, when the values are certain (depth 0 or 1, stencil 0 and a constant color). It follows `gpu.xenos.skip_transfers_under_overwriting_rectangles`. D3D12 only.
  - `0013` adds `gpu.xenos.tiled_depth_resolve_fix_last_only` (on by default), which makes the `0003` fix save the depth of a frame tile only when it is expected to be the last time in the frame, going by the last 120 frames, instead of up to 11 times. When an effect stops, one frame can use the depth of the previous one.
  - `0014` adds `ui.achievement_toasts` (on by default), so the game can hide ReXGlue's unlock toast while RecompLauncher shows its own.
  - `0015` adds `hid.pad_remap`, which swaps controller buttons, and lets Shift, Ctrl, Alt and the mouse wheel be used as keys. Holding one of the first three no longer stops the other keys. It also makes the stick dead zone work in every direction, and makes a locked pointer report the mouse's motion when it was outside the window at the start.
  - `0016` adds `hid.mnk_own_user`, which gives the keyboard and mouse a player of their own, with the controllers after it.
  - `0017` lets the launcher save `hid.mnk_own_user` before it restarts the game. Without it, **PLAY** showed an error instead of starting the game.
  - `0018` adds `gpu.xenos.resolve_to_textures` (on by default, Direct3D 12 only): above 720p, a finished picture is copied straight into a texture instead of through the emulated EDRAM and memory. When something else needs that memory, the picture is written there first.
  - `0019` runs the game's unbuffered asynchronous reads, such as the music's, in the background. They used to hold up the thread that asked, and with it every sound the game wanted to play. Reads that take 100 ms or more are written to the log.

- **`config/onechanbara.toml`**: Provides the default PC configuration:
  - 3x internal rendering resolution (2160p).
  - 16x anisotropic texture filtering.
  - Automatic missing mipmap generation.
  - Proportional text spacing.
  - XInput prioritized for controller support.
  - All content licenses enabled, avoiding console-specific content restrictions.

## DLC by hand

ReXGlue lists only folders as content. Extract a package with
`rexglue vfs dump <package> <folder named like the package>` into
`<exe folder>\user\0000000000000000\445007EA\00000002\`. Install either the *Single Pack* bundle or
the individual packs, not both: the bundle contains them all and both give duplicate entries.

## Compatibility / Gameplay Testing
The game was successfully played from start to finish in single-player mode using OneeVorteX. No crashes or gameplay issues were encountered during the playthrough.

## Credits

- Setup banner: [SteamGridDB hero 86526](https://www.steamgriddb.com/hero/86526).

## Legal / Licensing

This repository contains only the original code written for the OneeVorteX port
(hooks, patches, configuration, and build scripts). It is licensed under the
MIT License (see `LICENSE`).

**This repository does not contain any game code, assets, or data from
Onechanbara: Bikini Samurai Squad (or any other game).**

- The C++ generated by ReXGlue from `default.xex` is a mechanical translation of
  the original Xbox 360 executable and is therefore a derivative work of the game.
  It is deliberately git-ignored (`generated/`) and must never be committed or
  distributed.
- You must supply your own legally obtained copy of the game (disc dump /
  `default.xex` + `Media\` folder) and any DLC you wish to use.
- ReXGlue itself is licensed under the BSD 3-Clause License. See the ReXGlue
  repository for its full terms.

The MIT license of this project covers only the port-specific code present in
this repository. It does not grant any rights to the original game, its assets,
or the generated recompiled code.
