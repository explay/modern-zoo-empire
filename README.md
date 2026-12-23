# Modern Zoo Empire

**Zoo Empire widescreen fix, high resolution and high FPS mod for Windows 10 and Windows 11.**

Modern Zoo Empire makes the 2004 zoo game **Zoo Empire** (Enlight Software) run properly on current PCs: real
widescreen (16:9, 16:10 and ultrawide), 1440p and 4K, your monitor's full refresh rate, sharp text, and a
settings menu inside the game.

It is a single DLL. It changes the game in memory only, so `ze.exe` is never modified.

[Website](https://explay.github.io/modern-zoo-empire/) | [Strona po polsku](https://explay.github.io/modern-zoo-empire/pl.html) | [Download](https://github.com/explay/modern-zoo-empire/releases/latest)

![Original game compared with Modern Zoo Empire](docs/before-after.jpg)

## What it does

- **Widescreen** in the shape of your monitor, with the menus centred and the toolbars reaching both edges
- **Full monitor resolution** in a borderless window, so Alt+Tab is quick
- **Smooth movement** at your monitor's refresh rate instead of 30 FPS, with camera speed unchanged
- **Sharp interface text**, redrawn from the Verdana font in Windows
- **Antialiasing, anisotropic filtering**, longer draw and grass distance, sharper water reflections
- **Better camera**: zooms out further, adjustable zoom speed, drag the zoo with the middle mouse button
- **No more flickering** water and distant models
- **Fixes**: zoo photos no longer come out black, the brightness slider works in a window, and
  Alt+C screenshots no longer crash the game on wide screens, and
  the picture comes back by itself after the monitor slept or the display mode changed
- **Quiet in the background**: mutes and slows down while you use another program

Everything can be changed in the game: press **Insert**.

![Settings menu](docs/settings-menu.jpg)

## Supported versions

| Game version | Language tested |
|---|---|
| 1.21 (November 2004) | Polish |
| 1.22 (December 2004) | English, Polish |

Older English copies: install the [official patches](https://community.pcgamingwiki.com/files/file/836-zoo-empire-official-patches/)
1.20 and then 1.22 first. The version is shown in the corner of the main menu.

Polish copies: 1.21 works as it is. For 1.22, install only `ze.exe` from the 1.22 patch, because its other files
are English; the mod adds the Polish letters that this version lacks.

With any other `ze.exe` the mod switches itself off and says so in `zemod.log`.
You need your own copy of the game; nothing from it is included here.

## Install

1. Download the latest zip from Releases.
2. Copy `DINPUT8.dll` and `zemod.ini` into the game folder, next to `ze.exe`.
3. Start the game as usual.

If you used dgVoodoo or another Direct3D wrapper for this game, remove it first.

The first start takes a little longer, because the sharp fonts are drawn once and saved in `zemod_fonts`.

## Uninstall

Delete `DINPUT8.dll`, `zemod.ini`, `zemod.log`, `VIDEO.DAT` and the `zemod_fonts` folder.
The mod sets the resolution stored in `VIDEO.DAT`; run the game's own `VSetting.exe` afterwards to choose one again.

## Settings

Press **Insert** in the game and use the mouse or the arrow keys. Options marked `*` need a restart.
The same settings, and a few more such as the menu key, are in `zemod.ini`, with a comment for each.

The game's own options keep working. *Draw distance* and *grass distance* in the game are multiplied by the
values in the mod menu, so lower either one if a large zoo runs slowly.

## Questions

**Does Zoo Empire work on Windows 11 and Windows 10?** Yes. This mod was made and tested on Windows 11, and it is meant for Windows 10 too.

**How do I play Zoo Empire in widescreen, 1440p or 4K?** Install the mod; it follows your monitor by itself.

**How do I remove the 30 FPS limit?** The mod does it. The limit follows your monitor, or choose one in the menu.

**The middle button rotates instead of dragging.** One of the game's own mouse schemes uses that button to
rotate; the mod leaves it alone then.

## Known limits

- The game runs on one processor core, so a very large zoo can drop below your monitor's refresh rate.
- Pages made for 1024x768, such as New Career and Free Game, are centred rather than stretched.

## Reporting a problem

Please attach `zemod.log` from the game folder. It is overwritten at every start, so copy it before you
start the game again. After a crash it contains the crash address.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Reports from other language versions are especially welcome.

## Building

You need Windows PowerShell and a MinGW-w64 GCC in `PATH`; a 64-bit-only one is fine.

```powershell
.\build.ps1                              # build\DINPUT8.dll
.\build.ps1 -Install "C:\Games\Zoo Empire"
.\build.ps1 -Package                     # zip for a release
```

| File | Contents |
|---|---|
| `src/main.c` | DirectInput stand-in, picks the code for the game version |
| `src/zemod.c` | game patches: layout, camera, start-up |
| `src/d3dhook.h` | Direct3D 9: resolution, antialiasing, water, photos, brightness, frame pacing |
| `src/menu.h` | settings menu, input, background behaviour |
| `src/fonts.h` | sharp font generator |
| `src/polish.h` | Polish letters in version 1.22 |
| `src/testmode.h` | off-screen scripted test mode, only in `-Test` builds |
| `src/addr_122.txt` | version 1.21 addresses translated to version 1.22 |

To support another version, add its `addr_*.txt`, list it in `build.ps1`, and add its PE timestamp to `main.c`.

## Legal

This is an unofficial fan project, not connected with Enlight Software. Zoo Empire and its artwork belong to
their owners. The mod is free software under the [GNU General Public License, version 3](LICENSE).
