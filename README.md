# YouGame plugin for native games

The YouGame plugin for any native game: one C header, `yougame.h`, for a game written in C or C++
with any engine or none. It gives the game YouGame's scores, leaderboard, saves, the player's name,
the feedback sheet and the play menu. For Unreal, use the YouGame Unreal plugin
(https://github.com/yougame-co/yougame-unreal) instead. Public copy, pinned by release tag:
https://github.com/yougame-co/yougame-native.

It talks only to the YouGame desktop app on the same computer. It never contacts a server. With no
app, the feedback call can open the game's YouGame page in the player's browser. MIT licence
(`LICENSE`).

## Get it

Pin a release tag (each tag is also a zip on the repo's Releases page):

```sh
git clone --depth 1 --branch v0.1.22 https://github.com/yougame-co/yougame-native
```

| Path | What it is |
|---|---|
| `yougame.h` | The plugin: one C99/C++ header. Copy it into your game. Steps for coding agents: `AGENTS.md`. |
| `yougame_net.h` | The online client (rooms, matchmaking, direct links) over the same app connection. |
| `yougame_start.h` | Optional start hook: offers the YouGame app when a player starts the game on their own. |
| `online/` | `yougame_online`, the shared library that runs online play in the game's own process when no app is open. Self-contained CMake build with vendored, pinned dependencies; tests: `bash online/tests/run.sh`. See `online/README.md`. |
| `example/`, `tests/` | Small sample programs and the header's unit tests. |
| `multidisc-check/` | A sample native build that reads the player's own discs. |

The full SDK reference is https://yougame.co/sdk.md and the publish guide is https://yougame.co/publish.md.

## Production or staging

Production is the default: a build that sets nothing talks to yougame.co and the YouGame app. One field
opts a test build into staging (staging.yougame.co and the YouGame Staging app):

```c
yg_config config = {0};
config.game_slug = "my-game";
config.staging = 1;        /* leave out (0) for production */
```

Started on its own, the copy looks only for the app of its own YouGame, and the feedback page opens on
that site. Set `yg_start_options.staging` (the start hook) to the same value. Started by the app, it uses
that app's site whatever the field says. Unreal: Project Settings > Plugins > YouGame > **Use Staging** (off by
default). A web game: load `https://yougame.co/sdk.js` (staging: `https://staging.yougame.co/sdk.js`).

## What the app answers today

From reading the app's code. Run for real so far (2026-11-13): on Windows only, a test program built on this
header, started on its own next to the signed staging app, got hello, the player (sent a moment after
hello), `mpCode` and `mpRank`. Nothing else here has been run against the real app yet: no Mac or Linux
run, no `mpTicket`, no feedback call, and no game the app starts.

A copy started on its own looks only for the app its `config.staging` names: a production build (the
default) next to only the YouGame Staging app finds nothing, and says so once in its log.

- **A game the YouGame app starts:** every call below, over stdin and stdout. On Mac and Linux only
  when the build ships `yougame-native.json` beside its entry; without it every call answers
  `notAvailable`.
- **A game started on its own,** while a YouGame app built from the latest code is open (the staging
  app today) and the player is signed in: only hello and feedback answer, and on Windows also the
  player, `requestName`, `mpCode` and `mpRank` (`mpTicket` only in the staging app). On Mac and Linux
  hello has no player. Scores, the leaderboard, saves, setting a name and the menu answer `notYet`.
- **No YouGame app open:** every call answers `notAvailable`; feedback can open the game's page in
  the browser.

The details, and what has not been checked yet, are under "Platforms and how the game was started".

## The start hook (`yougame_start.h`)

One call when the game starts, before anything online. The game draws nothing. The hook never brings
up YouGame's client window or a game page, and never brings a running YouGame forward: a standalone
game stays the only thing on screen.

| YouGame on this computer | Windows | macOS | Linux |
| --- | --- | --- | --- |
| Running for this user | Nothing shown. `YG_START_RUNNING` | Same | Same |
| Not running, just quit to install an update (valid marker, under 20 s old or installed version below `to`) | Nothing started or shown. `YG_START_UPDATING` | No update-marker branch | No update-marker branch |
| Installed, not running, passes platform checks, at least `tray_from` | No window, tray icon only (`yougame[-staging]://tray`). `YG_START_OPENED` | Hidden background launch with `--yougame-tray`, menu bar icon only; Dock icon remains. `YG_START_OPENED` | Start the registered AppImage with the tray link, without a window. `YG_START_OPENED` |
| Installed, older than `tray_from`, or version unreadable | Not started: small window, "Update YouGame to play online" | Same | Same, using `X-YouGame-Version` |
| Installed, but `no_open`, no valid `tray_from`, wrong identity or failed file checks | Not started: small window, "Open YouGame to play online" | Same | Same |
| Installed, game running as administrator | Not started: small window, "Online can't start from here", Play offline only | n/a | n/a |
| Started quietly, `open_wait_ms` set, update marker appears while waiting | Stops waiting, nothing shown. `YG_START_UPDATING` | Marker not read; waits for channel | Same as macOS |
| Started quietly, `open_wait_ms` set, channel absent at timeout | Small window, "YouGame didn't open" | Same | Same as macOS |
| Not installed | Small window, "Play <name> online" ("Play online with YouGame" with no name), **Get YouGame**: pressing it closes the window and installs YouGame in the background (`YG_START_GETTING`, below) | Small window, "Play <name> online" ("Play online with YouGame" with no name), **Get YouGame** | Same as macOS |

The small window is YouGame's own. On Windows it is drawn by the hook: a dark card with YouGame's
logo, the game's name in the title, a Matchmaking / Friends / Ranked row, and two buttons, the main
one white. It follows the screen's scale, and keyboard (arrows, Enter, Esc) and a controller (D-pad,
A, B) work it. macOS and Linux show a system dialog with the same words for now. Its buttons:
**Get YouGame** (or **Update YouGame**; opens YouGame's download page in the browser,
`YG_START_OFFERED`) and **Play offline** (`YG_START_DECLINED`). On Windows, "Open YouGame to play
online" and "YouGame didn't open" have **Open YouGame** as the main button instead: the same checked
tray start at any version, now that the player asked, also with `no_open` or no `tray_from` (pressing
Open is the player's own choice). The window may have been up a while, so it first looks again: a
YouGame already running is taken as is (`YG_START_OPENED`), and one that quit to install an update
returns `YG_START_UPDATING`. After the start, `open_wait_ms` applies as on the first try
(`YG_START_OPENED`, or `YG_START_UPDATING` when the marker appears). Started but not up in time:
`YG_START_DECLINED`, with no download page, since the app is still starting. If it won't start at all,
the download page opens as with Get YouGame. On Windows, YouGame not installed, **Get YouGame** closes the window at once and returns
`YG_START_GETTING`; the game keeps running offline. A worker in the game's process downloads the site's
start installer (the full YouGame app, about 145 MB), checks it is whole and signed by Fluo Inc., runs it silently (per-user, never elevated), then
starts YouGame in the tray. The game polls `yg_start_get_progress(&percent)`, even every frame, and
draws its own short line ("Installing YouGame… 42%"): `YG_START_GET_DOWNLOADING` (percent 0-100),
`YG_START_GET_INSTALLING`, `YG_START_GET_READY` (YouGame is started: connect as after
`YG_START_OPENED`) or `YG_START_GET_FAILED` (the download page was opened). While it runs, another
`yg_start` call returns `YG_START_GETTING` with no window. The game must keep running for the install to
finish. macOS, Linux, a game run as administrator and `YG__START_GET_INSTALL 0` open the download page
instead (`YG_START_OFFERED`). The window's height follows its text.
`tests/yougame_start_render.c` (Windows only) lays out the window offscreen at 100% to 300% for
four names, fails if a button leaves the text column or the panel's name leaves the panel, and
saves pictures for "Melee Unlocked" at 100%, 150% and 200%. The administrator window has one button, **Play offline**, which
starts the game (`YG_START_DECLINED`). It waits for an answer, and every answer and every failure
returns, so the game starts as usual. The words for every state are built in one place in the
header (`yg__start_compose`), shared by every system. YouGame is "a free app", never "the free app".

- `name`: the game's name as the window prints it ("Play Melee Unlocked online"). 1 to 40 letters,
  digits, spaces and `. , ' - : ! & + ( )`; empty or anything else and the window says "this game".
- `needs`: set to 1 for a game that needs YouGame to run at all. The other button is **Quit**
  (`YG_START_DECLINED`: quit the game), the words drop "online", and it asks at every start.

**Play offline, once** (at start only): when the player presses Play offline in the window shown at
start, the hook notes it for this game (an empty file under `%LOCALAPPDATA%\YouGame Start`,
`~/Library/Application Support/YouGame Start` or `~/.local/state/yougame-start`). From then on that
game's start acts as `YG_START_ASK_LATER`: no window, and the game asks at its YouGame button with
`YG_START_ASK_ON_USE`. Never for `needs`, on use, or from the administrator window.

```c
#define YOUGAME_START_IMPLEMENTATION
#include "yougame_start.h"

yg_start_options o = {0};
o.game = "your-game-slug";
o.staging = 1;             /* a test build, for the staging app */
o.tray_from = "0.13.1407"; /* the first shipped version with quiet start on the target OS */
o.name = "Your Game";      /* printed in the window */
yg_start(&o);
```

**When to ask** (`ask`): the game decides when the player sees the small window.

- `YG_START_ASK_AT_START` (0, the default, so a zeroed struct keeps it): as above, at start.
  Suits a game that needs YouGame to play at all, such as one that uses it for controller
  support or plays only online.
- `YG_START_ASK_LATER` (1): at start, start an installed, new enough YouGame in the tray as
  above, but never show the window. Returns `YG_START_RUNNING`, `YG_START_OPENED` or
  `YG_START_UPDATING`, or else `YG_START_INSTALLED` / `YG_START_MISSING`, with nothing shown.
- `YG_START_ASK_ON_USE` (2): call this when the player presses something that needs YouGame
  (Online, Friends, a YouGame button). The same checks and window as at start; its **Play offline**
  goes back to the game. The button says what it does, so no sentence explains it.

A game that plays offline and has online as one choice in its menu calls `yg_start` with
`YG_START_ASK_LATER` at start and with `YG_START_ASK_ON_USE` when the player picks online, so
nothing stands between the player and the game. Any other value acts as at start.

```c
o.ask = YG_START_ASK_LATER;   /* at start: tray start if it can, no window */
yg_start(&o);
/* ...later, the player picks Online: */
o.ask = YG_START_ASK_ON_USE;
yg_start_result r = yg_start(&o);
if (r == YG_START_RUNNING || r == YG_START_OPENED) { /* go online */ }
```

**While YouGame updates** (`YG_START_UPDATING`): an older YouGame that finds an update quits within
seconds to install it and comes back about a minute later. The hook then shows nothing and returns
`YG_START_UPDATING`; the game shows **its own** short line, such as "YouGame is updating, online is
back in a minute", and calls `yg_start` again about every 10 seconds, for at most 5 minutes (then
carries on without YouGame). To show the version, give the hook a buffer. It is written on
`YG_START_UPDATING`, always NUL-terminated and cut to fit; with `update_to_magic` set it is also
cleared at entry, so it reads empty on every other result:

```c
char to[33];
o.update_to = to;
o.update_to_cap = sizeof to;
o.update_to_magic = YG_START_UPDATE_TO_MAGIC; /* also clears `to` at entry */
if (yg_start(&o) == YG_START_UPDATING) show_line("YouGame is updating to %s", to);
```

`update_to`, `update_to_cap` and `update_to_magic` are the last fields of `yg_start_options`.
**Zero-initialize `yg_start_options` (`= {0}` or `memset`) before setting any field.** A struct left
with stack garbage in `update_to`/`update_to_cap` can be written through on `YG_START_UPDATING`.
Callers of the older header that set only `update_to` and `update_to_cap` get the version too; without
the magic, the buffer is left as the game set it on other results.

**The update marker** is the app's half (desktop PR 1777): right before it quits to install, it writes
one line of UTF-8 JSON, `{"v":1,"from":"0.13.1412","to":"0.13.1415","at":1763106830000}` (`at` = epoch
milliseconds when it quit), to `updating.json` in its profile folder (Electron's `userData`). For
production the hook reads **two** folders, `%APPDATA%\yougame-desktop\` first, then
`%APPDATA%\YouGame\`; the first valid marker wins. `yougame-desktop` is the folder the packaged app
uses: it has no `productName` in `desktop/package.json` (`YouGame` is set only in
`electron-builder.yml`, for the installer and program names), so Electron names `userData` after the
package name, and `main.ts` sets `userData` only for staging, dev, the agent-test profile and foreign
copies (`desktop/WINDOWS_HANDOFF.md` agrees). `YouGame` is read as well so a later build that adds a
`productName`, which would move the folder, keeps working with games already shipped. Staging reads
two folders, `%APPDATA%\YouGame Staging\` first, then `%APPDATA%\YouGame Staging (agent build)\`
(its name until 11-15, kept by an install whose one-time rename failed). The hook finds `%APPDATA%` with
`SHGetKnownFolderPath(FOLDERID_RoamingAppData)` (loaded from the system directory), never from the
game's environment, and only reads the file: it never writes or deletes it. Before opening anything
it checks the path is on a drive letter whose `GetDriveTypeW` type is a fixed local drive: a Roaming
folder redirected to a network share (UNC or mapped), a removable, CD or RAM drive, or an unknown
type is no marker, so a slow or gone server never holds up the game (a folder on the way that is
itself a link to a share is not detected: only the marker file itself is opened as a link). It counts only when it
is a regular file (not a link, folder or device) under 1 KiB, `v` is 1, `at` is at most 5 minutes
old and at most 60 s ahead of this computer's clock, and `to` is digits and single dots, at most 32
characters. Keys may come in any order with whitespace between them; `from` is optional (any
string); other keys, with a string (escapes and any length allowed), whole number, `true`, `false`
or `null` value, are skipped, so the app can add fields. Anything else (an escape in `to` or in a
known key, a nested value, a fraction, a known key twice, text after the object) is no marker, and
no marker is exactly the behaviour before it existed. **A leftover marker** (the update finished but
the file is still there, inside its 5 minutes) is ignored once the marker file is at least 20 seconds
old: when the registered program's file version already reaches `to`, compared number by number (`0.13.1415` reaches `0.13.1415` and
`0.13`, not `0.13.1416` or `0.14`), the hook starts YouGame as usual, with every check of the tray
start. A younger marker still answers `YG_START_UPDATING` while the installer finishes post-steps.
That version is read by path through `version.dll`, on a fixed local drive only, with no handle of the hook's own held, so an installer replacing the program at that moment is not blocked;
a program it cannot read does not count as done. While waiting for a YouGame it started, the
version it started is the one compared.

The marker is read once after the running check (whether or not
the link type is registered at that moment, since an installer may rewrite it), and while waiting
for a YouGame the hook started, at each 500 ms poll the channel did not answer (the known folder and
its drive type are looked up once per call). That wait is bounded by a monotonic clock
(`GetTickCount` on Windows, `CLOCK_MONOTONIC` on Mac) as well as by the sleeps it adds up, so slow checks never stretch it past
`open_wait_ms`. Quiet runs report it too: it is a fact, not a prompt. macOS and Linux have
the update-marker branch compiled out (Squirrel.Mac updates differently). Only a YouGame with the app's half writes the marker; an older one still reads as
"didn't open" while it installs. A YouGame whose channel came up before it found the update returns
`YG_START_OPENED` and may quit seconds later: if its channel drops, call `yg_start` again, which then
returns `YG_START_UPDATING`.

Without `tray_from` the hook never starts YouGame on its own; it only shows the small window. Set
`no_open` to keep that behaviour on purpose. In both cases, a player who presses **Open YouGame** in
that window still starts it (Windows). Tests and headless runs set `quiet` (or
`YOUGAME_START_QUIET=1`): then it only looks and reports what it found (`YG_START_INSTALLED`,
`YG_START_MISSING` or `YG_START_UPDATING`; on Windows, with a valid marker, that includes reading the
installed program's version), and never starts a program, opens a link or shows a window on any
system. `example/start_demo.c` is the smallest
program using it (`--quiet`, `--production`, `--wait`, `--no-open`, `--tray-from <version>`); while
YouGame updates it prints `yg_start: updating (to <version>)`.

Link flags for **this start header alone**:

- Windows/MinGW: `-ladvapi32 -lshell32 -luser32 -lgdi32`; MSVC uses the header's `.lib` pragmas.
  `wintrust.dll`, `crypt32.dll`, `version.dll`, `ole32.dll`, `userenv.dll` and
  `SHGetKnownFolderPath` are loaded at run time from the system directory
  (`LOAD_LIBRARY_SEARCH_SYSTEM32`, which also keeps their own imports there), never from the game's
  folder unless the game itself already loaded a copy of that name, so no other flags are needed.
- macOS: `-framework CoreServices -framework CoreFoundation` (plain C, no Objective-C).
- Linux: `-pthread`, plus `-lrt` for glibc older than 2.17 (`clock_gettime`). With strict C
  (`-std=c99`), include the header before libc headers in the implementation file; the header sets
  `_POSIX_C_SOURCE` and `_XOPEN_SOURCE` only there and only in strict mode.

**Running** means YouGame's local channel answers: on Windows the pipe
`\\.\pipe\yougame[-staging]-sdk-v1-<user SID>` exists; on Mac `/tmp/yougame[-staging]-<uid>/sdk-v1.sock`
accepts a connect; Linux tries `$XDG_RUNTIME_DIR/yougame[-staging]/sdk-v1.sock` (absolute only),
`/run/user/<uid>/yougame[-staging]/sdk-v1.sock`, then the Mac-style `/tmp` path. A socket counts only
when it and its 0700 parent folder belong to the current user; the connect is non-blocking, waits at
most 100 ms and sends nothing. A busy listen queue counts as running; a stale socket does not. These
follow `desktop/src/local-channel.ts` (`channelAddress`) and `yougame.h`.

**Installed** means on Windows an open command under
`HKCU\Software\Classes\yougame[-staging]\shell\open\command` (else the merged HKCR view); on Mac a
LaunchServices bundle lookup by the production/staging bundle identifier (no URL handler required);
on Linux a `.desktop` name for `x-scheme-handler/yougame[-staging]` in the
files `xdg-mime` reads (`$XDG_CONFIG_HOME/mimeapps.list`, `$XDG_DATA_HOME/applications/mimeapps.list`
and `mimeinfo.cache`, then `/usr/local/share` and `/usr/share/applications/mimeinfo.cache`), read by
the hook itself in sections that add a handler. Nothing is opened or started to find out.

**The Windows tray start** starts only the signed YouGame program at its install location, in this
order, all on one file. A game running as administrator never starts YouGame (it would run with the
same rights); it shows "YouGame can't open from here" with Play offline. Administrator means a full UAC token ("Run as
administrator"), or any other elevated token unless the desktop's Explorer is the same user and
elevated too. So with UAC turned off (Windows Sandbox, for one) the game starts YouGame as usual,
while a game started as another user (runas), by a service or by a SYSTEM task never does.

1. The program is the first part of the registered open command, used only if it is a local drive
   path ending in `.exe` (no relative, UNC, `\\?\`, `\\.\` or alternate-stream path). Electron
   registers `"C:\Users\<user>\AppData\Local\Programs\yougame-staging\YouGame Staging.exe" "%1"`; the
   arguments after the program are ignored (the start passes only the tray link). An unquoted path
   is cut at its first space.
2. It is opened with read sharing only, so it cannot be written, replaced or deleted until it has
   been started. It must not be a link or junction itself, and its final path
   (`GetFinalPathNameByHandleW`) must be the registered path, so no folder on the way is a junction
   and the drive letter is the volume's own. It must be on a fixed local drive (not a network file,
   even through a drive letter) and sit directly in its install folder:
   `<FOLDERID_UserProgramFiles>\yougame-desktop\YouGame.exe`, or
   `...\yougame-staging\YouGame Staging.exe` for staging (the installer is per-user only).
3. Its version resource must name the YouGame app: ProductName, FileDescription and InternalName all
   equal to the product name (`YouGame` / `YouGame Staging`), CompanyName `YouGame`, and a non-empty
   OriginalFilename (the real app's is empty) must be the file name. YouGame's installer, uninstaller
   and `resources\elevate.exe` are signed with the same certificate and fail this. The texts are read
   from the program itself (`FILE_VER_GET_NEUTRAL`), never from a `.mui` file beside it. If the
   resource cannot be read, it is not started. These names live in one table in the header
   (`yg__start_allow`); staging's were read from a signed staging build (0.13.1408), production's
   come from the packaging config and have not been read from a production binary yet. Right after
   the read, the path must still lead to the held file.
4. Its file version (first three parts, which the app's builds set to the app version) must be at
   least `tray_from`; unreadable counts as too old.
5. Its own Authenticode signature must pass `WinVerifyTrust` on the held file (no UI, no revocation
   check, no network retrieval), and the signing certificate must be Fluo Inc.'s from Microsoft's
   identity verified CA: subject CN and O `Fluo Inc.`, issuer O `Microsoft Corporation`, issuer CN
   starting with `Microsoft ID Verified CS `, each read as its own attribute. The leaf is re-issued
   every few days, so there is no thumbprint or serial pin. Any step failing or unavailable means not
   started.
6. That same program is started suspended with `CreateProcessW` by its full path, with one argument,
   the tray link. Before it runs, the kernel's name for its image must be the held file's NT path and
   that image must be the held file (volume serial number and file index); otherwise it is ended and
   counts as not started ("YouGame didn't open"). It never gets the game's environment
   (so nothing like `NODE_TLS_REJECT_UNAUTHORIZED`, `SSLKEYLOGFILE`, a proxy, `NODE_PATH` or
   `SteamAppId` set for or by the game reaches a long-lived YouGame): it gets the clean one Explorer
   would give this user (`CreateEnvironmentBlock`, from `userenv.dll` in the system directory), minus
   `ELECTRON_*`, `NODE_OPTIONS` and `NODE_EXTRA_CA_CERTS` should the user's own settings carry them
   (`ELECTRON_RUN_AS_NODE` would run the signed app as plain Node). If that environment cannot be
   made, nothing is started (no hand-built fallback; `userenv.dll` ships with every Windows). The
   game's handles are not inherited; it runs in the program's folder, detached from any console, and outside the game's job object when the job
   allows it (so a launcher ending the game's job does not end YouGame).

The small window's message loop leaves the game's own `WM_QUIT` alone: if the player closes the game
while the small window is up, the window goes, the quit is posted again for the game, and the answer
is Play offline.

Left open on Windows: the install folder is per-user, so a program already running as the same user
can change the app in it (Authenticode covers the exe only: a DLL beside it, or `resources\app.asar`,
which is not signed and has no integrity fuse today), or
point the per-user install root elsewhere and copy the signed app there. The version texts are read
by the held file's own final path (`version.dll` has no handle-based call) and checked against the
held file just before and just after, not read from the handle itself. The signer pin is the
certificate's names (CN, O, issuer), not its key, so another company legally named Fluo Inc. with a
Microsoft identity-verified certificate would pass; locality, state and country are not pinned
because the certificate's locality is expected to change at renewal (`desktop/WINDOWS_SIGNING.md`). Revocation is not
checked. The "Get YouGame" page opens in a browser running at the game's own
rights.

**The Mac quiet start** requires `tray_from` to name the first Mac app build that includes the
argv flag; the earlier Windows floor does not imply Mac support. It scans LaunchServices results
for its flavour's bundle identifier, preferring `/Applications` over the current user's
`~/Applications`, and refuses other locations (including mounted disk images and build folders).
Quiet start uses only a copy in `/Applications` or `~/Applications`. A copy run from Downloads or
a disk image answers `YG_START_MISSING` (the game then offers **Get YouGame**); the player fixes it
by moving YouGame to Applications.
Like the desktop's `installation.installed` check, it excludes development/worktree paths,
App Translocation, read-only volumes and bundles whose parent is not writable by this user.
It audits every path component, including symlink targets: symlinks must belong to root or the
current user. It resolves each candidate once with `realpath`; the bundle must be a directory
owned by root or this user and must not be group/world-writable. Metadata, verification and launch
all use that same resolved path. It checks the bundle identity and `APPL` type, reads `CFBundleShortVersionString` (three numbers,
at least `tray_from`), then verifies its code signature with `/usr/bin/codesign --verify
--strict --all-architectures -R <requirement> <bundle>` (no `--deep`: the sealed resources already cover
nested code, and a game waits for this check, about 0.4 s warm on a 2026 Mac). The requirement pins Apple's Developer ID
Application chain, YouGame's signing team (the same anchor the YouGame app checks), and
that flavour's signed identifier. This is local signature verification, with no Gatekeeper
assessment or certificate retrieval. Unreadable/old versions show the update text; an unsigned or
wrongly signed app is never launched. The codesign child has an 8-second deadline, and every Mac
open child has a 5-second deadline, separate from `open_wait_ms`. Non-blocking `waitpid(WNOHANG)`
polls use the monotonic clock and sleep seams; overdue children are killed with `SIGKILL` and
reaped. A timed-out check shows "YouGame didn't open" and never launches the app. After an open
timeout, the hook checks the channel once more: if running, the launch counts as started; otherwise
it shows "YouGame didn't open".

It then uses `posix_spawn` of `/usr/bin/open -g -j -a <verified bundle> --args --yougame-tray`.
`-g` requests a background launch, `-j` hides the app, and `--args` reliably passes the plain argv
flag to Electron, unlike a Mac URL which arrives as an `open-url` event. `-a` selects the bundle
that was checked instead of resolving its identifier again. The packaged, installed, non-agent
app accepts only the exact flag on Mac and creates its existing menu bar icon without a window.
The Dock icon is deliberately kept. A repeat flag launch does not bring the running app forward;
clicking the menu bar Open item or Dock icon opens the window normally.

The hook polls the channel every 500 ms for `open_wait_ms` (capped at 60 s), using the same result
codes as Windows, with a monotonic clock bounding the wait. **The update-marker branch is compiled
out on Mac**: Squirrel.Mac updates differently, so it never returns `YG_START_UPDATING` there.
Full running-image binding is not possible before execution through `open`/LaunchServices. Replacement between check
and launch remains possible for an attacker who can write the bundle. We accept the risk that
another admin user can replace the bundle between codesign and open, the same model as starting
the app by hand. Windows shares that model, with its hook additionally
checking a suspended executable.

**Linux tray start.** Set `tray_from` to the first Linux app version that accepts the tray link.
The Windows version in the example does not establish Linux support. Leave it unset until that
version is known. An older app would open its full window.

The hook will only start an AppImage registered by the desktop app. The app writes its entry at
each start (`desktop/src/linux-desktop.ts`). The hook checks the following before launch.

1. The first default handler for the scheme in the user's `mimeapps.list` must be
   `yougame.desktop` or, for staging, `yougame-staging.desktop`. Added associations and MIME
   caches count for install detection only. The entry must be a regular file in
   `$XDG_DATA_HOME/applications` (normally `~/.local/share/applications`), owned by the user,
   at most 4 KiB, with no group or world write permission.
2. The first group must be `[Desktop Entry]` with `Type=Application`, `Name=YouGame`, the matching
   `MimeType`, and exactly `Exec="<path>" "--ozone-platform=x11" %U` or `Exec="<path>" %U`.
   Duplicate required keys, wrappers, escapes, extra arguments and build or worktree paths fail.
   The entry's `X-YouGame-Version` must meet `tray_from`. It records the last run, so an in-place
   update may still show the earlier version until the next launch.
3. The absolute `.AppImage` path must resolve unchanged to an executable regular file with ELF and
   type 2 AppImage magic and no setuid or setgid bits. The file and its immediate directory must
   belong to this user or root. World write is refused. Group write is allowed only if the group
   matches both the user's primary group ID and user ID. These checks cannot verify the publisher
   of an unsigned AppImage. A user able to replace the file can still swap it before launch.
4. A game with different real and effective user or group IDs cannot start YouGame. Neither can a
   game with a nonblank `SteamAppId`, `SteamGameId`, `SteamClientLaunch` or `SteamOverlayGameId`.
   Steam could otherwise keep counting the game as running until YouGame exits.

The hook uses `posix_spawn` by path with the optional X11 switch and `yougame[-staging]://tray`.
It requests a new session (or process group), redirects standard I/O to `/dev/null`, closes the
other descriptors listed in `/proc/self/fd`, and reaps the child on a detached thread. It waits
for the channel up to `open_wait_ms`, as on Mac.

The child loses the game's loader, Electron, Node preload, YouGame, Steam, AppImage and launch
activation settings. Paths in the game's `APPDIR` are removed individually from search lists
(names ending in `PATH`, `_DIRS` or `_PATH_1_0`, plus `PERLLIB`, `PERL5LIB` and `GIO_EXTRA_MODULES`).
Other variables pointing into the mount are dropped. An empty or missing `PATH` becomes
`/usr/local/bin:/usr/bin:/bin`. The hook sets `APPIMAGELAUNCHER_DISABLE=1`.

A packaged Linux app started this way leaves the game's directory for the home folder and
requests a tray icon. If creating the tray fails, it opens the window. If the desktop provides
no tray host, the icon may be invisible. Launching YouGame again from the applications menu
opens the window. Closing the last window after a tray start quits when no connected or
app-launched game needs YouGame.

On macOS and Linux the hook also starts the system opener for the download page (`/usr/bin/open`, or
`xdg-open` from `/usr/bin` then `/bin`) and, on Linux, the small window (`/usr/bin/zenity`, else
`/usr/bin/kdialog`; with neither there is no window and the result is `YG_START_DECLINED`). Each
by absolute path with `posix_spawn` and an argv array: no shell, no PATH search for the program
itself (`xdg-open` is a shell script and looks up its own tools). The child gets `/dev/null` for its
standard streams, none of the game's other descriptors (Mac: `POSIX_SPAWN_CLOEXEC_DEFAULT`; Linux:
every descriptor `/proc/self/fd` lists is closed in the child), no blocked signals and default
handling for the common ones. Every helper is waited for, except Linux's `xdg-open`, which a
detached thread reaps. A game that ignores `SIGCHLD` or reaps every child itself makes those waits
fail: the answer then reads as Play offline (Linux) or the page as not opened (`YG_START_UNAVAILABLE`).
Mac children receive a filtered environment: every `YOUGAME_*` and `ELECTRON_*` entry and
`NODE_OPTIONS` are dropped; everything else is kept. LaunchServices does not pass the caller's
environment from `open` to the app anyway; both helpers are still filtered. Linux helpers
(zenity, kdialog, xdg-open) keep the game's environment, Steam's `LD_PRELOAD` and `LD_LIBRARY_PATH`
included; only the YouGame app's start filters it (above).

### The box and notices over the game (`yg_box_show`, `yg_notice_show`)

When YouGame isn't running, the plugin draws the box and notices; the game draws neither. That holds
however the game was started (from the app, from a shortcut, from Steam). Windows only for now: on
macOS and Linux `yg_box_show` and `yg_box_poll` return `YG_BOX_UNAVAILABLE` and `yg_notice_show`
returns 0.

```c
int yg_box_show(const yg_box_options *options); /* YG_BOX_SHOWN, or YG_BOX_UNAVAILABLE */
int yg_box_poll(void);   /* YG_BOX_SHOWN while it is up, then the player's answer once, then YG_BOX_NONE */
void yg_box_close(void); /* takes it down with no answer */
int yg_notice_show(void *window, const char *line, const char *second); /* 1 shown, 0 not */
```

`yg_box_options`: `screen` (below); `window`, the game's `HWND`, or `NULL` for this process's
foreground window; `game`, the listing's slug (Play online and Update); `staging`; `name`, the game's
name as the words print it (the start hook's rule); `code` and `link` (Sign in only); `no_game`, 1 when no
game is behind the box (a launcher, or a menu before the game runs), so its Back pill says **Back**.

| `screen` | Words | Main button | `yg_box_poll` answers |
| --- | --- | --- | --- |
| `YG_BOX_PLAY_ONLINE` | "Play <name> online", the small window's body | **Get YouGame** | `YG_BOX_GETTING`: the start hook's background install started (the plugin shows its progress as notices; `yg_start_get_progress` as before). `YG_BOX_RUNNING`: YouGame came up meanwhile, or an installed YouGame (0.13.1407 or newer, checked like `yg_start`'s tray start) was started quietly in the tray. `YG_BOX_OFFERED`: the download page opened (an older installed YouGame, the game run as administrator, or the install could not start) |
| `YG_BOX_UPDATE` | "Update YouGame to play online" | **Update YouGame** | `YG_BOX_OFFERED`: the download page opened |
| `YG_BOX_SIGN_IN` | "Sign in to YouGame", "Go to <link> and enter this code.", the code in large type | **Open in browser** | Opens `link` and stays up (the player still needs the code) until Back or `yg_box_close` |

Every screen has **Back to game · Shift+Tab** (**Back · Shift+Tab** with `no_game`) in its header: `YG_BOX_BACK`. `YG_BOX_NONE` after
`SHOWN`: the game closed it, or its window went away. `YG_BOX_UNAVAILABLE` after `SHOWN`: the page
would not open, or the plugin's window could not be made. `link` must be https on `yougame.co` or
`staging.yougame.co` (at most 120 characters), so no game can put another site's address in
YouGame's look; `code` is 1 to 16 letters, digits, `-` and inner spaces. Bad options: `UNAVAILABLE`,
nothing shown.

The look is the mock's: a #0f0f0f panel 440 px wide (CSS px times the monitor's scale), 16 px from
the client area's top-left, only as tall as its words, 18 px corners; a 58 px header with the 28 px
logo and **YouGame** in Segoe UI Bold 20 px; the heading bold 16 px, body 14 px #aaa; the main
button a #f1f1f1 pill (44 px, dark words); Back a white-at-10% pill (190x44); a 2 px #3ea6ff focus
ring on the focused button at every window size, the main button first. The game behind is dimmed
by half (a click-through black window over its client area, under the box).

Keys: Tab and the arrows move the focus, Enter and Space press, Esc and Shift+Tab go back, Alt+F4
too. The mouse works. A controller works through XInput, read by the plugin and only while the game
is the foreground program: the D-pad or left stick moves, A presses, B goes back. A button held when
the box opened (A on the game's Online) counts only after it is let go. The box takes the keyboard
only from the game itself: when it opens while the game is the foreground program, and again whenever
the player clicks the dimmed game behind it. It never takes the foreground from another program (a
browser the player is in keeps it; the box waits, drawn, until the player comes back to the game), and
it hands the foreground back to the game when it goes. **While `yg_box_poll` says `SHOWN`, the
game ignores its own input**: XInput reads controllers without focus, so the game would see the
same presses.

A notice is a click-through pill over the client area's top-left (16 px in; under the box while one
is up): rgba(20,20,20,0.95), 20 px corners, 40 px tall, at most 480 px wide, 14 px white words on
one line (cut with "…"). `second` stacks a second pill 8 px under the first. It shows about 6 s,
fading over the last 0.4 s; a new notice replaces the one shown. It never takes focus or input. The
words are the game's, UTF-8, at most 200 bytes each.

`yg_box_show` again with the same `screen` over the same window (a new sign-in code, say) updates the
box where it is: new words, the focus kept, nothing hidden, reopened or brought to the front. Another
screen replaces the box. The main button's work (opening a page, starting YouGame, starting the
install) runs on a short worker thread, so the box keeps drawing and answering meanwhile; pressing it
again before that work finishes does nothing (one page, one start), and Back still answers. When the
game closes or replaces the box during that work, the work's answer is dropped and the newer box stays.

**Exclusive full screen.** A game in exclusive full screen minimises when another window takes the
keyboard, the box included, and nothing can draw over its picture anyway. When the game minimises right
after the box took the keyboard, the box stays (hidden with the game); when the player brings the game
back, the box takes the keyboard again. If the game minimises like that a second time, the box goes and
`yg_box_poll` answers `YG_BOX_UNAVAILABLE`. Show the box from windowed or borderless full screen: switch
to borderless before `yg_box_show` (and back after the answer) if the game runs exclusive.

Every call returns at once: it copies the request and nudges the plugin's own window thread (started
on first use, kept for the process's life), which owns the windows. They are owned by the game's
window, so they stay over it and never show in the taskbar or Alt+Tab; the box follows the game's
window when it moves, resizes or changes monitor. Call them from one thread, the game's.

### What has been run, and what has only been compiled

Linux tray start tests cover both flavours, all three ask modes, version gating, channel waits,
Steam and raised rights. The portable tests also exercise the desktop entry parser, AppImage
checks, argument list and environment filtering. A real YouGame AppImage, tray visibility,
GNOME without a tray host and a launch from Steam still need a desktop run.

Mac quiet-start additions (2026-11-14): the seam now separately selects Windows, Mac and Linux.
The Mac matrix adds **7,168 cases**, including both flavours, old/unreadable versions, signatures,
launch failures, `no_open`, quiet runs and channel polling. A present Windows update marker is
never read on Mac. C99 and C++11 each pass **3,677,318 cases, 74,648,154 checks**. Native Mac launch
and focus behaviour have **not been run**: an agent must see a standalone game cold-start the signed,
installed app with only its menu bar icon (Dock icon kept), no window and no focus change, observe
the channel become available and `YG_START_OPENED`, and verify that menu bar/Dock reopening works.
Also check a repeated quiet launch, both flavours, and old/unsigned refusal on a real Mac.

Review fixes (2026-11-14): **57 additional cases, 230 additional checks** cover exact codesign
requirements and argv for both flavours, the open argv and shared path, candidate preference and
refusals, ownership/write-mode rules, environment filtering, and both helper deadlines (clean and
failed exits, pending/interrupted polls, exact boundaries, 32-bit clock wrap, a stalled clock and
slow polls). Timeout results also drive the decision seam to check the didn't-open text and that a
timed-out signature check never launches. C99 and C++11 each pass **3,677,375 cases, 74,648,384
checks**. These tests run no real helper or installed app; filesystem resolution and native launch
behaviour remain compile-checked only in this run.

Open YouGame and the administrator window (2026-11-17): **13 additional cases, 405 additional
checks** cover Open after "didn't open" (the second start comes up within `open_wait_ms`, or never
does and the hook declines), Open after "isn't running" with `no_open`, a YouGame that came up or
quit to install an update while the window was open (young and old markers, version installed or
not), a marker that appears while Open waits, a failed start, the administrator window
(Play offline only, never Open, Windows only) and the needs-update window (no Open). C99 and C++11 each pass
**3,677,393 cases, 74,648,944 checks**.

The mini app retired (2026-11-22): Windows starts or installs the full YouGame app only, so its
cases are gone (the mini app's path rule and decision table, Get YouGame's mini fallbacks, and the
YouGame Online words): **44 fewer cases**. C99, C++11 and gnu89 each pass **14,701,831 cases,
334,895,537 checks**. The window's pixel layout (pills and panel name fit) is checked only by
`tests/yougame_start_render.c` on Windows.

The box and notices over the game: **142 more cases, 7,892 more checks**: the words and the
sign-in link and code rules; the layout at 1x, 1.5x and 2x in 1280, 1904, 3840, 640 and 300 px wide
client areas for all three screens (panel width, header, Back pill, word order, height, the focus
ring inside the panel around both buttons, hit tests); the type table (bold heading and brand); the
focus order, keys (Esc and Shift+Tab are Back, a held key's repeat never presses) and controller (the
opening press ignored until let go, only in front, B before A, the stick as D-pad); every answer
through `yg_box_show`/`yg_box_poll` on both sites, a replaced or closed box dropping its late press,
the window thread failing, and macOS/Linux answering `UNAVAILABLE`; the window thread's plan for a
changed request (the same screen over the same window updated in place, never reopened); taking the
keyboard only from this process and giving up after the second exclusive-full-screen minimise (the
tick counter's wrap included); re-entry while the main button's page opens (a new box shown, a second
press, Back, a close: one page, one answer, the newer box kept); two callers starting the install at
once (one worker); notice copying (UTF-8 kept whole at the 200-byte cut), timing and fade, and
layout; the install's progress lines. C99, C++11 and gnu89 each pass **14,701,973 cases,
334,903,429 checks**. The pixels (a real bold heading with
heavier strokes than the body, the ring at 1280x720 and 1904x993, the notice's alpha) are checked
only by `tests/yougame_start_render.c`, which builds with MinGW but has **not been run on Windows**;
the windows, foreground hand-back, dim, XInput and fade have not been seen on Windows yet.

Historical checks on this Mac (2026-11-13, the update marker 2026-11-14):

- `tests/yougame_start_test.c`, which drives the decision table through a test seam (fake system
  calls, nothing real touched): every combination of running, installed, quiet (option and
  environment), staging, Windows or Linux path, `no_open`, seven `tray_from` cases (unset,
  malformed, older patch, older minor, equal, newer patch, newer major), program found, version
  readable, signature, start working, a wait, coming up in time, and both answers; plus version
  parsing, the texts, the 60-second wait cap and bad slugs. Since the security review it also runs
  the Windows start's text checks themselves: the open command parser (Electron's exact command,
  extra arguments, unquoted, UNC, `\\?\`, relative, alternate-stream, wildcard and length cases),
  the final-path match (junction, redefined drive letter, network), the install-folder match, the
  identity table against the real app and everything else the certificate signs (uninstaller,
  installer, `elevate.exe`, renamed uninstaller, the other flavour's app), and the signer pin; and
  the decision table gains "the program is the YouGame app". Since 2026-11-14 also the update
  marker: its parser (valid bodies in any key order, with whitespace, a byte order mark, extra keys
  and no `from`; stale, future and the exact 5-minute and 60-second bounds; wrong or missing `v`,
  `to` or `at`; `to` with odd characters or over 32; escapes, nesting, fractions, repeated keys,
  trailing text, garbage; skipped fields with escapes or long values; 1023 bytes taken, 1024
  refused; also under AddressSanitizer and UBSan), its paths (both production folders, in order,
  and staging's one), the `update_to` copy and its truncation, and the decision table gains a marker
  at the first look and one that appears while the hook waits. The follow-up adds, each with its own
  boundary tests: the fixed-local-drive rule (drive-letter, UNC, `\\?\`, `\\.\` and relative paths
  against all seven drive types), the file checks (size 1023 taken, 1024 and any high half refused,
  folder, device and reparse attributes, not on disk), the clock (FILETIME at the epoch is 0 ms, one
  tick before is refused, the low half's borrow, the contract's example exactly), the leftover rule
  (`to` against the installed version: equal, shorter, longer, leading zeros, over 9 digits), the
  `update_to_magic` compatibility (optional, with the buffer cleared on other results), the 20 s
  installer post-step grace period (including its boundary and polling),
  and the clock-bounded wait (1 s marker reads end a 5 s wait after 4 polls, across the 32-bit
  clock's wrap; a 60 s read ends it at the next poll); the decision table gains "the marker's version
  is already installed". **3,670,150 cases, 74,570,784 checks**, passing as C99, as C++11 and as
  gnu89 with `-Wpedantic -Wdeclaration-after-statement`.
- The Mac demo, **only with `--quiet`**: staging printed `running`, `--production` printed
  `installed`. No small window, download page or app start was tried on the Mac.

Only compiled, never run: the Windows code (64-bit and 32-bit MinGW C99, 64-bit MinGW C++11, all
warning-free with `-Wall -Wextra -Wpedantic`, and a 64-bit MinGW gnu89 syntax check), so the pipe check, registry read, final-path, remote
and folder checks, version and name read, signature and issuer check, suspended start with its image
check, small window, and the update marker's read (known folder, drive type, file checks, clock,
the installed version for a leftover) are untested
on Windows. Linux was **not compiled or
run**: this Mac has no Linux headers. Its code was only type-checked against the Mac's own POSIX
headers (`clang -std=c99` and `-std=gnu89 -fsyntax-only -U__APPLE__ -D__linux__`, no warnings),
which is not a glibc build.

From the repository root:

```sh
mkdir -p .start-hook-build
clang -std=c99 -Wall -Wextra -Wpedantic tests/yougame_start_test.c -o .start-hook-build/yougame_start_test
.start-hook-build/yougame_start_test
clang++ -x c++ -std=c++11 -Wall -Wextra -Wpedantic tests/yougame_start_test.c -o .start-hook-build/yougame_start_test_cpp
.start-hook-build/yougame_start_test_cpp
clang -std=c99 -Wall -Wextra -Wpedantic example/start_demo.c -I. -framework CoreServices -framework CoreFoundation -o .start-hook-build/start_demo
# Optional real-system probes (do not run in seam-only/offline checks):
# .start-hook-build/start_demo --quiet
# .start-hook-build/start_demo --quiet --production
/opt/homebrew/bin/x86_64-w64-mingw32-gcc -std=c99 -Wall -Wextra -Wpedantic example/start_demo.c -I. -ladvapi32 -lshell32 -luser32 -lgdi32 -o .start-hook-build/start_demo.exe
/opt/homebrew/bin/i686-w64-mingw32-gcc -std=c99 -Wall -Wextra -Wpedantic example/start_demo.c -I. -ladvapi32 -lshell32 -luser32 -lgdi32 -o .start-hook-build/start_demo32.exe
/opt/homebrew/bin/x86_64-w64-mingw32-g++ -x c++ -std=c++11 -Wall -Wextra -Wpedantic example/start_demo.c -I. -ladvapi32 -lshell32 -luser32 -lgdi32 -o .start-hook-build/start_demo_cpp.exe
/opt/homebrew/bin/x86_64-w64-mingw32-gcc -std=gnu89 -Wall -Wextra -Wpedantic -fsyntax-only example/start_demo.c -I.
# The window and the box drawn offscreen at every scale (run the .exe on Windows: yougame_start_render.exe <folder>)
/opt/homebrew/bin/x86_64-w64-mingw32-gcc -std=c99 -Wall -Wextra -Wpedantic tests/yougame_start_render.c -I. -ladvapi32 -lshell32 -luser32 -lgdi32 -o .start-hook-build/yougame_start_render.exe
```

## Add it in three steps

1. Copy `yougame.h` into your game.
2. In exactly one `.c` or `.cpp` file:
   ```c
   #define YOUGAME_IMPLEMENTATION
   #include "yougame.h"
   ```
   Other files include `yougame.h` without the define. Link `-pthread` on Mac and Linux. On Windows,
   MinGW needs `-ladvapi32 -lshell32 -lole32`; MSVC finds them on its own.
3. Start it once, then call `yg_update()` once a frame:
   ```c
   yg_config config = {0};
   config.game_slug = "my-game";   /* the part after /g/ in your game's YouGame address */
   config.game_version = "1.0.0";
   yg_init(&config);
   /* every frame: */
   yg_update();
   /* at exit: */
   yg_shutdown();
   ```

`example/main.c` is a whole program (about 90 lines).
`example/watch_probe.c` is the agent test game behind staging's Watch Probe listing: casual 1v1
(P), a live `YGRS`/`YGRC` stream from the recording seat, and watching a friend's match with
`ygnet_watch` (W), over the app's stdio bridge or, started on its own, the app's local channel.
T opens the game's cups (1-5 pick one; J join, L leave, Y play its live match, B back; the open cup
reads again every 5 s). V in a match reports "I won" (the room's `finish`, as `completeMatch`); offline
fake-app test: `node --test tests/watch_probe.test.mjs`.

`example/teams_probe.c` is the keyboard-only Teams start-short QA probe (S search, C cancel, Q/Esc quit; `--after 20`, `--log <file>`): build with `x86_64-w64-mingw32-gcc -std=c99 -O2 -Wall -Wextra -mwindows example/teams_probe.c -o example/build/teams_probe.exe -lgdi32 -ladvapi32 -lshell32 -lole32` after creating that ignored build directory; offline fake-app test: `node --test --test-concurrency=2 tests/teams_probe.test.mjs`. It plays Friends lobby v2: its home declares one `doubles` mode (2 to 4 players, `queueTeams` 2, `startAfter` from `--after`) under `friends-lobby-2`, the host's start with a queue searches it, and the matched room's `welcome.room.seats` gives the teams and open seats (https://yougame.co/sdk.md "Searching from a v2 lobby"). It needs an admitted staging build with `net: "yougame"` and an app that passes `friends_mode` on `mpTicket`, and no key rewriting its probe compatibility; it never reports results.

## Rules worth knowing

- Call everything from one thread (your game thread).
- Every callback runs inside `yg_update()`, never inside the call that started it. No call waits on
  the app; reading and writing happen on one background thread.
- Every call answers exactly once, unless you call `yg_shutdown()` first.
- A result's strings are valid only during the callback: copy what you keep.
- When the YouGame app starts the game, **stdout belongs to YouGame**. Print your own logs to stderr,
  and end every line you print with `\n`. The header writes to the stdout file itself and never
  flushes your `printf` buffer (a flush could wait on the app), so a half line left there breaks
  the channel.
- `yg_shutdown()` returns within about 2 seconds even when the app has stopped reading; lines not
  yet written to the app are dropped unsent.
- Calls made before YouGame says hello wait for it, then go out.

## The player

After `config.on_ready`, `yg_player_status()` says what YouGame told the game about the player:

| Status              | Meaning                                                                                   |
| ------------------- | ----------------------------------------------------------------------------------------- |
| `YG_PLAYER_KNOWN`   | `yg_player_name()` is filled in, and `yg_player_id()` when YouGame gives one              |
| `YG_PLAYER_NONE`    | no player: show "Player"                                                                  |
| `YG_PLAYER_PENDING` | not yet: someone is signed in and YouGame is still finding out who. Show "Player" for now |
| `YG_PLAYER_UNKNOWN` | hello has not been answered, no YouGame answers, or the app closed the connection         |

`PENDING` happens to a game started on its own, right after the YouGame app starts: the app answers
hello before it knows the player. The header then waits for the player by itself (the app's push, or
asking hello again about 2 and 6 seconds later), and `config.on_player` fires once when they arrive,
with the getters filled in. The game never asks again. If no player comes, the status becomes
`YG_PLAYER_NONE`.

## Calls

`yg_call("playerSeat", "{\"profile\":\"…\",\"session\":\"<hex public key>\"}", 0, cb, NULL)` gives `{player, notAfter, delegation, voucher?}` for omc seat 0, valid for 12 hours; hello advertises `playerSeat: 1`.
A wrong clock costs nothing: the site answers with its time and the request is signed once more with it.

Who gets no voucher through the app, on purpose: test builds, offline play, and programs YouGame doesn't recognise. They
sign with a guest key. A voucher says "this account played", and anyone can propose a test build: one that signed with the
player's own key could put results on their name that they never played. Their matches play the same; the results just
aren't tied to an account.

`yg_call("matchReceipt", "{\"receipt\":\"<hex>\"}", 0, cb, NULL)` adds a match's signed result (omc's `omc_session_receipt`) to
the public results log: `{added}`, false when it was there already. Both players' games may send
it; hello advertises `matchReceipt: 1`. No account goes with it. YouGame tries again by itself for about a minute if the site
can't be reached, longer than the call waits, so ignore a timeout. Offline play sends nothing.

Each call takes a callback `void cb(void *user, const yg_result *r)` and a `user` pointer, and
returns the call's id. `r->ok` says whether it worked; on failure, `r->code` and `r->error` say why.

| Call          | Example                                                      | What comes back                                                                                                                                                                |
| ------------- | ------------------------------------------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| hello         | automatic in `yg_init`                                       | `config.on_ready` fires; `yg_game_id()` and the player (see "The player") are filled in                                                                                        |
| Request name  | `yg_request_name(cb, NULL);`                                 | `r->player.name`, or "Player" while the player keeps their name                                                                                                                |
| Set name      | `yg_set_name("Ada", cb, NULL);`                              | spaces collapsed, 24 characters at most; empty fails without asking                                                                                                            |
| Submit score  | `yg_submit_score(1200, cb, NULL);`                           | `r->score.rank`, `.total`, `.best`, `.previous_best` (-1 for a first score), `.is_personal_best`                                                                               |
| Leaderboard   | `yg_leaderboard(YG_PERIOD_WEEK, 10, 0, cb, NULL);`           | `r->board.entries[0..count)` (100 rows at most), `r->board.me` when `has_me`                                                                                                   |
| Save          | `yg_save_write("{\"level\":3}", cb, NULL);`                  | any JSON but `null`, 64 KiB at most; `r->save.cloud` is 0 when signed out                                                                                                      |
| Load          | `yg_save_load(cb, NULL);`                                    | `r->save.has_data`, `r->save.data_json`                                                                                                                                        |
| Clear save    | `yg_save_clear(cb, NULL);`                                   |                                                                                                                                                                                |
| Feedback      | `yg_open_feedback(YG_FEEDBACK_BUG, "draft text", cb, NULL);` | `r->feedback.opened`, `.reason`, `.player_message` (show it when not empty). Not opened with no reason given (`YG_REASON_UNKNOWN`): the app answers at most one sheet a minute |
| Menu          | `yg_open_menu(cb, NULL);`                                    | `r->menu_opened`; when 0, show your own menu                                                                                                                                   |
| Match state   | `yg_match_state(1, cb, NULL);`                              | best-effort hint; ignore every refusal, or pass a NULL callback                                                                                                             |
| Game state    | `yg_set_game_state(YG_GAME_PAUSED);`                         | no callback: returns 1 sent, 0 kept or unchanged, -1 not a state. See "The YouGame button and the game's state"                                                              |
| Disc          | `yg_report_disc("C:\\Games\\melee.iso");`                   | optional, no callback: returns 1 sent, 0 kept or unchanged, -1 not a path. See "A game that runs from the player's disc"                                                    |
| Overlay area  | `n = yg_overlay_safe_area(rects, YG_OVERLAY_RECTS_MAX, &scale);` | non-blocking getter: how many rectangles YouGame's overlay draws over the game now (0: none). See "Keep your HUD out from under YouGame's button"                 |
| Button corner | `yg_overlay_corner(YG_CORNER_TOP_RIGHT);`                    | optional, no callback: returns 1 sent, 0 kept or unchanged, -1 not a corner. See "Keep your HUD out from under YouGame's button"                                 |
| Anything else | `yg_call("saveFileList", NULL, 0, cb, NULL);`                | `r->result_json`                                                                                                                                                               |

Call `yg_match_state` with true when a match starts and every few minutes (true lasts 10 minutes
unless renewed), false when it ends; a rematch on the same ticket is out of a match until true again.
Renewals hold at most 2 hours in a row; false or a new find-match starts the count again. Ignore refusals.

Read any field of `r->result_json` (or `yg_hello_json()`) with
`yg_json_string(json, "save.build", buf, sizeof buf)`, `yg_json_number`, `yg_json_bool` and
`yg_json_count`. Paths are dotted; a number picks an array item (`"entries.0.name"`). A string
holding `\u0000` comes back with a NUL byte inside it: `yg_json_string` returns the full length,
so use that rather than `strlen` when it matters.

Show a feedback button only while `yg_should_show_feedback_button()` is true.

On Windows, the asks that open a YouGame sheet over the game (`openFeedback`, `openMenu`, `mpInvite`,
`mpFriend`, `friendAction`, `signIn`, `charge`) also let YouGame take the foreground as they are sent
(`AllowSetForegroundWindow`), so the sheet comes to the front after the player's key or pad press. The game
needs no grant of its own, and no extra library: user32 is looked up, not linked.

Failure codes: `notAvailable` (no YouGame answered), `notYet` (the open app does not do that call
yet for a game it did not start: carry on without it), `noAnswer` (nothing answered in 15 seconds,
or the channel closed: try again later), `tooLong` (over the 68 KB a game started on its own may
send, room for a full 64 KB save), `busy` (64 MB of lines already wait to go out because the app is not reading them, or the app
says too many asks at once: try again later). A call that runs out of time before its line went out
is never sent afterwards. Any other code is the app's own and comes through as it sent it, for
example `accountChanged` (another account signed in: the app ends the connection, and the next call
connects again and hears the new player). When the app sets `r->retry_after_seconds`, wait at least
that many seconds before asking again. For `notHere` while the app checks your copy, the delay can
grow to 30 seconds, even if you reconnect.

### Play with a friend (a game started on its own, staging app only)

From reading the app's code; not run against the real app yet. Both calls go through `yg_call`, and the
app's pushes arrive at `config.on_push(user, type, json)`. Only where `mpTicket` answers (the staging app,
Windows, signed in, a recognised copy of the listing's latest version); elsewhere `notYet`. The player
picks the friend in YouGame's own overlay over the game; nothing opens a browser or the app's window.

| Send                                                    | What comes back                                                                                                                                                                                                   |
| ------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `mpFriendRoom {mode?, players?}`                        | This player's friends room for the game (the lobby they own or joined, else a new one) and its ticket: `mpTicket`'s answer plus `room`. `players` 1 to 16 (default 2)                                          |
| `mpFriendRoom {fresh: true, mode?, players?}`           | The same, but always a new room (to replace a lobby whose ticket was refused)                                                                                                                                       |
| `mpFriendRoom {room, mode?, players?}`                  | The ticket for that room, only when YouGame's site proves this player hosts it, sits in it or holds an unexpired invite to it; else the site's reason (`not_invited`, `closed`, `held`, or `busy` with a wait). `players` defaults to the room's size |
| `mpInvite {}`                                           | `{opened: true, where: "overlay"}`: the overlay shows the friend picker. `noFriendRoom` before any `mpFriendRoom`; `inviteNotShown` when the overlay couldn't show it; `busy` (one a minute, `retry_after_seconds`) |

| Push             | When                                                                                                                                                       |
| ---------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `friendRoom`     | `{room, players, mode?}`: the player took a friend's invite in the overlay and the site confirmed it. Send `mpFriendRoom {room}` to get that room's ticket |
| `join`           | `{room, players, teamsLobby?, inviteMode?, invite?}`: the same room, as the YouGame app's own join push (a Doubles invite carries `teamsLobby: 1`). Comes right after `friendRoom`; a game acts on one of the two. `invite` is the id of the invite the player just accepted: a join with an id the game hasn't seen is a fresh acceptance, even into a room the player left, so let it in when the player is in no room; a bare or repeated join for a room they left can be dropped |
| `inviteNotShown` | The overlay took an `mpInvite` but never showed the picker. Nothing else happened                                                                          |

Never check a private code against `social?part=rooms`. It omits invite-only and password rooms.
Use `mpFriendRoom {room}` for the verified invite or pass `room` straight to `mpTicket` with the host's lobby settings.
A DM code can go to `mpTicket` too, but invite-only rooms still require a verified YouGame invite.
Clear “Joining” on seat confirmation or show the refusal. See [Joining a friend's private room](https://yougame.co/sdk.md#joining-a-friends-private-room).

### Friends lobby v2: declare seats, teams and modes

Not run against the real app yet. A held Friends lobby (`mpFriend {hold: true, players, compatibility}`) on
`friends-lobby-1` is four seats with YouGame's fixed rules. Put `friends-lobby-2` in `compatibility` instead (never
both) and the game declares its own lobby; rooms and the site honour it and add no limit of their own.

```json
{ "type": "mpFriend", "hold": true, "players": 6, "compatibility": "mygame:friends-lobby-2",
  "friends": { "teams": 3, "fighters": 4, "modes": [
    { "id": "ffa", "min": 2, "max": 6, "teams": true },
    { "id": "squad", "squad": true, "min": 2, "max": 6, "teams": true } ] } }
```

- `players` is the room's seat count, 2 to 10 (rooms' room size).
- `friends.teams`: how many teams a pick may name, 0 (none) or 2 up to `players`. `fighters`: a Squad Strike lineup's
  most fighters, 1 to 26 (default 4).
- `friends.modes`: 1 to 16 modes, each with a unique `id` (`[a-z0-9-]`, up to 32), the seated players it starts with
  (`min` 2 up to `max`, `max` up to `players`), whether teams may be on in it, and `squad: true` when Squad Strike may
  be on in it. The first mode is the room's mode when it opens.
- A malformed declaration is refused at the ticket with `bad_friends_lobby`. The two versions never share a room or
  a pool.

In the `yg.mu.lobby` frames, v2 adds:

| Frame           | v2 addition                                                                                                     |
| --------------- | --------------------------------------------------------------------------------------------------------------- |
| `rules`         | optional `mode`: a declared mode's id (else the current one). `mode_unknown` when not declared; `mode_rules` when the rules turn on squad or teams the mode doesn't allow |
| `seat`, `pick`  | seats 0 to `players` − 1; teams 0 to `friends.teams` − 1                                                         |
| `lineup`        | optional `team` for that lineup when teams are on; up to `fighters` fighters                                    |
| `state`         | `friends` (the declaration) and `mode` (the current mode's id)                                                  |
| `start`         | refused with `mode_seats` when the seated players fall outside the mode's `min`..`max`; Squad Strike takes human seats only (`squad_humans`) and, with teams on, at least two teams (`teams_required`) |
| setup (`begin`) | `mode`; each Squad Strike seat keeps its lineup's team                                                           |

Whether a lineup is legal for the mode (team sizes, fighters per side) is the game's call; rooms checks only that it is
well formed: the seat and team exist, at most `fighters` fighters, no character twice.

## Platforms and how the game was started

Checked on 2026-11-13 by reading the YouGame app's code (`desktop/src/local-channel.ts`), not by
running it.

- **Started by the YouGame app.** On Windows the game always gets its lines over stdin and stdout.
  On Mac and Linux it gets them only when the build ships `yougame-native.json` beside its entry;
  without that file the app starts the game over an older bridge this header does not speak, and
  every call answers `notAvailable` (it never opens a browser then).
- **Started on its own.** Only an app built from the latest code answers (the staging app today);
  an older released app does not look for games it didn't start. It answers while it runs and the
  player is signed in. It listens on Windows (a named pipe only the same Windows user can open) and
  on Mac and Linux (a socket only the same user can open). On Windows, where the app's helper checks
  each connection, it answers hello with the player, feedback, `requestName`, `mpCode` and `mpRank`;
  `mpTicket` only in the staging app. On Mac and Linux it answers hello (no player) and feedback.

Not checked yet: this header against the real app on Windows, Mac or Linux (on a Mac it was run
against a test listener only), and how the app checks who connects on Mac and Linux.

| Started                         | What works                                                                                                                                                                  |
| ------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| By the YouGame app              | Every call over stdin and stdout (Windows; Mac and Linux with `yougame-native.json`). Over the bridge: `notAvailable`                                                       |
| By the player, YouGame app open | Signed in: hello and feedback; on Windows also the player, `requestName`, `mpCode`, `mpRank`. Other calls answer `notYet`. With an older app: as if no app were open        |
| By the player, no YouGame app   | Calls answer `notAvailable`. Feedback opens `yougame.co/g/<slug>?feedback=bug` in the browser (the page opens today; the form opening by itself arrives with a site update) |
| No slug set                     | Started by the app: every call. Started alone: nothing looks for YouGame and feedback opens nothing                                                                         |

A copy started on its own looks for the app when it starts and again with the next call, at most
once every 5 seconds, so opening YouGame later still works. When a look finds no app (the game
started first, then the player installed or opened YouGame) or the app ends the connection (an
update restarting it, the player quitting and opening it again), `yg_update` also looks again by
itself every 5 seconds for 5 minutes, then every 30 seconds for as long as the game runs, so the
game connects with no call of its own, even when the player opens or signs in to YouGame much later. The browser
opener is `/usr/bin/open` on a Mac and `xdg-open` from `/usr/bin` or `/bin` on Linux, never one
found on `PATH`.

## Tests

From the repository root, on a Mac or Linux:

```sh
clang -std=c99 -Wall -Wextra -Wpedantic -pthread tests/yougame_test.c -o yougame_test
./yougame_test <an empty folder>
```

The tests cover an app that floods stdin, one that stops reading stdout (answers and `embed quit`
still arrive, an expired call is never sent, `busy`, and `yg_shutdown` returns), and the local
channel over a unix socket: answers and pushes that arrive seconds late, and a player who arrives
after hello (by push, by asking hello again, or not at all). The Windows code (stdio and the named pipe) has only been compiled
with MinGW, not run. On Windows a write the app is not reading also holds up reading its answers
until it finishes or `yg_shutdown` cancels it after about 2 seconds.

## Online play when started on its own

Copy `yougame_net.h` beside `yougame.h`. The app must offer `netBroker` in hello: currently this
requires its hardened Windows local channel, a recognised current published build, the standalone
ticket switch, and the same listing/manifest network setting and existing online grant as an
app-started build. A Node fallback channel has no broker. `internet` still brokers only YouGame hosts.
Use the same thread for `yg_update()` and all `ygnet_*` calls. This wiring also works over stdio:

```c
#define YOUGAME_IMPLEMENTATION
#include "yougame.h"
#define YGNET_IMPLEMENTATION
#include "yougame_net.h"
static ygnet *online;
static int write_net(void *u, const char *s, size_t n) { (void)u; return yg_write_line(s, n); }
static long long next_net(void *u) { (void)u; return yg_next_id(); }
static void ready_net(void *u) { const char *s = yg_hello_json(); (void)u; ygnet_hello_result(online, s, strlen(s)); }
static void line_net(void *u, const char *s, size_t n) {
  char *p = (char *)malloc(n + 1); (void)u; if (!p) return;
  memcpy(p, s, n); p[n] = 0; ygnet_dispatch(online, p, n); free(p);
}
static void ticket_net(void *u, const yg_result *r) { (void)u; if (r->ok) ygnet_open(online, r->result_json, NULL); }
static void start_online(void) {
  ygnet_config n; yg_config g; memset(&n, 0, sizeof n); memset(&g, 0, sizeof g);
  n.write = write_net; n.next_id = next_net; online = ygnet_create(&n); if (!online) return;
  g.game_slug = "your-published-slug"; g.on_ready = ready_net; g.on_player = ready_net; g.on_line = line_net; yg_init(&g);
}
```

After `on_ready`, if `ygnet_status(online) == 1`, ask
`yg_call("mpTicket", "{\"players\":2}", 0, ticket_net, NULL)`. If it is `YGNET_ENOBROKER`, still ask
`mpTicket` when the player picks online: no connection can open, but its refusal text says why (for
example that this copy is out of date and must update to play online). Show that text as given
instead of your own "online unavailable". Set the net config's `on_open`,
`on_message`, `on_error`, and `on_close` to your game's handlers; send with `ygnet_send` once open.
Do not call `ygnet_hello`: `yougame.h` owns hello. Its consumed result goes through `ready_net`;
net answers and `yg ` pushes go through `line_net`, copied because dispatch may unescape in place.
At exit call `yg_shutdown(); ygnet_eof(online); ygnet_destroy(online);`. If the app disconnects,
call `ygnet_eof` when `yg_connected()` becomes false; create a new net client for a new connection.
The game opens no internet socket. YouGame tests this client against a fake app over a real local
socket; real Windows online play is not checked by those tests.

### When a room says this build is off (`yg_update_check`)

A YouGame room that closes with code 4403 and reason `build_offline` means this build was switched
off, usually because a newer required build rolled out. Tell the player an update is on its way (not
"lost the connection") and call `yg_update_check()`: in a game the app started, the app looks for the
newer build now and installs it in the background. The player's next Online offers the one-click
update, and the next launch opens the new build. A game that never calls it is still covered: its
next Online gets `update_required` and the app runs the same check. It acts only on main-build
installs the app keeps (a test build updates when its branch does), and the app spaces checks out by
itself, so calling it on every 4403 is fine. It returns 1 sent (not a promise that an update
exists), 0 when the game was started on its own (nothing to ask), -1 before `yg_init`. Wire: the
plain stdout line `yougame: update check` (desktop `native.ts` `UPDATE_CHECK_LINE`).

### The YouGame button and the game's state

Call `yg_set_game_state(YG_GAME_PLAYING)` when play starts, `YG_GAME_PAUSED` on the game's own pause
and `YG_GAME_MENU` on a main menu or any other menu outside play, at each change (not every frame).
The app's overlay uses it to keep YouGame's button out of the way in play and show it on pause and
in menus, when the player would set up controllers or friends anyway. Until an app that follows it
is out, and for a game that never calls it, the button keeps its usual behaviour (shown at start,
then fading). Messages and lobby notices still bring the button back briefly, the player's own
Fully hide wins, and Shift+Tab always opens YouGame's menu. The header sends only changes, keeps a
state said before YouGame answers and sends it after hello, and sends the latest state again on
every new connection. The state lasts until `yg_shutdown`: after a new `yg_init`, call it again.
It is fire-and-forget: an older app's refusal is ignored. Wire: `gameState {state}`
(local-channel-contract section 9).

### Keep your HUD out from under YouGame's button

When the player starts the game on its own, the YouGame app draws its overlay over the game's
window: a round YouGame button in the top-left corner (with its unread badge, a test build's ring
and, briefly, pop-ups beside it). **Keep your own top-left HUD text outside this rect.** Ask where it
is with a non-blocking getter that reads what the app last pushed:

```c
yg_rect r[YG_OVERLAY_RECTS_MAX];
double scale;
int n = yg_overlay_safe_area(r, YG_OVERLAY_RECTS_MAX, &scale);
for (int i = 0; i < n; i++) {
  /* r[i].x, .y, .width, .height: physical pixels in the game window's client area, from its
   * top-left. Divide by scale for logical units (1.5 at 150% on Windows, 2 on a Retina Mac). */
}
```

- It returns how many rectangles there are, at most `YG_OVERLAY_RECTS_MAX` (4), and copies up to
  `max` of them. 0 means nothing is drawn over the game: no app, an app that does not push it yet,
  the game not in front, or the button faded out or hidden. Pass `NULL, 0` to only count, and
  `NULL` for `scale` to skip it (it reads 1 when unknown).
- The rectangles already include the few pixels drawn just past the button (the badge's outline).
  Each is clipped to the client area.
- The app pushes on every change (the button showing, fading, being dragged, the window moving to
  another display, the page zoom), at most about ten times a second, so calling the getter when you
  lay out your HUD, or every frame, costs nothing. The same push reaches `config.on_push` as type
  `overlaySafeArea` (`{"rects":[{"x","y","width","height"}],"scale"}`), for a game that would rather
  re-lay out only then. A new connection starts at none until the app pushes again.
- The player can drag the button anywhere, so treat the rectangles as moving, not as a fixed
  top-left box.

A game whose HUD really needs the top-left can ask for another corner instead:
`yg_overlay_corner(YG_CORNER_TOP_RIGHT)` (or `_BOTTOM_LEFT`, `_BOTTOM_RIGHT`, `_TOP_LEFT`). The
button goes there while the player never moved it: a player's own drag always wins. Like
`yg_set_game_state` it is fire-and-forget, sends only changes, keeps a corner said before YouGame
answers and sends it again on every new connection; it lasts until `yg_shutdown`. An app that does
not follow it keeps the top-left, so read `yg_overlay_safe_area` either way. Wire:
`overlayCorner {corner: "tl"|"tr"|"bl"|"br"}` (answered `{}`), and the app's push
`overlaySafeArea {rects, scale}`.

For a game the YouGame app starts itself (not on its own), the getter reads 0 for now: that path
does not push its area yet. A browser game uses the web SDK's
`YouGame.ui` reserved areas instead (`https://yougame.co/sdk.md`, "Reserved screen areas").

### A game that runs from the player's disc

A game that reads the player's own disc image (an emulator, or a port such as Melee Unlocked that
loads the player's ISO) calls `yg_report_disc(path)` once it has loaded the image, with the file's
absolute UTF-8 path. YouGame keeps the path and, when the player next opens the game's page in the
full YouGame app (also after the mini app hands over to it), checks that file against the listing's
dumps and links it, so the page does not ask the player to link their copy again. Nothing shows in
the game. It is optional and fire-and-forget: sent only to an app found on the local channel (a game
the app starts already runs the disc it was given), kept until hello is answered, sent again on each
new connection, and dropped at `yg_shutdown`. A relative path, a network path (`\\server\...`),
control characters or more than 1024 bytes return -1. Wire: `disc {path}`, hardened connections
only; YouGame stores the path, never opens it on the channel, and never logs it.

### Controllers from the app (`yg_pads_latest`)

When the app starts the game, stdin belongs to this header, so a game that wants the player's
controllers asks for them and reads them here:

```c
config.caps = "pads controls"; /* "controls": through the player's controller settings */
yg_init(&config);
/* any thread, as often as you like (an emulator's input poll is fine) */
yg_pad pad;
uint64_t seq;
if (yg_pads_latest(0, &pad, &seq)) { /* P1: pad.buttons & YG_PAD_A, pad.lx, pad.lt, ... */ }
```

The app sends a `yg-pads` line only when something changes; the latest one holds. Seats (0-3) never
re-pack when a pad leaves, and the app may move a pad to another seat when the player asks.
`sampled_ms` is when the app's controller helper read the change (the OS monotonic clock), so the
game can time how long it took to arrive. `yg_controls_latest` copies the latest `yg-controls`
settings object, for a build that reads devices itself. `config.on_line` still hears both lines.

`example/pads_probe.c` prints each change (seat, buttons, sticks, triggers, settings) to stderr and
`pads_probe.log`; start it from the app to see what a game receives.
The app reads only the first caps line of a run: put every cap the game uses in `config.caps`. A copy
started on its own gets no pads. Tested against a fake app only.

### Controller hints over a self-started game

From the game's existing input callbacks, call `yg_set_input_kind("ps", NULL, NULL)` when the last
input changes (`keys`, `ps`, `pad`, `gc`). On a PS/Home press, or the GameCube menu chord, call
`yg_menu_button(kind, callback, user)` once. `result.menu_opened` says the app took the menu;
otherwise keep the game's own menu. Use the same GameCube chord the native overlay hint names
(Up + Start). Do not add an input reader for this: report only input the game already receives.
The messages use the existing local channel. Older apps may answer `notYet`; no signal keeps the
keyboard hint. The outside overlay currently requires a recognised, hardened Windows session.
