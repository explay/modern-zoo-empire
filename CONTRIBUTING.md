# Contributing

Bug reports, testing on other language versions, and pull requests are all welcome.

## Reporting a bug

Open an issue with the *Bug report* form and attach `zemod.log` from the game folder. Copy it before starting
the game again, because every start overwrites it.

## Other versions of the game

If the log says that your `ze.exe` is not supported, open an issue with the number from that line, the language,
and the version shown in the main menu. Please do not upload the exe or any other game file.

## Changing the code

1. Fork the repository and make a branch.
2. Build with `.\build.ps1 -Install "C:\Games\Zoo Empire"` (needs a MinGW-w64 GCC in `PATH`).
3. Try it in the game: main menu, loading a zoo, the settings menu, Alt+Tab.
4. Open a pull request that says what changed and which game version and language you tested.

Some things to know:

- The mod is C without a C runtime. New Windows functions must be added to the list in `build.ps1`.
- All addresses in the source are for version 1.21. Put the matching 1.22 address in `src/addr_122.txt`;
  the build stops if one is missing.
- Check the original bytes before patching, and skip the patch with a log line if they differ.
- The game's files on disk must stay untouched.
- A new setting needs a line in `g_items` (`src/menu.h`), in `zemod_init`, and in `zemod.ini`.
- `.\build.ps1 -Test` makes a build that runs hidden and follows commands; see `src/testmode.h`.

Never add game files, or images and fonts taken from them. Screenshots are fine.

By contributing you agree that your work is published under the GNU GPL, version 3.
