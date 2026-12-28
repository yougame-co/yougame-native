/* Teams Probe: protocol-only Doubles start-short QA, no simulation or result reporting.
 * Watch Probe's yougame.h + yougame_net.h skeleton: stdio when app-started, local
 * channel when self-started. Only the app opens sockets. Staging listing/build required.
 *
 * Friends lobby v2 (https://yougame.co/sdk.md "Friends lobby v2", "Searching from a v2 lobby"): the home declares
 * one `doubles` mode (2 to 4 players, queueTeams 2, startAfter) under `friends-lobby-2`, no game-specific marker.
 * S: private four-seat home -> hello -> host start with queue casual -> party.queueing ->
 *    casual mpTicket naming friends_mode -> queue -> matched -> party-matched on the home ->
 *    declared-seats room: its welcome's room.seats (player and open seats, two teams).
 * C: cancel. Q/Esc: leave and exit. A match screen exits after 60 seconds.
 * --after N accepts 1..600 seconds (default 20). Log beside the executable.
 *
 * Windows: x86_64-w64-mingw32-gcc -std=c99 -O2 -Wall -Wextra -mwindows
 *   example/teams_probe.c -o example/build/teams_probe.exe
 *   -lgdi32 -ladvapi32 -lshell32 -lole32
 * Host: clang -std=c99 -Wall -Wextra -Wpedantic -pthread teams_probe.c -o teams_probe
 * Headless fake-app tests: node --test tests/teams_probe.test.mjs
 *
 * UX (Watch Probe baseline -> here): idle 4 -> 3 text elements, 0 -> 0 buttons;
 * match 6 -> 6 text elements (7 with an error), 0 -> 0 buttons. No helper paragraph.
 * Names/ids/tickets stay in memory; only fixed event/type labels reach the log.
 */
#define YOUGAME_IMPLEMENTATION
#include "../yougame.h"
#define YGNET_IMPLEMENTATION
#include "../yougame_net.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct { const char *p; size_t n; } Json;
typedef struct { int human, cpu, team; char name[160]; } Seat; /* cpu: an open seat the game fills */
enum { CONNECTING, IDLE, HOME_TICKET, HOME, SEARCH_TICKET, SEARCHING, ASSEMBLING, MATCH, LEAVING, DONE };
static ygnet *net;
static FILE *probe_log;
static int phase = CONNECTING, after_seconds = 20, home_conn, queue_conn, match_conn;
static int home_up, queue_up, match_up;
static int hello_sent, start_sent, my_seat = -1, have_setup, connected_before;
static long home_rev = -1;
static unsigned generation, room_epoch;
static unsigned long long boot_at, search_at, matched_at, screen_at, leave_at, ping_at;
static char home_code[16], match_code[16], me[80], nonce[40], error_text[400];
static char home_roster[6001] = "[]", match_roster[6001] = "[]";
static char *search_ticket;
static Seat seats[4];
#ifdef TP_TESTING
static unsigned long long test_advance;
#endif
static void redraw(void);
static void key(int k);
static void clear_summary(void);

static unsigned long long now_ms(void) {
  unsigned long long ms;
#ifdef _WIN32
  ms = (unsigned long long)GetTickCount64();
#else
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  ms = (unsigned long long)ts.tv_sec * 1000 + (unsigned long long)ts.tv_nsec / 1000000;
#endif
#ifdef TP_TESTING
  ms += test_advance;
#endif
  return ms;
}

static void note(const char *fmt, ...) {
  char text[192], stamp[32] = "";
  time_t t = time(NULL);
  struct tm *utc = gmtime(&t);
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(text, sizeof text, fmt, ap);
  va_end(ap);
  if (utc) strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%SZ", utc);
  if (probe_log) {
    fprintf(probe_log, "%s +%.1fs %s\n", stamp, (double)(now_ms() - boot_at) / 1000, text);
    fflush(probe_log);
  }
  fprintf(stderr, "teams_probe: %s\n", text);
}

static void state(int next) {
  static const char *names[] = {"connecting", "ready", "home-ticket", "home", "search-ticket",
    "searching", "assembling", "match", "leaving", "done"};
  if (phase != next) { phase = next; note("STATE %s", names[next]); redraw(); }
}

/* Never echo arbitrary error bodies, close reasons, names, ids or app log text. */
static void error(const char *code, const char *text) {
  snprintf(error_text, sizeof error_text, "%s: %s", code && *code ? code : "error", text ? text : "");
  note("ERROR displayed");
  redraw();
}

static void received(const char *type) {
  static const char *known[] = {"hello", "mpTicket", "mpRoom", "net", "welcome", "lobby", "searching",
    "matched", "yg.mu.lobby", "pong", "start", "join", "left", "leave", "away", "error", "refuse",
    "search-error", "command-error", "player", "roomCommand", "joinRoom", "friendRoom", "embed", "other"};
  size_t i;
  for (i = 0; i < sizeof known / sizeof known[0]; i++)
    if (!strcmp(type, known[i])) { note("RECV %s", known[i]); return; }
  note("RECV other");
}

/* Bounded JSON spans: never confuse a nested seat/revision/nonce with a top-level one. */
static const char *ws(const char *p, const char *e) {
  while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++;
  return p;
}
static const char *skip(const char *p, const char *e, int depth) {
  char close;
  p = ws(p, e);
  if (p == e || depth > 16) return e;
  if (*p == '"') {
    for (p++; p < e; p++) {
      if (*p == '\\' && p + 1 < e) p++;
      else if (*p == '"') return p + 1;
    }
    return e;
  }
  if (*p == '{' || *p == '[') {
    close = *p++ == '{' ? '}' : ']';
    while ((p = ws(p, e)) < e && *p != close) {
      if (*p == ':' || *p == ',') p++;
      else p = skip(p, e, depth + 1);
    }
    return p < e ? p + 1 : e;
  }
  while (p < e && *p != ',' && *p != '}' && *p != ']' && *p > ' ') p++;
  return p;
}
static Json json(const char *s) { Json j = {s, s ? strlen(s) : 0}; return j; }
static Json field(Json j, const char *name) {
  Json none = {NULL, 0};
  const char *p, *end, *k, *ke, *v, *ve;
  if (!j.p || !j.n) return none;
  end = j.p + j.n; p = ws(j.p, end);
  if (p == end || *p++ != '{') return none;
  while ((p = ws(p, end)) < end && *p != '}') {
    if (*p != '"') return none;
    k = p; ke = skip(k, end, 0); p = ws(ke, end);
    if (p == end || *p++ != ':') return none;
    v = ws(p, end); ve = skip(v, end, 0);
    if ((size_t)(ke - k) == strlen(name) + 2 && !memcmp(k + 1, name, strlen(name))) {
      Json out = {v, (size_t)(ve - v)}; return out;
    }
    p = ws(ve, end);
    if (p == end || *p++ != ',') break;
  }
  return none;
}
static Json item(Json j, int index) {
  Json none = {NULL, 0};
  const char *p, *e, *q;
  if (!j.p || !j.n) return none;
  e = j.p + j.n; p = ws(j.p, e);
  if (p == e || *p++ != '[') return none;
  while ((p = ws(p, e)) < e && *p != ']') {
    q = skip(p, e, 0);
    if (!index--) { Json out = {p, (size_t)(q - p)}; return out; }
    p = ws(q, e); if (p == e || *p++ != ',') break;
  }
  return none;
}
static int text(Json j, const char *key_name, char *out, size_t cap) {
  out[0] = 0;
  return j.p && ygnet_json_str(j.p, j.n, key_name, out, cap) >= 0;
}
static long number(Json j, const char *key_name, long fallback) {
  Json v = field(j, key_name);
  char *end;
  long n;
  if (!v.p || !v.n) return fallback;
  n = strtol(v.p, &end, 10);
  return end == v.p + v.n ? n : fallback;
}
static int is(Json j, const char *key_name, const char *value) {
  char buf[80]; return text(j, key_name, buf, sizeof buf) && !strcmp(buf, value);
}
static int truth(Json j, const char *key_name) {
  Json v = field(j, key_name); return v.n == 4 && !memcmp(v.p, "true", 4);
}
static int room_valid(const char *s) {
  size_t i, n = strlen(s);
  if (n < 6 || n > 12) return 0;
  for (i = 0; i < n; i++) if (!(s[i] >= 'a' && s[i] <= 'z') && !(s[i] >= '0' && s[i] <= '9')) return 0;
  return 1;
}

static const char *transport(void) {
  return yg_transport_kind() == YG_TRANSPORT_STDIO ? "app" :
    yg_transport_kind() == YG_TRANSPORT_LOCAL ? "self-started" : "disconnected";
}
static int send_frame(int conn, const char *body) {
  int rc = ygnet_send(net, conn, body);
  if (rc) error("send", ygnet_strerror(rc));
  return !rc;
}
static void close_conn(int *conn) {
  if (*conn > 0) ygnet_close(net, *conn, 1000, "left");
  if (conn == &home_conn) home_up = 0;
  if (conn == &queue_conn) queue_up = 0;
  if (conn == &match_conn) match_up = 0;
  *conn = 0;
}
static void on_room(void *user, const yg_result *r) {
  (void)user; received("mpRoom");
  if (!r->ok && phase < LEAVING) error(r->code, r->error);
}

/* Foreground epochs change when switching home -> match -> cleared; never publish ids to logs. */
static void summary(int match, const char *next_phase, Json frame) {
  Json roster = field(frame, "players");
  char body[8192];
  char *saved = match ? match_roster : home_roster;
  if (roster.p && roster.n <= 6000 && roster.p[0] == '[') {
    memcpy(saved, roster.p, roster.n); saved[roster.n] = 0;
  }
  roster = json(saved);
  (void)next_phase; /* fixed labels only reach the log; the summary itself names no phase */
  snprintf(body, sizeof body,
    "{\"code\":\"%s\",\"mode\":\"doubles\",\"queue\":\"%s\",\"size\":4,"
    "\"roomEpoch\":%u,\"ready\":%s,\"readyBy\":\"game\",\"lifecycle\":\"game\","
    "\"players\":%.*s}",
    match ? match_code : home_code, match ? "casual" : "private",
    room_epoch, match && have_setup ? "true" : "false", (int)roster.n, roster.p);
  yg_call("mpRoom", body, 0, on_room, NULL);
}

/* A v2 home's search ends on `cancel` from anyone seated, at the lobby's latest revision. */
static void send_cancel(void) {
  char frame[96];
  if (home_rev >= 0) snprintf(frame, sizeof frame, "{\"t\":\"yg.mu.lobby\",\"v\":1,\"op\":\"cancel\",\"rev\":%ld}", home_rev);
  else snprintf(frame, sizeof frame, "{\"t\":\"yg.mu.lobby\",\"v\":1,\"op\":\"cancel\"}");
  send_frame(home_conn, frame);
}
static void cancel_search(void) {
  if (phase == MATCH || phase >= LEAVING || phase == IDLE || phase == CONNECTING) return;
  generation++; /* Old ticket callbacks must never open a queue after Cancel. */
  close_conn(&queue_conn); close_conn(&match_conn);
  if (home_conn > 0) {
    send_cancel();
    send_frame(home_conn, "{\"t\":\"yg.mu.lobby\",\"v\":1,\"op\":\"leave\"}");
  }
  close_conn(&home_conn);
  free(search_ticket); search_ticket = NULL;
  clear_summary();
  state(IDLE);
}
static void clear_summary(void) {
  char body[96];
  snprintf(body, sizeof body, "{\"code\":null,\"players\":[],\"roomEpoch\":%u}", ++room_epoch);
  yg_call("mpRoom", body, 0, on_room, NULL);
}
static void leave(void) {
  if (phase >= LEAVING) return;
  generation++;
  state(LEAVING); leave_at = now_ms();
  close_conn(&queue_conn);
  if (home_conn > 0) {
    send_cancel();
    send_frame(home_conn, "{\"t\":\"yg.mu.lobby\",\"v\":1,\"op\":\"leave\"}");
  }
  if (match_conn > 0) send_frame(match_conn, "{\"t\":\"leave\"}");
  close_conn(&match_conn); close_conn(&home_conn);
  clear_summary();
}

static void on_ticket(void *user, const yg_result *r) {
  unsigned asked = *(unsigned *)user;
  int c;
  free(user);
  received("mpTicket");
  if (asked != generation || phase >= LEAVING) return;
  if (!r->ok) { error(r->code, r->error); cancel_search(); return; }
  if (phase == HOME_TICKET) {
    ygnet_open_opts opts;
    memset(&opts, 0, sizeof opts); opts.room = home_code;
    c = ygnet_open(net, r->result_json, &opts);
    if (c < 0) { error("home", ygnet_strerror(c)); cancel_search(); return; }
    home_conn = c; state(HOME);
  } else if (phase == SEARCH_TICKET) {
    free(search_ticket);
    search_ticket = (char *)malloc(strlen(r->result_json) + 1);
    if (!search_ticket) { error("memory", "No memory for search"); cancel_search(); return; }
    strcpy(search_ticket, r->result_json);
    c = ygnet_open(net, search_ticket, NULL);
    if (c < 0) { error("queue", ygnet_strerror(c)); cancel_search(); return; }
    queue_conn = c; state(SEARCHING);
  }
}
/* The one mode the home declares, exactly as its search's friends_mode repeats it. */
#define TP_MODE "{\"id\":\"doubles\",\"min\":2,\"max\":4,\"teams\":true,\"queueTeams\":2,\"startAfter\":%d}"
#define TP_COMPAT "teams-probe-v1:friends-lobby-2"
static void ask_ticket(int search) {
  char body[700];
  unsigned *asked = (unsigned *)malloc(sizeof *asked);
  if (!asked) { error("memory", "No memory for request"); cancel_search(); return; }
  *asked = generation;
  /* Search: a home of one computer names no party (sdk.md); players is the mode's max, minPlayers its min. */
  if (search) snprintf(body, sizeof body,
    "{\"mode\":\"doubles\",\"players\":4,\"ranked\":false,\"queue\":\"casual\","
    "\"lobby\":{\"version\":1,\"minPlayers\":2,\"maxLocalPlayers\":2,\"compatibility\":\"" TP_COMPAT "\"},"
    "\"friends_mode\":" TP_MODE "}", after_seconds);
  else snprintf(body, sizeof body,
    "{\"mode\":\"doubles\",\"players\":4,\"ranked\":false,\"queue\":\"private\",\"room\":\"%s\","
    "\"lobby\":{\"version\":1,\"minPlayers\":1,\"maxLocalPlayers\":1,\"compatibility\":\"" TP_COMPAT "\","
    "\"friends\":{\"teams\":2,\"modes\":[" TP_MODE "]}}}", home_code, after_seconds);
  state(search ? SEARCH_TICKET : HOME_TICKET);
  if (!yg_call("mpTicket", body, 0, on_ticket, asked)) {
    free(asked); error("mpTicket", "Request unavailable"); cancel_search();
  }
}
static void search(void) {
  unsigned long process;
  if (phase != IDLE) return;
  if (!yg_connected() || ygnet_status(net) != 1) { error("notAvailable", "Open the YouGame Staging app"); return; }
  error_text[0] = 0;
  generation++; room_epoch++;
  hello_sent = start_sent = have_setup = 0; my_seat = -1; home_rev = -1;
  me[0] = nonce[0] = match_code[0] = 0;
  strcpy(home_roster, "[]"); strcpy(match_roster, "[]");
  memset(seats, 0, sizeof seats);
  /* Bounded lowercase room code; process id avoids collisions between simultaneous copies. */
#ifdef _WIN32
  process = (unsigned long)GetCurrentProcessId();
#else
  process = (unsigned long)getpid();
#endif
  snprintf(home_code, sizeof home_code, "tp%08lx", (unsigned long)((now_ms() ^ process) & 0xffffffffUL));
  search_at = now_ms(); ping_at = search_at;
  ask_ticket(0);
}

static void lobby_state(Json j) {
  Json list = field(j, "seats"), mine = {NULL, 0};
  int i;
  char id[80], frame[160];
  if (number(j, "rev", -1) >= 0) home_rev = number(j, "rev", -1);
  if (phase != HOME || !me[0]) return;
  for (i = 0; i < 4; i++) {
    Json s = item(list, i);
    if (text(s, "id", id, sizeof id) && !strcmp(id, me)) { mine = s; my_seat = (int)number(s, "seat", -1); break; }
  }
  if (!mine.p || my_seat < 0 || my_seat > 3) return;
  if (!hello_sent) {
    hello_sent = 1;
    send_frame(home_conn, "{\"t\":\"yg.mu.lobby\",\"v\":1,\"op\":\"hello\","
      "\"settingsDigest\":\"teams_probe_v1\",\"cardDigest\":\"teams_probe_v1\"}");
  } else if (truth(mine, "ready") && !start_sent) {
    /* The host's Start with a queue (and no stage) searches the lobby's mode with the home as one party. */
    long rev = number(j, "rev", -1);
    if (rev < 0) return;
    start_sent = 1;
    snprintf(frame, sizeof frame, "{\"t\":\"yg.mu.lobby\",\"v\":1,\"op\":\"start\",\"rev\":%ld,\"queue\":\"casual\"}", rev);
    send_frame(home_conn, frame);
  }
}
/* A seat's name from the welcome's participants (or players): the one whose connectionId and localIndex the seat names. */
static void seat_name(Json welcome, const char *of, long local, char *out, size_t cap) {
  static const char *lists[] = {"participants", "players"};
  int l, i;
  char cid[80];
  out[0] = 0;
  for (l = 0; l < 2 && !out[0]; l++) {
    Json list = field(welcome, lists[l]);
    for (i = 0; i < 16; i++) {
      Json p = item(list, i);
      if (!p.p) break;
      if (text(p, "connectionId", cid, sizeof cid) && !strcmp(cid, of) && number(p, "localIndex", 0) == local) {
        text(p, "name", out, cap); break;
      }
    }
  }
}
/* The matched room's seats (welcome.room.seats): four, two per team; player seats are people, open (or game) seats are
 * the game's to fill. Seats carry no slot, so they are shown team by team in the room's order. */
static void setup_match(Json j) {
  Seat next[4];
  Json list = field(field(j, "room"), "seats");
  int i, t, n = 0, human_count = 0, open_count = 0, counts[2] = {0, 0};
  memset(next, 0, sizeof next);
  if (have_setup || phase != ASSEMBLING || !list.p) return;
  for (t = 0; t < 2; t++) {
    for (i = 0; i < 5; i++) {
      Json s = item(list, i);
      long team;
      char of[80];
      if (!s.p) break;
      team = number(s, "team", -1);
      if (team < 0 || team > 1) goto bad;
      if (team != t) continue;
      if (n >= 4 || counts[team] >= 2) goto bad;
      next[n].team = (int)team; counts[team]++;
      if (is(s, "kind", "player")) {
        next[n].human = 1; human_count++;
        if (text(s, "of", of, sizeof of)) seat_name(j, of, number(s, "local", 0), next[n].name, sizeof next[n].name);
        if (!next[n].name[0]) snprintf(next[n].name, sizeof next[n].name, "Player %d", n + 1);
      } else if (is(s, "kind", "open") || is(s, "kind", "game")) {
        next[n].cpu = 1; open_count++;
        strcpy(next[n].name, "CPU (open seat filled)");
      } else goto bad;
      n++;
    }
  }
  if (n != 4 || counts[0] != 2 || counts[1] != 2 || human_count < 2) goto bad;
  memcpy(seats, next, sizeof seats); have_setup = 1; screen_at = now_ms();
  state(MATCH); note("SETUP humans=%d open=%d", human_count, open_count);
  summary(1, "playing", json("{}"));
  return;
bad:
  error("bad_setup", "Expected four seats across two teams");
}

static void on_message(void *user, int conn, const char *data, size_t len) {
  Json j = {data, len};
  char type[48], code[80], message[256];
  (void)user;
  text(j, "t", type, sizeof type); received(type);
  if (phase >= LEAVING) return;
  if (field(j, "error").p || !strcmp(type, "error") || !strcmp(type, "refuse") ||
      !strcmp(type, "command-error") || !strcmp(type, "search-error") || is(j, "op", "refuse")) {
    if (!text(j, "code", code, sizeof code)) text(j, "error", code, sizeof code);
    if (!text(j, "message", message, sizeof message)) text(j, "text", message, sizeof message);
    error(code[0] ? code : type, message);
    return;
  }
  if (conn == home_conn) {
    if (!strcmp(type, "welcome")) {
      text(j, "me", me, sizeof me); summary(0, "home", j);
    } else if (!strcmp(type, "yg.mu.lobby") && is(j, "op", "state")) lobby_state(j);
    else if (!strcmp(type, "lobby") && phase == HOME && start_sent) {
      Json queueing = field(field(j, "party"), "queueing");
      size_t n, i;
      if (!is(queueing, "queue", "casual") || !is(queueing, "mode", "doubles") || !text(queueing, "id", nonce, sizeof nonce) || number(queueing, "n", 0) != 1) return;
      n = strlen(nonce);
      if (n < 12 || n > 32) { error("bad_search", "Invalid search generation"); return; }
      for (i = 0; i < n; i++) if (!(nonce[i] >= 'a' && nonce[i] <= 'z') && !(nonce[i] >= '0' && nonce[i] <= '9')) {
        error("bad_search", "Invalid search generation"); return;
      }
      summary(0, "searching", j); ask_ticket(1);
    }
  } else if (conn == queue_conn && !strcmp(type, "matched") && phase == SEARCHING) {
    ygnet_open_opts opts;
    char replacement[8192];
    const char *ticket = search_ticket;
    int c;
    if (!text(j, "room", match_code, sizeof match_code) || !room_valid(match_code)) { error("bad_match", "Invalid match destination"); return; }
    if (text(j, "ticket", replacement, sizeof replacement) && replacement[0]) ticket = replacement;
    matched_at = now_ms(); room_epoch++;
    state(ASSEMBLING);
    memset(&opts, 0, sizeof opts); opts.room = match_code;
    c = ygnet_open(net, ticket, &opts);
    if (c < 0) { error("match", ygnet_strerror(c)); cancel_search(); return; }
    match_conn = c; close_conn(&queue_conn);
    /* The home stands down once a member says the search matched (sdk.md "Searching from a v2 lobby"). */
    if (home_conn > 0) {
      char frame[96];
      snprintf(frame, sizeof frame, "{\"t\":\"party-matched\",\"id\":\"%s\"}", nonce);
      send_frame(home_conn, frame);
    }
  } else if (conn == match_conn) {
    if (!strcmp(type, "welcome")) { summary(1, "assembling", j); setup_match(j); }
  }
}
static void on_open(void *user, int conn) {
  (void)user;
  if (conn == home_conn) home_up = 1;
  if (conn == queue_conn) queue_up = 1;
  if (conn == match_conn) match_up = 1;
  note("SOCKET open");
}
static void on_error(void *user, int conn, const char *code, const char *message) {
  (void)user; (void)conn; error(code, message);
}
static void on_close(void *user, int conn, int code, const char *reason) {
  (void)user; (void)reason;
  note("SOCKET close code=%d", code);
  if (conn != home_conn && conn != queue_conn && conn != match_conn) return;
  if (conn == home_conn) home_conn = home_up = 0;
  if (conn == queue_conn) queue_conn = queue_up = 0;
  if (conn == match_conn) match_conn = match_up = 0;
  if (phase < LEAVING) { error("closed", "Connection ended"); leave(); }
}

static void ready_net(void *user) {
  const char *h = yg_hello_json(); (void)user;
  received("hello"); ygnet_hello_result(net, h, strlen(h));
  if (phase == CONNECTING && ygnet_status(net) == 1) state(IDLE);
  else if (ygnet_status(net) < 0) error("netBroker", ygnet_strerror(ygnet_status(net)));
}
static void line_net(void *user, const char *line, size_t len) {
  char *copy = (char *)malloc(len + 1);
  (void)user;
  if (!copy) { error("memory", "No memory for message"); return; }
  memcpy(copy, line, len); copy[len] = 0;
  received("net"); ygnet_dispatch(net, copy, len); free(copy);
}
static int screen(char out[8][448]) {
  int n = 0, i, open_count = 0;
  snprintf(out[n++], 448, "Teams Probe [%s]%s", transport(), phase == MATCH ? "    Q / Esc  Quit" : "");
  if (phase == MATCH) {
    for (i = 0; i < 4; i++) open_count += seats[i].cpu;
    if (open_count) snprintf(out[n++], 448, "Started %d of 4 after %llus", 4 - open_count, (matched_at - search_at) / 1000);
    else snprintf(out[n++], 448, "Full match - %llus", (matched_at - search_at) / 1000);
    for (i = 0; i < 4; i++) snprintf(out[n++], 448, "Team %d: %s", i / 2 + 1, seats[i].name);
  } else if (phase >= HOME_TICKET && phase <= ASSEMBLING)
    snprintf(out[n++], 448, "Searching\xe2\x80\xa6 %llus", (now_ms() - search_at) / 1000);
  else snprintf(out[n++], 448, "%s", phase == IDLE ? "Ready" : phase >= LEAVING ? "Leaving" : "Connecting");
  if (phase != MATCH) snprintf(out[n++], 448, "S  Search    C  Cancel    Q / Esc  Quit");
  if (error_text[0]) snprintf(out[n++], 448, "%s", error_text);
  return n;
}
static void on_push(void *user, const char *type, const char *payload) {
  (void)user; received(type);
#ifdef TP_TESTING
  if (!strcmp(type, "probeKey")) { char k[8]; if (text(json(payload), "key", k, sizeof k)) key(k[0]); }
  else if (!strcmp(type, "probeAdvance")) {
    long ms = number(json(payload), "ms", 0); if (ms > 0 && ms <= 61000) test_advance += (unsigned long long)ms;
  } else if (!strcmp(type, "probeScreen")) {
    char rows[8][448], escaped[2800], body[3200];
    int n = screen(rows), i;
    strcpy(body, "{\"rows\":[");
    for (i = 0; i < n; i++) {
      ygnet_json_quote(escaped, sizeof escaped, rows[i], strlen(rows[i]));
      if (i) strcat(body, ",");
      if (strlen(body) + strlen(escaped) + 4 < sizeof body) strcat(body, escaped);
    }
    strcat(body, "]}");
    yg_call("probeScreen", body, 0, NULL, NULL);
  }
#else
  (void)payload;
#endif
}
static void quiet_log(void *user, int level, const char *message) {
  (void)user; (void)message; note("SDK event level=%d", level);
}
static void quit_push(void *user) { (void)user; leave(); }
static int net_write(void *user, const char *line, size_t len) { (void)user; return yg_write_line(line, len) ? 1 : 0; }
static long long net_id(void *user) { (void)user; return yg_next_id(); }
static void key(int k) {
  if (k == 's' || k == 'S') search();
  else if (k == 'c' || k == 'C') cancel_search();
  else if (k == 'q' || k == 'Q' || k == 27) leave();
}
static void tick(void) {
  unsigned long long now;
  yg_update(); now = now_ms();
  if (yg_connected()) connected_before = 1;
  else if (connected_before) { error("disconnected", "YouGame connection ended"); leave(); }
  if (phase == MATCH && now - screen_at >= 60000) leave();
  if (phase == LEAVING && now - leave_at >= 700) state(DONE); /* drain writes before shutdown */
  if (phase < LEAVING && now - ping_at >= 5000) {
    char ping[80]; snprintf(ping, sizeof ping, "{\"t\":\"ping\",\"at\":%llu}", now);
    if (home_up) send_frame(home_conn, ping);
    if (queue_up) send_frame(queue_conn, ping);
    if (match_up) send_frame(match_conn, ping);
    ping_at = now;
  }
  redraw();
}
static int setup(int argc, char **argv, const char *exe) {
  int i;
  char path[1200];
  const char *slash = strrchr(exe, '/'), *back = strrchr(exe, '\\');
  size_t dir;
  yg_config game;
  ygnet_config cfg;
  if (back && (!slash || back > slash)) slash = back;
  dir = slash ? (size_t)(slash - exe + 1) : 0;
  const char *log_path = NULL;
  for (i = 1; i < argc; i++) {
    char *end;
    long value;
    if (!strcmp(argv[i], "--log") && i + 1 < argc) { log_path = argv[++i]; continue; }
    if (strcmp(argv[i], "--after") || i + 1 == argc) { fprintf(stderr, "Use --after 1..600 [--log file]\n"); return 1; }
    value = strtol(argv[++i], &end, 10);
    if (!argv[i][0] || *end || value < 1 || value > 600) { fprintf(stderr, "Use --after 1..600\n"); return 1; }
    after_seconds = (int)value;
  }
  if (log_path) snprintf(path, sizeof path, "%s", log_path);
  else snprintf(path, sizeof path, "%.*steams_probe.log", (int)dir, exe);
  probe_log = fopen(path, "a");
  /* A log that can't be opened never stops the probe: the screen still shows every state. */
  if (!probe_log) fprintf(stderr, "Cannot open %s; continuing without a log\n", path);
  boot_at = ping_at = now_ms(); note("STATE connecting");
  memset(&cfg, 0, sizeof cfg);
  cfg.write = net_write; cfg.next_id = net_id; cfg.on_open = on_open;
  cfg.on_message = on_message; cfg.on_error = on_error; cfg.on_close = on_close;
  net = ygnet_create(&cfg); if (!net) return 1;
  memset(&game, 0, sizeof game);
  game.game_slug = "teams-probe-agent-test"; game.game_version = "1.0";
  game.engine = "teams-probe"; game.staging = 1;
  game.on_ready = ready_net; game.on_player = ready_net; game.on_line = line_net;
  game.on_push = on_push; game.on_quit = quit_push; game.log = quiet_log;
  return yg_init(&game) != 0;
}
static void cleanup(void) {
  yg_shutdown(); ygnet_destroy(net); free(search_ticket);
  if (probe_log) fclose(probe_log);
}

#ifdef _WIN32
static HWND window;
static void redraw(void) { if (window) InvalidateRect(window, NULL, FALSE); }
static LRESULT CALLBACK window_proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
  switch (msg) {
  case WM_TIMER: tick(); if (phase == DONE) DestroyWindow(h); return 0;
  case WM_KEYDOWN: if (!(l & (1L << 30))) key((int)w); return 0;
  case WM_CLOSE: leave(); return 0;
  case WM_ERASEBKGND: return 1;
  case WM_PAINT: {
    PAINTSTRUCT ps;
    RECT area;
    HDC dc = BeginPaint(h, &ps);
    char rows[8][448];
    int n = screen(rows), i, height, width, font_size;
    HFONT font, old;
    HBRUSH bg = CreateSolidBrush(RGB(24, 22, 40));
    GetClientRect(h, &area); FillRect(dc, &area, bg); DeleteObject(bg);
    height = area.bottom; width = area.right;
    font_size = height / 15; if (font_size > width / 37) font_size = width / 37;
    if (font_size < 1) font_size = 1;
    font = CreateFontW(font_size, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    old = (HFONT)SelectObject(dc, font); SetBkMode(dc, TRANSPARENT);
    for (i = 0; i < n; i++) {
      wchar_t line[448];
      RECT row = {width / 30, height / 25 + i * height / 9, width - width / 30, height / 25 + (i + 1) * height / 9};
      MultiByteToWideChar(CP_UTF8, 0, rows[i], -1, line, 448);
      SetTextColor(dc, error_text[0] && i == n - 1 ? RGB(255, 130, 130) : i == 1 ? RGB(80, 220, 160) : RGB(235, 235, 245));
      DrawTextW(dc, line, -1, &row, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    SelectObject(dc, old); DeleteObject(font); EndPaint(h, &ps); return 0;
  }
  case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(h, msg, w, l);
}
int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR command, int show) {
  WNDCLASSW cls;
  MSG msg;
  char exe[MAX_PATH];
  (void)previous; (void)command;
  GetModuleFileNameA(NULL, exe, sizeof exe);
  if (setup(__argc, __argv, exe)) return 2;
  memset(&cls, 0, sizeof cls); cls.lpfnWndProc = window_proc; cls.hInstance = instance;
  cls.hCursor = LoadCursor(NULL, IDC_ARROW); cls.lpszClassName = L"TeamsProbe";
  if (!RegisterClassW(&cls)) { cleanup(); return 2; }
  window = CreateWindowW(cls.lpszClassName, L"Teams Probe", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
    920, 580, NULL, NULL, instance, NULL);
  if (!window) { cleanup(); return 2; }
  SetTimer(window, 1, 30, NULL); ShowWindow(window, show);
  while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
  cleanup(); return 0;
}
#else
static void redraw(void) { char rows[8][448]; (void)screen(rows); }
int main(int argc, char **argv) {
  (void)key; /* Host build is headless; TP_TESTING supplies keyboard pushes. */
  if (setup(argc, argv, argv[0])) return 2;
  while (phase != DONE) {
    struct timespec pause = {0, 20000000}; tick(); nanosleep(&pause, NULL);
  }
  cleanup(); return 0;
}
#endif
