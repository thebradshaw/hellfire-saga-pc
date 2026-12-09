A port of **Sonic the HellFire Saga** for Windows and Linux, and now Android
and Xbox (both experimental), made by Vibe Slop Studios.

**You need your own ROM.** This download contains no game data. Bring the
HellFire Saga v2.11 ROM, already patched onto your own Sonic 3 ROM (SHA-1
`f8f57b7295c93ee30fc02340051d081a060f8e17`), and drag it onto the launcher.

**Windows:** unzip and run `hellfire.exe`.
**Linux (x86-64):** extract and run `./hellfire`. Needs SDL2
(`sudo apt install libsdl2-2.0-0`).
**Android (experimental):** install `hellfire-saga-android-experimental.apk`
(allow installs from your browser or file manager), tap **Choose ROM** and
pick your patched ROM.
**Xbox (experimental):** `hellfire-saga-xbox-experimental.zip` is a UWP app for
an Xbox One or Series X|S in **Developer Mode** (needs a Microsoft Partner
Center developer account; the Xbox Store doesn't allow apps like this).
Install the `.msix` plus the file in `Dependencies` through the Xbox Device
Portal, then in Dev Home set its App type to **Game**. On the setup screen
press A and pick your already patched ROM from a USB drive; View opens the
pause menu. Not yet tested on a real console. Full steps are in
`README-XBOX.md` in the zip.

New in 1.3: **Android and Xbox apps (experimental)**
- The same game as on PC, for Android 5.0 or newer: Mania mode, boss bars,
  the soundtrack player, 120 FPS mode, and native code, which the phone
  compiles from your ROM when you press Play (a few seconds).
- Touch controls: a D-pad and one action button, plus Start and pause.
  They hide when you use a controller (Xbox, PlayStation, Switch Pro and most
  Bluetooth pads work).
- Back pauses. Going to the home screen pauses and saves.
- Not yet tested on many real phones. If something is wrong on yours, please
  open an issue.

New in 1.2: **120 FPS mode (experimental)**
- On a 120 Hz (or faster) screen, the game can now show twice as many
  pictures a second. Between each pair of real frames it draws one in-between
  frame, with the level and every sprite halfway along.
- The game itself still runs at exactly 60 frames a second, so physics,
  animations, palettes and boss patterns are unchanged.
- Level edges are drawn exactly as the game drew them, even at top speed and
  in Mania mode. On camera cuts, screen shakes and a few other moments it
  simply shows the real frame twice.
- Off by default: turn it on under Options → Frame rate → 120 FPS
  (experimental).

New in 1.1: **Sonic Mania mode**: the game plays at 424×240 by default, with
black bars that close in from all four sides for boss fights and cutscenes.

What's in it:
- Sonic Mania mode (424×240) and 400×224 widescreen, with black bars that
  slide in for boss fights and cutscenes
- The game's 68000 code is recompiled to native C from your ROM when you press
  Play (about a second). **Game code** in the launcher options switches to
  the emulated CPU instead.
- Experimental 120 FPS mode, VSync, CRT effects, optional invincibility, bug fixes
- Soundtrack player with the official album's track names
- Launcher art by SAWhane

Credits: the HellFire Saga team; SAWhane; Genesis Plus GX by Eke-Eke and
Charles MacDonald (non-commercial license: these builds may not be sold);
TinyCC (LGPL 2.1). Sonic the Hedgehog 3 © SEGA; this is an unofficial, free
fan project.

Enjoying it? You can [buy me a coffee](https://buymeacoffee.com/chrisbradshaw).
