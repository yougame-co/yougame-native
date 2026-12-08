/* Watch Probe (agent test): a tiny original native game that proves "watch a friend's live match"
 * end to end through the YouGame desktop app. yougame.h picks the channel: the app's stdio bridge when
 * the app started the game ("app"), or the open YouGame app's local channel when the player started
 * it on their own ("self-started", YG_TRANSPORT_LOCAL); yougame_net.h runs online play over either.
 *
 *   P  Play: casual 1v1 through matchmaking (mpTicket, the queue, then the matched room).
 *      The seat that may publish (slot 0 / the host) sends a `file` stream: a YGRS header, then one
 *      YGRC chunk a second ("probe frame N, t=<s>, seat <slot>"). Both seats send a msg a second.
 *      Q (either player) or 5 minutes ends it.
 *   W  Watch: friendsLive, list up to 5 matches, watch the first (1-5 pick another).
 *   T  Cups: tournamentsMine then tournamentsList, up to 5 (1-5 pick one: tournamentsGet). In a cup,
 *      J join (with its notice version), L leave, Y play (tournamentsPlay's room, then mpTicket for
 *      it as a friends room), B back. The open cup reads again every 5 s, so the call shows by itself.
 *   V  In a match: report "I won" (the room's finish, winner = me). One report settles after the
 *      room's grace; a cup match's result then moves the bracket. Cup names, ids, rooms and refusal
 *      text stay off the log.
 *
 * Every state change goes to a log file: --log <path> (the spec passes {data}/watch_probe.log), else
 * watch_probe.log next to the program. stdout is the bridge: the game never prints to it.
 *
 *   Windows: x86_64-w64-mingw32-gcc -std=c99 -O2 -mwindows example/watch_probe.c -o watch_probe.exe \
 *              -lgdi32 -ladvapi32 -lshell32 -lole32
 *   Mac/Linux (headless, for tests): cc -std=c99 -pthread example/watch_probe.c -o watch_probe
 *     then --auto play | --auto watch[:<room>] stands in for the keys; status goes to stderr.
 * WP_SLUG and WP_VERSION (-D) must match the staging listing and its build's version, so a copy the
 * player started on its own is recognised as the listing's current build. */
#define YOUGAME_IMPLEMENTATION
#include "../yougame.h"
#define YGNET_IMPLEMENTATION
#include "../yougame_net.h"

#ifndef WP_SLUG
#define WP_SLUG "watch-probe-agent-test"
#endif
#ifndef WP_VERSION
#define WP_VERSION "1.0"
#endif

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Screen and log lines are cut to their width on purpose. */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#define PROBE_SECONDS 300
#define MAX_LIVE 5

/* ---------- state ---------- */

static ygnet *net;
static FILE *logf;
static char log_path[1024];
static unsigned long long t0;

static char status_line[256] = "Starting";
static char error_line[256] = "";
static char last_event[256] = "";

/* Play */
static long long ticket_id = -1; /* > 0 while a ticket ask is in flight or a match is on */
static char *ticket_answer;
static int queue_conn, room_conn;
static char room_code[32], me_id[64], host_id[64];
static int seat = -1, matched_slot = -1, room_records = 0, match_started = 0, peer_seen = 0;
static int publishing = 0, header_sent = 0, quitting = 0;
static unsigned long pieces_sent, msgs_sent, peer_last = 0;
static unsigned long long play_since, last_tick;

/* Watch */
static char live_rooms[MAX_LIVE][32], live_names[MAX_LIVE][64];
static int live_count = -1;
static int watch_conn;
static char watch_room[32], watch_name[160], watch_text[256];
static unsigned long watch_chunks, watch_bytes;
static ygnet_units *units;

/* Cups */
#define MAX_CUPS 5
typedef struct {
  char id[40], name[96], status[16], notice[640]; /* the recording notice runs ~300 characters */
  long players, max;
} cup_row;
static cup_row cups[MAX_CUPS], cup_list_rows[MAX_CUPS], cup_mine_rows[MAX_CUPS], cup_view;
static int cup_count = -1, cup_list_n, cup_mine_n, cup_waiting;
static int cup_screen;  /* 0 off, 1 the list, 2 one cup */
static int cup_gen;     /* bumps on each new ask: an older answer is dropped */
static int cup_loaded, cup_joined, cup_seed;
static char cup_notice_ver[72], cup_next[64], cup_room[16], cup_refusal[200];
static int cup_match;   /* room_conn is a cup's room: its code stays off the log */

static int auto_mode; /* 1 play, 2 watch */
static char auto_room[32];

static void redraw(void);
static void key(int k);
static int lines(char out[][200], int max);

static unsigned long long now_ms(void) {
#ifdef _WIN32
  return (unsigned long long)GetTickCount64();
#else
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (unsigned long long)ts.tv_sec * 1000ULL + (unsigned long long)(ts.tv_nsec / 1000000);
#endif
}

/* One log line: the file, stderr, and the window's last-event line. */
static void say(const char *fmt, ...) {
  char buf[512];
  va_list ap;
  time_t t = time(NULL);
  struct tm *tm = gmtime(&t);
  char stamp[32] = "";
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (tm) strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%SZ", tm);
  if (logf) {
    fprintf(logf, "%s +%.1fs %s\n", stamp, (double)(now_ms() - t0) / 1000.0, buf);
    fflush(logf);
  }
  fprintf(stderr, "watch_probe: %s\n", buf);
  snprintf(last_event, sizeof last_event, "%s", buf);
  redraw();
}

static void set_status(const char *fmt, ...) {
  char buf[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (strcmp(buf, status_line)) {
    snprintf(status_line, sizeof status_line, "%s", buf);
    say("STATE %s", buf);
  }
}

static void set_error(const char *code, const char *message) {
  snprintf(error_line, sizeof error_line, "%s%s%s", code, message && *message ? ": " : "", message ? message : "");
  say("ERROR %s", error_line);
}

/* ---------- small JSON helpers ---------- */

/* A top-level number field of an object (depth 1, outside strings): 1 and *out, or 0. */
static int json_top_num(const char *s, size_t n, const char *key, long *out) {
  size_t i, klen = strlen(key);
  int depth = 0, in_str = 0;
  for (i = 0; i < n; i++) {
    char c = s[i];
    if (in_str) {
      if (c == '\\') i++;
      else if (c == '"') in_str = 0;
      continue;
    }
    if (c == '{' || c == '[') depth++;
    else if (c == '}' || c == ']') depth--;
    else if (c == '"') {
      if (depth == 1 && i + klen + 2 < n && !memcmp(s + i + 1, key, klen) && s[i + 1 + klen] == '"') {
        size_t j = i + klen + 2;
        while (j < n && (s[j] == ' ' || s[j] == ':')) j++;
        if (j < n && (s[j] == '-' || (s[j] >= '0' && s[j] <= '9'))) {
          *out = strtol(s + j, NULL, 10);
          return 1;
        }
      }
      in_str = 1;
    }
  }
  return 0;
}

/* The string after `"key":"` at or after p (anywhere, not only top level), into out. */
static int json_find_str(const char *p, const char *end, const char *key, char *out, size_t cap) {
  char pat[64];
  const char *q;
  size_t i = 0;
  snprintf(pat, sizeof pat, "\"%s\":\"", key);
  q = strstr(p, pat);
  if (!q || (end && q >= end)) return 0;
  q += strlen(pat);
  while (*q && *q != '"' && i + 1 < cap) {
    if (*q == '\\' && q[1]) q++;
    out[i++] = *q++;
  }
  out[i] = 0;
  return 1;
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static size_t b64(const unsigned char *in, size_t n, char *out) {
  size_t i, o = 0;
  for (i = 0; i + 2 < n; i += 3) {
    unsigned v = (unsigned)in[i] << 16 | (unsigned)in[i + 1] << 8 | in[i + 2];
    out[o++] = B64[v >> 18 & 63], out[o++] = B64[v >> 12 & 63], out[o++] = B64[v >> 6 & 63], out[o++] = B64[v & 63];
  }
  if (i < n) {
    unsigned v = (unsigned)in[i] << 16 | (i + 1 < n ? (unsigned)in[i + 1] << 8 : 0);
    out[o++] = B64[v >> 18 & 63], out[o++] = B64[v >> 12 & 63];
    out[o++] = i + 1 < n ? B64[v >> 6 & 63] : '=';
    out[o++] = '=';
  }
  out[o] = 0;
  return o;
}

static void put32(unsigned char *p, unsigned long v) {
  p[0] = (unsigned char)(v & 255), p[1] = (unsigned char)(v >> 8 & 255), p[2] = (unsigned char)(v >> 16 & 255), p[3] = (unsigned char)(v >> 24 & 255);
}

static const char *transport_name(void) {
  switch (yg_transport_kind()) {
  case YG_TRANSPORT_STDIO: return "app";
  case YG_TRANSPORT_LOCAL: return "self-started";
  default: return "none";
  }
}

static void on_ticket(void *user, const yg_result *r);
static void on_live(void *user, const yg_result *r);

/* ---------- play ---------- */

static void send_rs(const unsigned char *unit, size_t len) {
  char *msg = (char *)malloc(len * 4 / 3 + 32);
  size_t n;
  int rc;
  if (!msg) return;
  memcpy(msg, "{\"t\":\"rs\",\"b\":\"", 15);
  n = 15;
  n += b64(unit, len, msg + n);
  memcpy(msg + n, "\"}", 3);
  rc = ygnet_send(net, room_conn, msg);
  if (rc) say("rs send refused: %s", ygnet_strerror(rc));
  free(msg);
}

static void send_header(void) {
  static const char json[] = "{\"format\":\"file\",\"name\":\"probe.txt\",\"first_frame\":0}";
  unsigned char unit[128];
  size_t jl = sizeof json - 1;
  memcpy(unit, "YGRS", 4);
  put32(unit + 4, 1);
  put32(unit + 8, (unsigned long)jl);
  memcpy(unit + 12, json, jl);
  send_rs(unit, 12 + jl);
  header_sent = 1;
  pieces_sent = 0;
  say("PUBLISH header sent (YGRS v1, probe.txt)");
}

static void send_chunk(void) {
  char text[160];
  unsigned char unit[32 + 160];
  double secs = (double)(now_ms() - play_since) / 1000.0;
  int tl = snprintf(text, sizeof text, "probe frame %lu, t=%.0f, seat %d", pieces_sent, secs, seat >= 0 ? seat : matched_slot);
  memcpy(unit, "YGRC", 4);
  put32(unit + 4, pieces_sent); /* piece number, following on */
  put32(unit + 8, 1);
  put32(unit + 12, 0);
  put32(unit + 16, 0);
  put32(unit + 20, (unsigned long)tl);
  memset(unit + 24, 0, 8);
  memcpy(unit + 32, text, (size_t)tl);
  send_rs(unit, 32 + (size_t)tl);
  pieces_sent++;
  if (pieces_sent <= 3 || pieces_sent % 10 == 0) say("PUBLISH chunk %lu: %s", pieces_sent - 1, text);
}

static void decide_publisher(void) {
  int may = seat == 0 || (seat < 0 && matched_slot == 0) || (me_id[0] && !strcmp(me_id, host_id));
  if (may != publishing) {
    publishing = may;
    say("publisher: %s (seat %d, matched slot %d, %s)", may ? "YES, this seat streams" : "no, the other seat streams", seat, matched_slot,
        me_id[0] && !strcmp(me_id, host_id) ? "host" : "not host");
  }
}

static void play_reset(void) {
  error_line[0] = 0;
  room_code[0] = me_id[0] = host_id[0] = 0;
  seat = matched_slot = -1;
  room_records = match_started = peer_seen = publishing = header_sent = quitting = 0;
  pieces_sent = msgs_sent = peer_last = 0;
  play_since = now_ms(); /* each match's own 5 minutes: a cup room opens before its welcome */
}

static void play_start(void) {
  if (ticket_id >= 0 || queue_conn > 0 || room_conn > 0) {
    say("already playing");
    return;
  }
  if (ygnet_status(net) != 1) {
    set_error("no_broker", ygnet_status(net) == 0 ? "no hello answer yet: start the game from the YouGame app" : "this run has no YouGame network");
    return;
  }
  play_reset();
  cup_match = 0;
  ticket_id = yg_call("mpTicket", "{\"players\":2}", 0, on_ticket, NULL);
  if (ticket_id <= 0) {
    set_error("mpTicket", "the call was not made");
    ticket_id = -1;
    return;
  }
  set_status("Play: asking for a match ticket");
}

static void play_quit(const char *why) {
  if (room_conn > 0) {
    if (!quitting) ygnet_send(net, room_conn, "{\"t\":\"msg\",\"d\":{\"quit\":1}}");
    quitting = 1;
    say("ending the match: %s", why);
    ygnet_close(net, room_conn, 1000, why);
  } else if (queue_conn > 0) {
    say("leaving the queue: %s", why);
    ygnet_close(net, queue_conn, 1000, why);
  }
}

static void play_tick(void) {
  char msg[96];
  if (room_conn <= 0 || quitting) return;
  if (now_ms() - play_since > PROBE_SECONDS * 1000ULL) {
    play_quit("5 minutes up");
    return;
  }
  snprintf(msg, sizeof msg, "{\"t\":\"msg\",\"d\":{\"probe\":%lu}}", msgs_sent);
  if (!ygnet_send(net, room_conn, msg)) msgs_sent++;
  /* Stream once the match is on, or once the peer is clearly there (its own msgs). */
  if (publishing && (match_started || peer_seen)) {
    if (!header_sent) send_header();
    send_chunk();
  }
}

/* V: the room's finish with me as the winner (sdk.js room.finish, as completeMatch sends it). */
static void report_win(void) {
  char msg[160], q[96];
  if (room_conn <= 0 || quitting || !me_id[0]) {
    say("V: not in a match");
    return;
  }
  ygnet_json_quote(q, sizeof q, me_id, strlen(me_id));
  snprintf(msg, sizeof msg, "{\"t\":\"finish\",\"winner\":%s}", q);
  if (ygnet_send(net, room_conn, msg)) say("V: report not sent");
  else say("REPORT sent: I won");
}

/* ---------- watch ---------- */

static void watch_room_code(const char *room) {
  int c;
  if (watch_conn > 0) {
    ygnet_close(net, watch_conn, 1000, "switch");
    watch_conn = 0;
  }
  snprintf(watch_room, sizeof watch_room, "%s", room);
  watch_name[0] = watch_text[0] = 0;
  watch_chunks = watch_bytes = 0;
  ygnet_units_reset(units);
  error_line[0] = 0;
  c = ygnet_watch(net, room);
  if (c < 0) {
    set_error("watch", ygnet_strerror(c));
    return;
  }
  watch_conn = c;
  set_status("Watch: asking to watch %s", room);
}

static void watch_list(void) {
  if (ygnet_status(net) != 1) {
    set_error("no_broker", "start the game from the YouGame app");
    return;
  }
  live_count = -1;
  yg_call("friendsLive", NULL, 0, on_live, NULL);
  set_status("Watch: asking for friends' live matches");
}

static void on_live(void *user, const yg_result *r) {
  const char *p = r->result_json;
  (void)user;
  live_count = 0;
  if (!r->ok) {
    set_error(r->code && *r->code ? r->code : "friendsLive", r->error && *r->error ? r->error : "refused");
    set_status("Watch: friendsLive refused (press W to try again)");
    return;
  }
  while (live_count < MAX_LIVE && (p = strstr(p, "\"room\":\"")) != NULL) {
    const char *next = strstr(p + 8, "\"room\":\"");
    json_find_str(p, NULL, "room", live_rooms[live_count], sizeof live_rooms[0]);
    if (!json_find_str(p, next, "username", live_names[live_count], sizeof live_names[0])) strcpy(live_names[live_count], "?");
    say("live match %d: room %s, friend %s", live_count + 1, live_rooms[live_count], live_names[live_count]);
    live_count++;
    p += 8;
  }
  if (!live_count) {
    set_status("Watch: no friend's match is live (press W to look again)");
    return;
  }
  if (auto_room[0]) watch_room_code(auto_room);
  else watch_room_code(live_rooms[0]);
}

static void on_watch(void *user, int conn, int event, const unsigned char *bytes, size_t len) {
  ygnet_unit u;
  int rc;
  (void)user;
  if (conn != watch_conn) return;
  if (event == YGNET_WATCH_RESET) {
    ygnet_units_reset(units);
    say("WATCH RESET (a new segment)");
    return;
  }
  if (event == YGNET_WATCH_END) {
    say("WATCH END (the stream is over)");
    set_status("Watch: stream ended (%lu chunks)", watch_chunks);
    return;
  }
  watch_bytes += (unsigned long)len;
  rc = ygnet_units_feed(units, bytes, len);
  if (rc) {
    set_error("units_feed", ygnet_strerror(rc));
    return;
  }
  while ((rc = ygnet_units_next(units, &u)) == 1) {
    if (u.kind == YGNET_UNIT_HEADER) {
      char name[129] = "";
      ygnet_json_str((const char *)u.data, u.len, "name", name, sizeof name);
      snprintf(watch_name, sizeof watch_name, "%s", name[0] ? name : "(no name)");
      say("WATCH header: %.*s", (int)(u.len > 200 ? 200 : u.len), (const char *)u.data);
    } else {
      size_t n = u.len < sizeof watch_text - 1 ? u.len : sizeof watch_text - 1;
      memcpy(watch_text, u.data, n);
      watch_text[n] = 0;
      watch_chunks++;
      if (watch_chunks <= 3 || watch_chunks % 10 == 0) say("WATCH chunk %lu (piece %lu): %s", watch_chunks, u.first_frame, watch_text);
    }
  }
  if (rc) set_error("units_next", ygnet_strerror(rc));
  set_status("Watching %s", watch_room);
}

/* ---------- cups ---------- */

#define GEN ((void *)(intptr_t)cup_gen)
#define STALE(user) ((int)(intptr_t)(user) != cup_gen)

static const char *at(char *buf, size_t cap, const char *base, const char *key) {
  if (base[0]) snprintf(buf, cap, "%s.%s", base, key);
  else snprintf(buf, cap, "%s", key);
  return buf;
}

/* One cup from a list card ("players" a count) or a get answer ("players" an array). */
static void cup_read(const char *json, const char *base, cup_row *c) {
  char p[64];
  double d;
  long n;
  memset(c, 0, sizeof *c);
  yg_json_string(json, at(p, sizeof p, base, "id"), c->id, sizeof c->id);
  yg_json_string(json, at(p, sizeof p, base, "name"), c->name, sizeof c->name);
  yg_json_string(json, at(p, sizeof p, base, "status"), c->status, sizeof c->status);
  yg_json_string(json, at(p, sizeof p, base, "notice.text"), c->notice, sizeof c->notice);
  if (yg_json_number(json, at(p, sizeof p, base, "players"), &d)) c->players = (long)d;
  else if ((n = yg_json_count(json, p)) >= 0) c->players = n;
  if (yg_json_number(json, at(p, sizeof p, base, "max"), &d)) c->max = (long)d;
}

/* A refusal: its text on screen as it came, only the call's type (and a plain code) in the log. */
static void cup_refused(const yg_result *r) {
  const char *c = r->code ? r->code : "";
  size_t i, n = strlen(c);
  int plain = n > 0 && n < 32;
  for (i = 0; plain && i < n; i++) plain = (c[i] >= 'a' && c[i] <= 'z') || (c[i] >= 'A' && c[i] <= 'Z') || c[i] == '_';
  snprintf(cup_refusal, sizeof cup_refusal, "%s", r->error && *r->error ? r->error : n ? c : "refused");
  say("CUP %s refused%s%s", r->type ? r->type : "call", plain ? " " : "", plain ? c : "");
}

static void cup_rows(const yg_result *r, cup_row *rows, int *count) {
  char base[16];
  long i, n = yg_json_count(r->result_json, "cups");
  *count = 0;
  for (i = 0; i < n && *count < MAX_CUPS; i++) {
    snprintf(base, sizeof base, "cups.%ld", i);
    cup_read(r->result_json, base, &rows[*count]);
    if (rows[*count].id[0]) (*count)++;
  }
}

/* Both answers in: the player's own cups first, then the rest, each once, at most 5. */
static void cup_merge(void) {
  int i, j, k;
  if (--cup_waiting > 0) return;
  cup_count = 0;
  for (k = 0; k < 2; k++) {
    const cup_row *src = k ? cup_list_rows : cup_mine_rows;
    int n = k ? cup_list_n : cup_mine_n;
    for (i = 0; i < n && cup_count < MAX_CUPS; i++) {
      for (j = 0; j < cup_count && strcmp(cups[j].id, src[i].id); j++) {}
      if (j == cup_count) cups[cup_count++] = src[i];
    }
  }
  set_status("Cups: %d", cup_count);
}

static void on_cup_list(void *user, const yg_result *r) {
  if (STALE(user)) return;
  if (r->ok) cup_rows(r, cup_list_rows, &cup_list_n);
  else cup_refused(r);
  cup_merge();
}

static void on_cup_mine(void *user, const yg_result *r) {
  if (STALE(user)) return;
  if (r->ok) cup_rows(r, cup_mine_rows, &cup_mine_n);
  else if (!r->code || strcmp(r->code, "sign_in")) cup_refused(r); /* signed out: the list alone */
  cup_merge();
}

static void cups_open(void) {
  cup_gen++;
  cup_screen = 1;
  cup_count = -1;
  cup_list_n = cup_mine_n = 0;
  cup_waiting = 2;
  cup_refusal[0] = 0;
  yg_call("tournamentsMine", NULL, 0, on_cup_mine, GEN);
  yg_call("tournamentsList", NULL, 0, on_cup_list, GEN);
  set_status("Cups: loading");
}

/* {"cup":"<id>"} plus, for join, the notice version get handed over. */
static void cup_body(char *out, size_t cap, int with_notice) {
  char id[256], ver[448];
  ygnet_json_quote(id, sizeof id, cup_view.id, strlen(cup_view.id));
  ygnet_json_quote(ver, sizeof ver, cup_notice_ver, strlen(cup_notice_ver));
  if (with_notice && cup_notice_ver[0]) snprintf(out, cap, "{\"cup\":%s,\"notice\":%s}", id, ver);
  else snprintf(out, cap, "{\"cup\":%s}", id);
}

static void on_cup_get(void *user, const yg_result *r) {
  const char *j = r->result_json;
  char p[48];
  double d;
  long i, n;
  int b;
  if (STALE(user)) return;
  if (!r->ok) {
    cup_refused(r);
    return;
  }
  cup_read(j, "", &cup_view);
  cup_loaded = 1;
  cup_joined = yg_json_bool(j, "you.joined", &b) && b;
  cup_seed = -1;
  n = yg_json_count(j, "players");
  for (i = 0; i < n; i++) {
    snprintf(p, sizeof p, "players.%ld.you", i);
    if (!yg_json_bool(j, p, &b) || !b) continue;
    snprintf(p, sizeof p, "players.%ld.seed", i);
    cup_seed = yg_json_number(j, p, &d) ? (int)d : 0;
  }
  {
    char was[sizeof cup_next];
    snprintf(was, sizeof was, "%s", cup_next);
    cup_notice_ver[0] = cup_next[0] = 0;
    yg_json_string(j, "notice.version", cup_notice_ver, sizeof cup_notice_ver);
    if (yg_json_number(j, "you.next.round", &d)) {
      char st[16] = "";
      yg_json_string(j, "you.next.status", st, sizeof st);
      snprintf(cup_next, sizeof cup_next, "round %d, %s", (int)d, st);
    }
    /* round and status only: fixed words, never the cup's own text */
    if (strcmp(was, cup_next)) say("CUP your match: %s", cup_next[0] ? cup_next : "none");
  }
  set_status("Cup: %s", cup_joined ? "in" : "not in");
}

static void cup_get(void) {
  char body[768];
  cup_gen++;
  cup_body(body, sizeof body, 0);
  yg_call("tournamentsGet", body, 0, on_cup_get, GEN);
}

/* The open cup again (every 5 s from tick): the same ask, so a join or leave answer on its way still lands. */
static void cup_refresh(void) {
  char body[768];
  cup_body(body, sizeof body, 0);
  yg_call("tournamentsGet", body, 0, on_cup_get, GEN);
}

static void cup_pick(int i) {
  cup_view = cups[i];
  cup_screen = 2;
  cup_loaded = cup_joined = 0;
  cup_seed = -1;
  cup_notice_ver[0] = cup_next[0] = cup_room[0] = cup_refusal[0] = 0;
  say("CUP pick %d", i + 1);
  cup_get();
}

/* join and leave: the cup again after either. */
static void on_cup_done(void *user, const yg_result *r) {
  if (STALE(user)) return;
  if (!r->ok) {
    cup_refused(r);
    return;
  }
  say("CUP %s ok", r->type ? r->type : "call");
  cup_get();
}

static void cup_ask(const char *type) {
  char body[768];
  cup_refusal[0] = 0;
  cup_body(body, sizeof body, !strcmp(type, "tournamentsJoin"));
  yg_call(type, body, 0, on_cup_done, GEN);
}

static void on_cup_ticket(void *user, const yg_result *r) {
  ygnet_open_opts o;
  int c;
  (void)user;
  if (!r->ok) {
    cup_refused(r);
    ticket_id = -1;
    set_status("Cup: no ticket");
    return;
  }
  memset(&o, 0, sizeof o);
  o.room = cup_room;
  c = ygnet_open(net, r->result_json, &o);
  if (c < 0) {
    snprintf(cup_refusal, sizeof cup_refusal, "%s", ygnet_strerror(c));
    say("CUP room open refused");
    ticket_id = -1;
    return;
  }
  room_conn = c;
  snprintf(room_code, sizeof room_code, "%s", cup_room);
  set_status("Cup: joining the match room");
}

/* tournamentsPlay names the room of my live match; the match is that room, asked as a friends room. */
static void on_cup_play(void *user, const yg_result *r) {
  char body[160], q[48];
  if (STALE(user)) return;
  if (!r->ok) {
    cup_refused(r);
    return;
  }
  cup_room[0] = 0;
  yg_json_string(r->result_json, "room", cup_room, sizeof cup_room);
  {
    /* The app's room format, [a-z0-9]{6,12}: anything else never reaches the ticket (or the quote). */
    size_t i, n = strlen(cup_room);
    int ok = n >= 6 && n <= 12;
    for (i = 0; ok && i < n; i++) ok = (cup_room[i] >= 'a' && cup_room[i] <= 'z') || (cup_room[i] >= '0' && cup_room[i] <= '9');
    if (!ok) cup_room[0] = 0;
  }
  if (!cup_room[0]) {
    snprintf(cup_refusal, sizeof cup_refusal, "No room in the answer");
    say("CUP play answer had no room");
    return;
  }
  if (ticket_id >= 0 || queue_conn > 0 || room_conn > 0) {
    snprintf(cup_refusal, sizeof cup_refusal, "Already playing: Q first");
    return;
  }
  if (ygnet_status(net) != 1) {
    snprintf(cup_refusal, sizeof cup_refusal, "No YouGame network for this run");
    return;
  }
  play_reset();
  cup_match = 1;
  ygnet_json_quote(q, sizeof q, cup_room, strlen(cup_room));
  snprintf(body, sizeof body, "{\"room\":%s,\"queue\":\"friends\",\"players\":2,\"links_flag\":1}", q);
  ticket_id = yg_call("mpTicket", body, 0, on_cup_ticket, NULL);
  if (ticket_id <= 0) ticket_id = -1;
  say("CUP play: asking for the match ticket");
}

static void cup_play(void) {
  char body[768];
  cup_refusal[0] = 0;
  cup_body(body, sizeof body, 0);
  yg_call("tournamentsPlay", body, 0, on_cup_play, GEN);
}

static void cup_back(void) {
  cup_gen++; /* drops an answer still on its way */
  cup_refusal[0] = 0;
  if (cup_screen == 2) {
    cup_screen = 1;
    set_status("Cups: %d", cup_count < 0 ? 0 : cup_count);
  } else {
    cup_screen = 0;
    set_status("Ready (%s): P to play, W to watch a friend", transport_name());
  }
}

/* ---------- ygnet callbacks ---------- */

static void on_open(void *user, int conn) {
  (void)user;
  if (conn == queue_conn) set_status("Play: in the queue, searching for an opponent");
  else if (conn == room_conn) set_status("Play: in room %s", cup_match ? "(cup)" : room_code);
  else if (conn == watch_conn) set_status("Watching %s (waiting for bytes)", watch_room);
}

static void on_message(void *user, int conn, const char *data, size_t len) {
  char t[32] = "", room[32] = "", buf[64];
  long v;
  (void)user;
  ygnet_json_str(data, len, "t", t, sizeof t);
  if (conn == queue_conn) {
    if (!strcmp(t, "matched") && ygnet_json_str(data, len, "room", room, sizeof room) > 0) {
      ygnet_open_opts o;
      int c;
      if (json_top_num(data, len, "slot", &v)) matched_slot = (int)v;
      snprintf(room_code, sizeof room_code, "%s", room);
      say("MATCHED room %s slot %d", room, matched_slot);
      memset(&o, 0, sizeof o);
      o.room = room;
      c = ygnet_open(net, ticket_answer, &o);
      if (c < 0) set_error("open_room", ygnet_strerror(c));
      else room_conn = c;
      /* The server closes the queue right after; close our side too. */
      ygnet_close(net, conn, 1000, "matched");
    } else if (t[0]) {
      say("queue: %s", t);
    }
    return;
  }
  if (conn == room_conn) {
    if (!strcmp(t, "welcome")) {
      ygnet_json_str(data, len, "me", me_id, sizeof me_id);
      ygnet_json_str(data, len, "host", host_id, sizeof host_id);
      if (json_top_num(data, len, "seat", &v)) seat = (int)v;
      room_records = strstr(data, "\"mr\":1") != NULL;
      say("WELCOME room %s, seat %d, %s, room records: %s", cup_match ? "(cup)" : room_code, seat, strcmp(me_id, host_id) ? "not host" : "host",
          room_records ? "yes (mr 1)" : "NO (no mr: nothing will stream)");
      decide_publisher();
      ygnet_send(net, room_conn, "{\"t\":\"ready\"}");
      play_since = now_ms();
    } else if (!strcmp(t, "start")) {
      if (ygnet_json_str(data, len, "host", buf, sizeof buf) > 0) snprintf(host_id, sizeof host_id, "%s", buf);
      if (!match_started) say("MATCH START");
      match_started = 1;
      decide_publisher();
    } else if (!strcmp(t, "msg")) {
      const char *p = strstr(data, "\"probe\":");
      if (strstr(data, "\"quit\":1")) {
        say("the other player pressed Q");
        play_quit("opponent quit");
        return;
      }
      if (p) peer_last = strtoul(p + 8, NULL, 10);
      if (!peer_seen) say("peer is live (first msg)");
      peer_seen = 1;
    } else if (!strcmp(t, "join") || !strcmp(t, "left") || !strcmp(t, "leave") || !strcmp(t, "result") || !strcmp(t, "away")) {
      if (ygnet_json_str(data, len, "host", buf, sizeof buf) > 0) {
        snprintf(host_id, sizeof host_id, "%s", buf);
        decide_publisher();
      }
      say("room: %s", t);
      /* A cup match is one match: its result ends it here (a friends room otherwise stays for a rematch). */
      if (cup_match && !strcmp(t, "result")) play_quit("cup match result");
    } else if (!strcmp(t, "error") || !strcmp(t, "refuse")) {
      char m[160] = "", c[64] = "";
      ygnet_json_str(data, len, "message", m, sizeof m);
      ygnet_json_str(data, len, "code", c, sizeof c);
      set_error(c[0] ? c : t, m);
    }
    return;
  }
  if (conn == watch_conn) say("watch frame: %.*s", (int)(len > 120 ? 120 : len), data);
}

static void on_error(void *user, int conn, const char *code, const char *message) {
  (void)user;
  say("on_error conn %d", conn);
  set_error(code, message);
}

static void on_close(void *user, int conn, int code, const char *reason) {
  (void)user;
  say("CLOSE conn %d code %d %s", conn, code, reason ? reason : "");
  if (conn == queue_conn) {
    queue_conn = 0;
    if (room_conn <= 0) {
      set_status("Play: queue closed (press P to try again)");
      ticket_id = -1;
    }
  } else if (conn == room_conn) {
    room_conn = 0;
    ticket_id = -1;
    set_status("Play: match over (%lu chunks published; press P to play again)", pieces_sent);
  } else if (conn == watch_conn) {
    watch_conn = 0;
    set_status("Watch: closed after %lu chunks (press W to look again)", watch_chunks);
  }
}

static void on_ticket(void *user, const yg_result *r) {
  (void)user;
  if (!r->ok) {
    set_error(r->code && *r->code ? r->code : "mpTicket", r->error && *r->error ? r->error : "refused");
    ticket_id = -1;
    set_status("Play: no ticket (press P to try again)");
    return;
  }
  free(ticket_answer);
  ticket_answer = (char *)malloc(strlen(r->result_json) + 1);
  if (!ticket_answer) return;
  strcpy(ticket_answer, r->result_json);
  queue_conn = ygnet_open(net, ticket_answer, NULL);
  if (queue_conn < 0) {
    set_error("open_queue", ygnet_strerror(queue_conn));
    queue_conn = 0;
    ticket_id = -1;
  } else {
    set_status("Play: ticket ok, joining the queue");
  }
}

/* yougame.h owns hello and the channel: its hello result, and every line that isn't its own, go to ygnet. */
static void ready_net(void *user) {
  const char *h = yg_hello_json();
  (void)user;
  ygnet_hello_result(net, h, strlen(h));
}
static void line_net(void *user, const char *line, size_t len) {
  char *copy = (char *)malloc(len + 1);
  (void)user;
  if (!copy) return;
  memcpy(copy, line, len);
  copy[len] = 0;
  ygnet_dispatch(net, copy, len);
  free(copy);
}
/* A test harness's key press and screen read (the app never sends these push types):
 * {"type":"probeKey","key":"P"}, and {"type":"probeScreen"}, answered with a probeScreen call {rows}. */
static void on_push(void *user, const char *type, const char *json) {
  const char *k;
  (void)user;
  if (!strcmp(type, "probeScreen")) {
    static char body[24 * 1300 + 16];
    char ls[24][200], q[1300];
    int n = lines(ls, 24), i;
    size_t len = 9;
    memcpy(body, "{\"rows\":[", 10);
    for (i = 0; i < n; i++) {
      size_t ql = ygnet_json_quote(q, sizeof q, ls[i], strlen(ls[i]));
      if (ql >= sizeof q) continue;
      if (i) body[len++] = ',';
      memcpy(body + len, q, ql);
      len += ql;
    }
    memcpy(body + len, "]}", 3);
    yg_call("probeScreen", body, 0, NULL, NULL);
    return;
  }
  if (strcmp(type, "probeKey") || !(k = strstr(json, "\"key\":\""))) return;
  key((unsigned char)k[7]);
}
static void yg_log(void *user, int level, const char *message) {
  (void)user;
  say("yougame.h%s: %s", level == YG_LOG_WARN ? " WARN" : "", message);
}
static int net_write(void *user, const char *line, size_t len) {
  (void)user;
  return yg_write_line(line, len) ? 1 : 0;
}
static long long net_id(void *user) {
  (void)user;
  return yg_next_id();
}

static ygnet *make_net(void) {
  ygnet_config cfg;
  memset(&cfg, 0, sizeof cfg);
  cfg.write = net_write;
  cfg.next_id = net_id;
  cfg.on_open = on_open;
  cfg.on_message = on_message;
  cfg.on_error = on_error;
  cfg.on_close = on_close;
  cfg.on_watch = on_watch;
  return ygnet_create(&cfg);
}

/* ---------- keys and the loop ---------- */

static void key(int k) {
  if (k >= 'a' && k <= 'z') k -= 32;
  if (k == 'P') play_start();
  else if (k == 'W') {
    cup_screen = 0;
    watch_list();
  } else if (k == 'Q') play_quit("Q pressed");
  else if (k == 'V') report_win();
  else if (k == 'T') cups_open();
  else if (k == 'B' && cup_screen) cup_back();
  else if (k == 'J' && cup_screen == 2) cup_ask("tournamentsJoin");
  else if (k == 'L' && cup_screen == 2) cup_ask("tournamentsLeave");
  else if (k == 'Y' && cup_screen == 2) cup_play();
  else if (k >= '1' && k <= '5' && cup_screen) {
    if (cup_screen == 1 && cup_count > k - '1') cup_pick(k - '1');
  } else if (k >= '1' && k <= '5' && live_count > k - '1') watch_room_code(live_rooms[k - '1']);
}

static int hello_seen = 0, was_connected = 0;
static unsigned long long cup_polled;
static void tick(void) {
  unsigned long long now = now_ms();
  int st, connected;
  yg_update();
  connected = yg_connected();
  if (connected && !was_connected) say("YouGame connected (%s)", transport_name());
  if (!connected && was_connected) {
    /* The app went away (or closed the channel): every connection ends; a new client for the next one. */
    say("YouGame disconnected (%s)", transport_name());
    ygnet_eof(net);
    ygnet_destroy(net);
    net = make_net();
    hello_seen = 0;
    queue_conn = room_conn = watch_conn = 0;
    ticket_id = -1;
  }
  was_connected = connected;
  st = ygnet_status(net);
  if (st == 0 && !hello_seen) {
    if (yg_transport_kind() == YG_TRANSPORT_LOCAL && !connected) set_status("Self-started: waiting for the YouGame Staging app (open it and sign in)");
    else if (yg_transport_kind() == YG_TRANSPORT_NONE) set_status("No YouGame: start this from the YouGame app, or open the app first");
  }
  if (st != 0 && !hello_seen) {
    hello_seen = 1;
    if (st == 1) set_status("Ready (%s): P to play, W to watch a friend", transport_name());
    else set_status("Offline (%s): no YouGame network for this run (%s)", transport_name(), ygnet_strerror(st));
    if (st == 1 && auto_mode == 1) play_start();
    if (st == 1 && auto_mode == 2) {
      if (auto_room[0]) watch_room_code(auto_room);
      else watch_list();
    }
  }
  if (now - last_tick >= 1000) {
    last_tick = now;
    play_tick();
    if (cup_screen == 2 && room_conn <= 0 && ticket_id < 0 && now - cup_polled >= 5000) {
      cup_polled = now;
      cup_refresh();
    }
    redraw();
  }
}

static void open_log(const char *given, const char *exe) {
  if (given) snprintf(log_path, sizeof log_path, "%s", given);
  else {
    const char *slash = strrchr(exe, '/'), *bs = strrchr(exe, '\\');
    size_t dir = slash || bs ? (size_t)((bs > slash ? bs : slash) - exe + 1) : 0;
    snprintf(log_path, sizeof log_path, "%.*swatch_probe.log", (int)dir, exe);
  }
  logf = fopen(log_path, "a");
  if (!logf && given) {
    open_log(NULL, exe);
    return;
  }
  if (!logf) snprintf(log_path, sizeof log_path, "(no log file)");
}

static int setup(int argc, char **argv, const char *exe) {
  yg_config game;
  const char *logarg = NULL;
  int i;
  for (i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--log") && i + 1 < argc) logarg = argv[++i];
    else if (!strcmp(argv[i], "--auto") && i + 1 < argc) {
      const char *a = argv[++i];
      if (!strcmp(a, "play")) auto_mode = 1;
      else if (!strncmp(a, "watch", 5)) {
        auto_mode = 2;
        if (a[5] == ':') snprintf(auto_room, sizeof auto_room, "%s", a + 6);
      }
    }
  }
  t0 = now_ms();
  open_log(logarg, exe);
  say("Watch Probe (agent test) %s started; slug %s; log %s", WP_VERSION, WP_SLUG, log_path);
  net = make_net();
  units = ygnet_units_create();
  if (!net || !units) return 1;
  memset(&game, 0, sizeof game);
  game.game_slug = WP_SLUG;
  game.game_version = WP_VERSION;
  game.engine = "watch-probe";
  game.staging = 1; /* a self-started copy looks for the YouGame Staging app; an app-started one uses its app */
  game.log = yg_log;
  game.on_ready = ready_net;
  game.on_player = ready_net;
  game.on_line = line_net;
  game.on_push = on_push;
  if (yg_init(&game)) return 1;
  say("transport: %s", transport_name());
  set_status("Connecting to YouGame (%s)", transport_name());
  return 0;
}

/* A long line (a cup's notice) on as many lines as it needs, broken at spaces. */
static void wrapped(char out[][200], int *n, int max, const char *indent, const char *text) {
  const int width = 72;
  size_t il = strlen(indent);
  while (*text && *n < max - 3) {
    size_t len = strlen(text), cut = len;
    if ((int)(len + il) > width) {
      cut = (size_t)width - il;
      while (cut > 0 && text[cut] != ' ') cut--;
      if (!cut) cut = (size_t)width - il;
    }
    snprintf(out[(*n)++], 200, "%s%.*s", indent, (int)cut, text);
    text += cut;
    while (*text == ' ') text++;
  }
}

static int lines(char out[][200], int max) {
  int n = 0, i;
  snprintf(out[n++], 200, "Watch Probe (agent test) [%s]   P play  W watch  T cups  1-5 pick  Q quit", transport_name());
  snprintf(out[n++], 200, "%s", status_line);
  if (error_line[0]) snprintf(out[n++], 200, "Error: %s", error_line);
  if (room_conn > 0 || pieces_sent) {
    snprintf(out[n++], 200, "Room %s  seat %d  records %s  started %s", room_code[0] ? room_code : "-", seat >= 0 ? seat : matched_slot, room_records ? "yes" : "no",
             match_started ? "yes" : "no");
    snprintf(out[n++], 200, "Publishing: %s   chunks sent %lu   my msgs %lu   peer msg #%lu", publishing ? "YES" : "no (other seat)", pieces_sent, msgs_sent, peer_last);
  }
  if (cup_screen == 1) {
    if (cup_count < 0) snprintf(out[n++], 200, "Cups: loading");
    else if (!cup_count) snprintf(out[n++], 200, "No cups");
    for (i = 0; i < cup_count && n < max - 5; i++) {
      snprintf(out[n++], 200, "%d  %s  %s  %ld/%ld", i + 1, cups[i].name, cups[i].status, cups[i].players, cups[i].max);
      if (cups[i].notice[0]) wrapped(out, &n, max, "   ", cups[i].notice);
    }
    if (cup_refusal[0]) snprintf(out[n++], 200, "%s", cup_refusal);
    snprintf(out[n++], 200, "1-5 pick  B back");
  } else if (cup_screen == 2) {
    snprintf(out[n++], 200, "%s  %s  %ld/%ld", cup_view.name, cup_view.status[0] ? cup_view.status : "-", cup_view.players, cup_view.max);
    if (cup_view.notice[0]) wrapped(out, &n, max, "", cup_view.notice);
    if (cup_loaded) {
      if (cup_joined && cup_seed > 0) snprintf(out[n++], 200, "You: in, seed %d", cup_seed);
      else snprintf(out[n++], 200, "You: %s", cup_joined ? "in" : "not in");
    }
    if (cup_next[0]) snprintf(out[n++], 200, "Your match: %s", cup_next);
    if (cup_room[0]) snprintf(out[n++], 200, "Room: %s", cup_room);
    if (cup_refusal[0]) snprintf(out[n++], 200, "%s", cup_refusal);
    snprintf(out[n++], 200, "J join  L leave  Y play  V I won  B back");
  }
  if (watch_room[0] && !cup_screen) {
    snprintf(out[n++], 200, "Watching %s   header: %s", watch_room, watch_name[0] ? watch_name : "(none yet)");
    snprintf(out[n++], 200, "Chunks received: %lu  (%lu bytes)", watch_chunks, watch_bytes);
    snprintf(out[n++], 200, "Latest: %s", watch_text[0] ? watch_text : "(nothing yet)");
  }
  for (i = 0; !cup_screen && i < live_count && n < max - 2; i++) snprintf(out[n++], 200, "  %d) %s  (friend %s)", i + 1, live_rooms[i], live_names[i]);
  if (n < max) snprintf(out[n++], 200, "Last: %s", last_event);
  if (n < max) snprintf(out[n++], 200, "Log: %s", log_path);
  return n;
}

#ifdef _WIN32
/* ---------- Windows: a GDI window; stdin polled with PeekNamedPipe on the window's timer ---------- */

static HWND wnd;
static HFONT font_big, font_small;
static void redraw(void) {
  if (wnd) InvalidateRect(wnd, NULL, TRUE);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
  case WM_TIMER:
    tick();
    return 0;
  case WM_KEYDOWN:
    key((int)w);
    return 0;
  case WM_PAINT: {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    char ls[24][200];
    int n = lines(ls, 24), i, y = 16;
    SetBkMode(dc, TRANSPARENT);
    for (i = 0; i < n; i++) {
      SelectObject(dc, i < 2 ? font_big : font_small);
      SetTextColor(dc, i == 1 ? RGB(40, 200, 120) : (!strncmp(ls[i], "Error", 5) ? RGB(255, 90, 90) : RGB(230, 230, 240)));
      TextOutA(dc, 20, y, ls[i], (int)strlen(ls[i]));
      y += i < 2 ? 40 : 30;
    }
    EndPaint(h, &ps);
    return 0;
  }
  case WM_DESTROY:
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProcA(h, m, w, l);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show) {
  WNDCLASSA wc;
  MSG msg;
  char exe[MAX_PATH];
  (void)prev, (void)cmd;
  GetModuleFileNameA(NULL, exe, sizeof exe);
  memset(&wc, 0, sizeof wc);
  wc.lpfnWndProc = wndproc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursor(NULL, IDC_ARROW);
  wc.hbrBackground = CreateSolidBrush(RGB(24, 22, 40));
  wc.lpszClassName = "WatchProbe";
  RegisterClassA(&wc);
  font_big = CreateFontA(30, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
  font_small = CreateFontA(22, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Consolas");
  wnd = CreateWindowA("WatchProbe", "Watch Probe (agent test)", WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, 1100, 760, NULL, NULL, inst, NULL);
  if (setup(__argc, __argv, exe)) return 2;
  SetTimer(wnd, 1, 30, NULL);
  ShowWindow(wnd, show);
  while (GetMessageA(&msg, NULL, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
  play_quit("window closed");
  yg_shutdown();
  ygnet_eof(net);
  ygnet_destroy(net);
  ygnet_units_destroy(units);
  return 0;
}

#else
/* ---------- Mac/Linux: headless, for tests (--auto stands in for the keys) ---------- */

static void redraw(void) {}

int main(int argc, char **argv) {
  int seen = 0;
  if (setup(argc, argv, argv[0])) return 2;
  for (;;) {
    struct timespec pause = {0, 20000000};
    tick();
    if (yg_connected()) seen = 1;
    /* An app-started copy ends with its stdin. */
    if (seen && !yg_connected() && yg_transport_kind() == YG_TRANSPORT_STDIO) break;
    nanosleep(&pause, NULL);
  }
  say("stdin closed");
  cup_screen = 0; /* cup names, notices, rooms and refusals stay off stderr (the app keeps its tail in diagnostics) */
  {
    char ls[24][200];
    int n = lines(ls, 24), i;
    for (i = 0; i < n; i++) fprintf(stderr, "screen: %s\n", ls[i]);
  }
  yg_shutdown();
  ygnet_eof(net);
  ygnet_destroy(net);
  ygnet_units_destroy(units);
  return 0;
}
#endif
