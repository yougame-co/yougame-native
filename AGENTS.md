# Adding the YouGame plugin to a native game (for coding agents)

`yougame.h` is one C99 header (also valid C++) for any game in C or C++, any engine or none. It
talks only to the YouGame desktop app on the same machine (stdin/stdout when the app started the
game, or the app's local channel when the player started it) and, for feedback in a game the player
started on their own with no app answering, opens the player's browser on the game's page. It never
contacts a server itself. Read `README.md` for every call. Keep `LICENSE` beside the header.

Tested on macOS by unit tests (stdio, and the local channel over a unix socket against a test
listener). The Windows code has only been compiled with MinGW, never run on Windows. Which app
answers what, with the app's file:line, is in `README.md` "Platforms and how the game was
started": in short, a game the app starts gets every call over stdio on Windows (on Mac and Linux
only when the build ships `yougame-native.json`), and a game started on its own reaches only an app
built from the current code (the staging app today), never an older released app.

## Steps

1. Copy `yougame.h` into the game's source tree. Do not edit it.
2. In exactly one source file: `#define YOUGAME_IMPLEMENTATION` then `#include "yougame.h"`. Link
   `-pthread` (Mac/Linux) or, with MinGW, `-ladvapi32 -lshell32 -lole32`.
3. At startup call `yg_init(&config)` with `game_slug` set. Ask the creator for the slug (the part
   after `/g/` in the game's YouGame address); never guess one. Production is the default; only for
   a staging listing set `config.staging = 1` (and `yg_start_options.staging = 1` in the start hook).
4. Call `yg_update()` once per frame on the game thread, and `yg_shutdown()` at exit.
5. Wire a feedback key or button to `yg_open_feedback(YG_FEEDBACK_ASK, NULL, cb, NULL)`, shown only
   while `yg_should_show_feedback_button()`. Show `r->feedback.player_message` when not empty.

If the game uses an engine with its own main loop, call `yg_update()` from its per-frame hook.

## The calls

- Name: `yg_player_name()` after `config.on_ready`; empty means show "Player". When
  `yg_player_status()` is `YG_PLAYER_PENDING`, the player is not known yet: show "Player", and set
  `config.on_player`, which fires once when they arrive. Never re-ask hello or poll for the player:
  the header does that.
- Score: `yg_submit_score(score, cb, user)`.
- Saves, leaderboard, menu, names: `yg_save_write`, `yg_save_load`, `yg_save_clear`,
  `yg_leaderboard`, `yg_open_menu`, `yg_request_name`, `yg_set_name`. Any other wire type in
  `https://yougame.co/sdk.md` "Native builds": `yg_call(type, body_json, 0, cb, user)`.
- Every callback runs inside `yg_update()`, never in the call that started it. Every call answers
  exactly once (unless `yg_shutdown()` comes first). Copy strings out of `yg_result` to keep them.

Handle failures by `r->code`: `notAvailable` (no YouGame answered), `notYet` (the open app does not
do that call for a game it did not start: carry on without it), `noAnswer` and `busy` (try again
later, after `r->retry_after_seconds` when it is set).

## Check it worked

1. Build `example/main.c` next to the header and run it with the YouGame app closed: stderr says
   `started alone: looking for the YouGame app's local channel`; typing `f` then Enter opens
   `https://yougame.co/g/<slug>?feedback=bug` in the browser. A game the app started never opens
   the browser.
2. The staging YouGame app open and signed in: run it again and press `f`: the log says
   `found the YouGame app's local channel` and `YouGame hello: ok`, and the app's feedback sheet
   opens. Not yet checked against the real app on any platform: report what you see.
3. Started from the YouGame app: the log says `stdio`.
4. Unit tests: see "Tests" in `README.md`.

## Do not

- Do not print to stdout in a game the app starts: stdout is YouGame's channel. Log to stderr.
- Do not install a SIGPIPE handler for the plugin's sake: its thread blocks SIGPIPE on itself only.
- Do not put a token, key, player name, id or draft text in a log line, a URL or a file.
- Do not add a server call, an HTTP request or analytics of your own: YouGame features go through
  the header's calls only.
- Do not call the plugin from more than one thread.
- Do not gate features or players on your own rules: the only "not available" is what YouGame answers.
- Do not edit the header's transport code to fake an app answer; use the real app to test.
