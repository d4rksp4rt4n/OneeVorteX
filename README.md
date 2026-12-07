# OneeVorteX

A native PC port of the Xbox 360 game *Onechanbara: Bikini Samurai Squad* (title ID `445007EA`),
built by statically recompiling the game's executable with the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk).

This repository holds only the port's own code. It contains no game code or data: you need your
own copy of the game. The C++ that ReXGlue generates from `default.xex` is a translation of the game
and is git-ignored (`generated/`); never commit or share it, or anything from the disc or the DLC.

## Requirements

- Windows, Visual Studio 2026 with *Desktop development with C++* and *C++ Clang Compiler for
  Windows* (Clang 20 or newer), Git.
- The extracted disc (`default.xex` and `Media\`), one folder above this repository by default.

## Build

From an x64 Developer PowerShell:

```powershell
.\build-sdk.ps1                 # first time: clones ReXGlue v0.13.1 into ..\tools\rexglue-src, applies patches\, builds it
.\build.ps1 relwithdebinfo      # generates the C++ from ..\default.xex and builds out\build\win-amd64\RelWithDebInfo
```

Then copy `config\onechanbara.toml` next to `onechanbara.exe` and set `game_root` to your disc folder.

## What the port changes

- `onechanbara_manifest.toml`: the game's `setjmp`/`longjmp`, so libjpeg's error path works at boot.
- `src\onechanbara_hooks.cpp`: drops a no-op timer APC that ReXGlue 0.13.1 piles up during movies,
  and guards a movie-skip race.
- `patches\`: SDK patch adding `gpu.xenos.generate_missing_mips`, which builds mipmaps for the DXT
  textures the game ships without them (removes distant shimmer).
- `config\onechanbara.toml`: 3x internal resolution, 16x anisotropic filtering, mip generation,
  XInput first, every content license.

## DLC

ReXGlue lists only folders as content. Extract a package with
`rexglue vfs dump <package> <folder named like the package>` into
`<exe folder>\user\0000000000000000\445007EA\00000002\`. Install either the *Single Pack* bundle or
the individual packs, not both: the bundle contains them all and both give duplicate entries.
