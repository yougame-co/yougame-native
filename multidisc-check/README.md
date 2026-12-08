# Melee + Brawl check

A tiny native test program for builds that need more than one of the player's games
(`also_requires`). It opens a window that says which discs the
YouGame app handed it and what each disc says it is: game ID, revision and title from the
disc header. It reads only the header bytes of each disc image. It never copies, sends or
ships anything from either game, and the build contains no Nintendo code or data.

The app passes the discs two ways, both read here:

- arguments, from `yougame-native.json`: `--disc {disc} --disc-brawl {disc:brawl} --brawl-files {disc:brawl:files}`
- environment: `YOUGAME_DISC_BASE`, `YOUGAME_DISC_BRAWL` and `YOUGAME_DISC_BRAWL_FILES`

`--brawl-files` (or `YOUGAME_DISC_BRAWL_FILES`) is the read-only folder with Brawl's unpacked game partition
(`files/` and `sys/`, see `{disc:<slot>:files}` in `https://yougame.co/sdk.md`). The window shows how many files it holds
and their total size (counting stops at 20,000 entries), the size of `sys/main.dol`, the first five names in
`files/stage/melee/` and how many files are under `files/sound/`. It also lists each top folder under `files/` with its size, so a build can declare only the folders it reads
(`"discs": {"brawl": {"files": [...]}}`). It reads only names and sizes: it never opens,
copies or sends any of those files. An app too old for `{disc:brawl:files}`, or a disc not unpacked yet, shows
"Brawl's files: not given".

It reads plain ISO/GCM, WBFS, RVZ, WIA and CISO headers. Escape closes the window.

| OS | Build |
|---|---|
| Windows | `x86_64-w64-mingw32-gcc -O2 -municode -mwindows main_win.c -o multidisc-check.exe -lgdi32 -lshell32` |
| macOS | `clang -O2 -fobjc-arc -framework Cocoa main_mac.m -o multidisc-check` |
| Linux | `cc -O2 main_x11.c -o multidisc-check -lX11` |

Ship each build with `yougame-native.json` beside the program.
