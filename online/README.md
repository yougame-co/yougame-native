# yougame_online: online play in the game's own process

For a game the player starts themselves. The game keeps using `yougame.h` and `yougame_net.h`, and this library makes
its rooms connections and direct links whether the YouGame app is open or not, so the game has one path, not two.
With no app open it also answers the rest itself:

- **Sign in** opens YouGame's existing sign-in page in the player's browser. The sign-in is kept in the operating
  system's credential store, per site and game, and survives a restart.
- **Player identity**: `playerSeat` signs a session delegation with a key kept per site, game, profile and account in the credential store (a separate guest key when signed out). A voucher is optional: at most three seconds waiting for the site, then play without one. Ask once after the player signs in and a match finds it ready; it renews itself.
- **Match results**: `matchReceipt` sends a match's signed result to the public results log, signed in or not.
- **Online play**: the match ticket, the queue and room connection, and direct links (the app's own link code,
  `desktop/native/link`, compiled in).
- **Together**: party and lobby snapshots and live pushes, Ready, presence, party searches, lobby seats and host,
  match call-ups, and party and game chat. Uses the game's sign-in and rooms' game sockets; renews connections before
  the old ones close, and discovers parties made later in the browser. A `sit(true)` joins the party's existing lobby.
- Everything else the app does (the in-game menu, friends, invites, recording, ...) is refused with `notYet`.

With the app open, the app answers everything but the connections: the player needs no browser sign-in, and parties,
invites, voice and the in-game menu work as in any other game. It tells the library when to close the connections (the
player changed, or YouGame stopped the game's online play). An app older than this makes the connections itself, as
does the app for a game started by its Play button.

Windows, macOS and Linux. Whole matches have been played with it on Windows; parties, lobbies and chat are not tested in
a game yet, and neither is any game on macOS or Linux; there, the library's own checks pass (`posix_smoke`, below).

## Add it

1. `node bundle.mjs <game>/third_party/yougame/online` writes a source bundle with everything it builds from.
   `yougame.h` sits in the folder above it.
2. `add_subdirectory(third_party/yougame/online)` and put `yougame_online.dll` next to the game's program.
   - macOS: `libyougame_online.dylib`, next to the program or in the .app's `Contents/Frameworks`, signed with the game.
     Build it for the same processors as the game (`CMAKE_OSX_ARCHITECTURES`).
   - Linux: `libyougame_online.so`. Building needs libcurl's headers; the game itself links `-ldl` on glibc before 2.34.
3. `#include "online/yougame_online.h"` and `config.host = yg_online_host();` before `yg_init`.

Leave the library out and the game works as before: online play then needs the app.

On macOS the sign-in is kept in the keychain, under "YouGame online play". On Linux it is a file only the player can
read, in `$XDG_STATE_HOME/yougame-online` (`~/.local/state` when unset).

Tests that need no Windows and no network: `bash tests/run.sh`. On macOS and Linux, configure with
`-DYGONLINE_POSIX_SMOKE=ON` and run `./posix_smoke` in the build folder: it talks to staging and never touches the keychain.

Together uses the same `yg_call("together", ...)` requests and `on_line` pushes as the app; `yougame.h` needs no change.
Its hello answers the protocol's `{ v, level, ops, kinds, party, lobby }`. Only a level-2 subscriber gets the kinds it
listed, plus `stopped`. `open`, `watch`, `start` and `share` answer `unsupported` on this sign-in. Game chat reads the
site's history cursor after a reconnect and while listening; old lines before the first read stay quiet. Party chat
arrives live, but missed party lines cannot be recovered yet: `GAME_ROUTES` permits only POST for party chat and the
game-pass response supplies no history. No pass or socket URL is logged or stored between connections.

The app's main hello currently has no `together` advertisement to copy. This library exposes the protocol's
`{ v, level, ops, kinds }` descriptor there while signed in; its `together` hello matches the page's answer above.

## Find a match without game-specific YouGame UI

`yg_online_match()` loads the library from the same executable folder / app Frameworks folder as
`yg_online_host()`, and returns NULL when it or its match entry is absent. It also works without
`yg_init`: the library owns its client, sign-in, queue, room and polling loop. A game already using
`config.host = yg_online_host()` keeps doing so; both clients share the existing Host/Rooms/Links.
The private client uses the header's authenticated app channel, with its own ids. Its requests go to
an open app, or the existing host when no app answers. Its answers and connection pushes do not
reach the game's callbacks. It never takes the game's stdin/stdout channel.

The additional exported C entry is `const yg_match_api *yougame_online_match(int version)`;
versions 1 and 2 are supported, other versions return NULL. `yg_online_match()` asks for version 2
and falls back to 1, so with an older library `next` is NULL. The complete C table is:

```c
typedef struct yg_match_api {
  void (*find)(const char *mode, const char *target_json);
  void (*cancel)(void);
  int (*take_match)(void *buf, size_t cap);
  int (*link)(void *out_link_struct_of_4_members);
  int (*status)(char *buf, size_t cap);
  void (*receipt)(const void *bytes, size_t len);
  void (*match_over)(void);
  int (*next)(yg_match_event *ev, void *link_out); /* version 2 */
} yg_match_api;
```

Entry modes (`YG_MATCH_MODE_QUEUE`, `_FRIEND`, `_ROOM`, `_INVITE` in `yougame_online.h`; any other mode fails at once, with no sign-in, and the log names it): `find("queue", "{}")`; `find("friend", "{\"name\":\"Ada\"}")` (both
players name each other); `find("room", "{\"room\":\"abcdef\"}")`; or
`find("invite", "{}")` for the app's friend picker. The picker requires an app that supports
`mpFriend`; without one, status contains the host's existing refusal. Named-friend matching and
joining a room also work without the app. A signed-out standalone search opens the existing browser
sign-in and resumes automatically. Accepted app invites (`join` pushes or the hello room) are handled internally; the game needs no
push handler. `cancel()` and `match_over()` both leave the search/room.

At startup keep the table; the menu calls `find`; every frame polls for a ticket. For example, C++
glue around an existing libomc driver (its own configuration/frame hooks are unchanged):

```cpp
const yg_match_api* m = yg_online_match();
// Find action, or an existing menu row:
if (m) m->find("queue", "{}");
// Existing driver's omc_drv_host.receipt callback, installed when creating it:
// [](void*, const uint8_t* p, size_t n) { if (m) m->receipt(p, n); }
// Each frame, including menus/loading:
char ticket[8192];
omc_link link{};
if (m && m->link(&link))
  omc_drv_link(drv, &link);             // before the ticket; driver owns done()
int n = m ? m->take_match(ticket, sizeof ticket) : 0;
if (n > 0) omc_drv_ticket(drv, ticket, n);
// Cancel action: if (m) m->cancel();
// The driver's match ended: if (m) m->match_over();
```

`take_match` returns the exact byte length, copied once, without a terminating NUL; 0 means pending,
-1 failed (read status), -2 insufficient capacity (ticket retained; status explains). `status`
writes a complete NUL-terminated JSON object: `{"phase":"idle|signing_in|queue|room|matched",
"text":"player-facing words","error":"when something failed"}`. It returns the byte length
excluding NUL, or a negative required capacity including NUL. A game can use its existing notice
widget for the text. The library adds no Qt dialog or game-specific menu.
Call `link` before `take_match`; the ticket stays pending until the link has been handed over.

`link` returns 1 and fills the **four members of `omc_link`**, once per match, or returns 0:
`void *ctx; void (*send)(void*, const void*, size_t); size_t (*read)(void*, uint8_t[1200], uint32_t wait_us);
void (*done)(void*)`. Sending never waits; full rings drop a packet. Reading waits at most the given
microseconds. The driver calls `done` exactly once after its last read/send, even if it refuses the
ticket. Context and mapped ring stay valid until then, including after cancellation, another find,
or host shutdown. A new match waits for the previous driver's link to be released. App links use
its ring; standalone links use the existing `links.cpp` engine, for either direct or relay paths.

All table methods are safe from the game's frame/driver thread. Calls copy their arguments and post
work; polling reads mutex-protected snapshots. Network, sign-in, app waits and receipt retries run
on the library's loop. The driver may overlap one sender with one reader, as in BO's link contract.
No game calls `set_join_code`, supplies a port/address, parses rooms JSON or handles queue messages.
Player 0 generates 32 CSPRNG bytes and the room's existing `code`/`got` exchange gives both copies
the same secret. Queue searches use proposals/accept/go, hold the search for the 90-second grace,
and report failed starts and search again. A live room reconnects for up to 20 seconds.
BO's game-specific session-connected getter has no equivalent in this C table: the held socket
stays until its grace expires, a receipt arrives, or the driver finishes. A link failure during
that grace, or `match_over` before a receipt, reports `didnt-start`; explicit Cancel does not.

### Version 2: one call while waiting

`next` replaces polling `status`, `link` and `take_match`. Call it every frame (or from a timer) with
the same `yg_match_event`; it returns `ev->kind`:

- `YG_MATCH_NOTHING`: nothing new.
- `YG_MATCH_STATUS`: the phase or text changed. `ev->text` is plain UTF-8 for the game's notice
  widget, as is ("" means nothing to show). No JSON to parse.
- `YG_MATCH_READY`: a match. The link (`*link_out`, an `omc_link`) and the ticket (`ev->ticket`,
  `ev->ticket_len` bytes) are handed over together, once. The next call wipes the ticket.
- `YG_MATCH_FAILED`: the search ended without a match, once per failure; `ev->text` says why.

`ev->phase` (`idle`, `signing_in`, `queue`, `room`, `matched`) and `ev->text` always hold the
current state. The driver's `done()` on the link ends the match here too, so the game needs no
`match_over` (version-1 libraries need it; calling it anyway is harmless). Receipts need no game code
either when the driver writes them as files: libomc's driver without `host.receipt` saves each one
as `<data dir>/Receipts/*.receipt`, and the library uploads and deletes them (right as the match
ends, then while no match is starting). The data dir is `omc_data_dir` in `yougame-native.json`,
else `$OMC_DATA_DIR`; use the same folder as `omc_drv_config.data_dir`. A file YouGame refuses three
times is left where it is.

```c
const yg_match_api *m = yg_online_match();
static yg_match_event ev;
/* Find button: */ if (m) m->find("queue", "{}");
/* Each frame: */
omc_link link;
if (m && m->next && m->next(&ev, &link) == YG_MATCH_READY) {
  omc_drv_link(drv, &link);
  omc_drv_ticket(drv, ev.ticket, ev.ticket_len);
}
show_notice(ev.text);
/* Cancel button: */ if (m) m->cancel();
```

### Configuration and ticket

Read from **`yougame-native.json` beside the executable**, never the working directory:

```json
{
  "slug": "your-game",
  "staging": false,
  "pool": "your-compatible-builds",
  "version": "1.0",
  "omc_profile": "your-game@0",
  "omc_fingerprint": "64 hex characters, when the game has a fingerprint",
  "omc_data_dir": "the driver's data folder (optional; $OMC_DATA_DIR otherwise)"
}
```

A build that declares its online `modes` names each mode's pool inside it
(`"modes": [{ "id": "unranked", "players": 2, "pool": "omc-0:pplus" }]`): a search joins the pool of the
mode it asks for (`mode`, default `unranked`), and the top-level `pool` is only the fallback for a mode
without one. A find target's own `pool` overrides both.
`omc_pool` aliases `pool`; `omc_profile` aliases `profile` (default `slug + "@0"`). Set the profile
to the same value as `omc_drv_config.profile`, e.g. `brawl-pplus@0` for Brawl. Each find's target can
override these keys, plus `seats` (default 1), matchmaking `mode` (default `unranked`) and `ranked`
(default false), alongside its `name`/`room`. Slug, staging and version overrides reconfigure the
shared online session before searching; while the game's host is open, only a staging change rebuilds it.
The compatibility pool goes into the existing ticket's
`lobby.compatibility`; the site still chooses the queue. When a legacy game supplies its slug and
version through its normal hello and the file omits them, those supply the defaults.

One serializer writes `NAME=value\n` ticket bytes for `omc_drv_ticket`: `OMC_SECRET`,
`OMC_MACHINE` (0 hosts, 1 joins), `OMC_TICKET_ID` (room id), `OMC_MODE` (ticket queue, else find
mode), `OMC_SEATS`, `OMC_PLAYER_NAME`, and when present and valid `OMC_FINGERPRINT`, `OMC_IDENTITY` and
(only beside an identity) `OMC_VOUCHER`, the site's voucher for seat 0, and `OMC_EQUIV` when the
site signed an equivalence group for two different builds (comma-separated 64-hex fingerprints,
ascending, at most 24; sent only when exactly valid, since libomc refuses a whole ticket over one bad
`OMC_` line). Needs a current libomc
driver: older drivers cap ticket values at 255 characters and drop the
identity.
With this link it omits `OMC_PEERS`, `OMC_RELAY`, `OMC_RELAY_KEY` and `OMC_UDP_PORT`. It never
changes the process environment. No identity line means the driver uses its guest identity.

`OMC_MODE` is YouGame's queue name, not your game's rules. libomc's driver uses it as the match
mode when the game sets none (`omc_drv_config.mode`), and both copies must agree on it. A game whose
setup only accepts its own mode names (for example `"1v1"`) sets `mode` itself.

The library's log (sign-in, match refusals, receipt uploads, link events; never a token, code,
ticket or address) normally goes to the game's YouGame channel, which a game using only the match
API doesn't read. Set `YOUGAME_ONLINE_LOG=stderr`, or a file path to append to, to see it.

Signing in from a copy run on its own: the status text always carries the sign-in page and code,
even when a browser was asked to open, since a copy with no screen (ssh, headless, Linux without a
desktop) would otherwise wait forever.

Identity uses the **existing launcher's format**, not an in-memory struct: hex of the session seed
(32), player public key (32), expiry (8, big-endian) and delegation (64): 136 bytes / 272 hex digits.
`playerSeat` also fetches its optional voucher; this launch format has no voucher field, so it
cannot carry that voucher into the driver. A refused/late seat does not hold play forever. The raw
signed receipt callback uploads through the existing `matchReceipt` path and its retries; there is
no receipt-path API. BO's game-specific disk log/retry registry remains the driver's responsibility.

Offline checks: `bash tests/run.sh`, or `YGONLINE_SANITIZE=1 bash tests/run.sh` for address/undefined
behavior sanitizers. They cover both copies, fake app and standalone answers, the actual POSIX ring,
the C entry/loader (including an absent library), and receipt bytes. These are library checks, not
a real two-machine game/app playthrough.
