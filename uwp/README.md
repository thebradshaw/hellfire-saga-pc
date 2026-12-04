# HellFire Saga on Xbox (experimental)

An experimental Xbox build of the HellFire Saga port, as a UWP app. It is the
same C game as the PC version, with the same launcher, Sonic Mania widescreen,
boss-fight bars, soundtrack player and native (recompiled) game code.

**It only runs on an Xbox in Developer Mode** (or on a Windows 10/11 PC, for
testing). Microsoft doesn't allow apps like this in the Xbox store, and a
console in its normal retail mode can't install it.

## What you need

- An Xbox One or Xbox Series X|S switched to **Developer Mode**. That needs a
  Microsoft Partner Center developer account; see Microsoft's
  [Xbox Developer Mode activation](https://learn.microsoft.com/windows/uwp/xbox-apps/devkit-activation)
  page. In Developer Mode, retail games don't run until you switch back.
- Your own **already patched** HellFire Saga v2.11 ROM (`.gen` or `.bin`).
  The app does not include the game and doesn't patch ROMs.

## Install

1. Download `hellfire-saga-xbox-uwp-experimental` from the
   [Build workflow](https://github.com/thebradshaw/hellfire-saga-pc/actions/workflows/build.yml)
   and unzip it.
2. On the Xbox, open **Dev Home** and turn on the **Device Portal**. Open the
   address it shows in a browser on your PC.
3. In the Device Portal, choose **Add**, pick `HellFireSaga-xbox-experimental.msix`
   (or `.appx`), and on the next page add the files from the `Dependencies`
   folder too. Install.
4. In Dev Home, highlight the app, press the **View** button, choose
   **View details**, and set **App type** to **Game**. Games get more memory
   and CPU, which the native code build at start-up needs.

## Your ROM

- Press **A** on the setup screen and pick the ROM from a USB drive. The app
  checks it and keeps a copy in its own storage, so you only do this once.
- Or, in the Device Portal's **File explorer**, upload the ROM as
  `LocalAppData\HellFireSagaPC.Experimental_...\LocalState\rom.gen`.
  The app finds it at start.

## Controls

| Xbox controller | Game |
|---|---|
| D-pad / left stick | Move |
| X, A, B | Genesis A, B, C |
| LB, Y, RB | Genesis X, Y, Z |
| Menu | Start |
| View | Pause menu (the Xbox button belongs to the system) |

## Known limits

- Experimental: not yet tested on a real console. Please report what works.
- Native game code needs the app's `codeGeneration` permission (in the
  manifest). If the console refuses it, the game still runs, on the emulated
  68000; **Options → Game code** shows which one you got.
- The 120 FPS mode only helps on a TV and console set to 120 Hz.
- The package is signed with a throwaway test certificate. To install it on a
  Windows PC instead, first add `HellFireSagaPC-test.cer` to
  **Local Machine → Trusted People**, then open the package.

## Building it yourself

On Windows with Visual Studio 2022 (with the Universal Windows Platform
workload) and the SDL2 2.30 source:

```
cmake -B build-uwp -G "Visual Studio 17 2022" -A x64 -DCMAKE_SYSTEM_NAME=WindowsStore -DCMAKE_SYSTEM_VERSION=10.0 -DHF_SDL2_SOURCE=C:/path/to/SDL2-2.30.9
cmake --build build-uwp --config Release --target hellfire -- /p:GenerateAppxPackageOnBuild=true /p:UapAppxPackageBuildMode=SideloadOnly /p:AppxBundle=Never
```

The Windows and Linux builds don't use anything in `uwp/` or `src/uwp/`.
