/* Tests for yougame.h, on macOS or Linux:
 *
 *   clang -std=c99 -Wall -Wextra -Wpedantic -pthread tests/yougame_test.c -o yougame_test
 *   ./yougame_test <an empty folder to work in>
 *
 * The implementation is included here, so the tests reach its internals. Everything prints to
 * stderr: stdout is the YouGame channel during the stdio tests. The Windows named pipe is not run
 * here; it only gets a compile check (see README). */
#define YOUGAME_IMPLEMENTATION
#define YOUGAME_TESTING
#include "../yougame.h"
#if YG_SIGNED_IN_AUTO_HELLO != 1
#error The local client must advertise automatic signedIn refresh
#endif
#include <signal.h>
#include <sys/ioctl.h>

static int checks, failures;

#define CHECK(cond)                                                                      \
  do {                                                                                   \
    ++checks;                                                                            \
    if (!(cond)) {                                                                       \
      ++failures;                                                                        \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                    \
    }                                                                                    \
  } while (0)

#define CHECK_STR(a, b)                                                                  \
  do {                                                                                   \
    const char *a_ = (a), *b_ = (b);                                                     \
    ++checks;                                                                            \
    if (!a_ || strcmp(a_, b_) != 0) {                                                    \
      ++failures;                                                                        \
      fprintf(stderr, "FAIL %s:%d: %s\n   got: [%s]\n  want: [%s]\n", __FILE__, __LINE__, \
              #a, a_ ? a_ : "(null)", b_);                                               \
    }                                                                                    \
  } while (0)

#define CHECK_HAS(hay, needle)                                                           \
  do {                                                                                   \
    const char *h_ = (hay);                                                              \
    ++checks;                                                                            \
    if (!h_ || !strstr(h_, (needle))) {                                                  \
      ++failures;                                                                        \
      fprintf(stderr, "FAIL %s:%d: [%s] lacks [%s]\n", __FILE__, __LINE__, h_ ? h_ : "", \
              (needle));                                                                 \
    }                                                                                    \
  } while (0)

static void nap(int ms) {
  struct timespec t;
  t.tv_sec = ms / 1000;
  t.tv_nsec = (long)(ms % 1000) * 1000000L;
  while (nanosleep(&t, &t) != 0 && errno == EINTR) {
  }
}

/* ------------------------------------------------------------------------------------------- */
/* A callback that records what it got */

typedef struct rec {
  int fired, in_update;
  long long id;
  int ok;
  char type[32], code[64], error[200], result[4096];
  char name[64], pid[64];
  int shared;
  int rank, total, is_pb;
  long long best, prev;
  char status[32];
  int count, has_me;
  char e0name[64], me_name[64];
  long long e0score;
  int cloud, has_data;
  char data[512], build[64];
  int opened, reason, retry, in_browser;
  char msg[100];
  int menu;
  int retry_after;
} rec;

static void copy(char *out, size_t size, const char *s) {
  snprintf(out, size, "%s", s ? s : "(null)");
}

static void on_result(void *user, const yg_result *r) {
  rec *x = (rec *)user;
  ++x->fired;
  x->in_update = yg__g.in_update;
  x->id = r->id;
  x->ok = r->ok;
  copy(x->type, sizeof x->type, r->type);
  copy(x->code, sizeof x->code, r->code);
  copy(x->error, sizeof x->error, r->error);
  copy(x->result, sizeof x->result, r->result_json);
  copy(x->name, sizeof x->name, r->player.name);
  copy(x->pid, sizeof x->pid, r->player.id);
  x->shared = r->player.shared;
  x->rank = r->score.rank;
  x->total = r->score.total;
  x->best = r->score.best;
  x->prev = r->score.previous_best;
  x->is_pb = r->score.is_personal_best;
  copy(x->status, sizeof x->status, r->score.status);
  x->count = r->board.count;
  x->has_me = r->board.has_me;
  if (r->board.count > 0) {
    copy(x->e0name, sizeof x->e0name, r->board.entries[0].name);
    x->e0score = r->board.entries[0].score;
  }
  copy(x->me_name, sizeof x->me_name, r->board.me.name);
  if (!strcmp(r->type, "leaderboard")) x->total = r->board.total;
  x->cloud = r->save.cloud;
  x->has_data = r->save.has_data;
  copy(x->data, sizeof x->data, r->save.data_json);
  copy(x->build, sizeof x->build, r->save.build);
  x->opened = r->feedback.opened;
  x->reason = r->feedback.reason;
  x->retry = r->feedback.retry_in_seconds;
  x->in_browser = r->feedback.in_browser;
  copy(x->msg, sizeof x->msg, r->feedback.player_message);
  x->menu = r->menu_opened;
  x->retry_after = r->retry_after_seconds;
}

/* yg_update until r has fired (or the time is up). */
static void pump(rec *r, int ms) {
  double end = yg__now() + ms / 1000.0;
  while (!r->fired && yg__now() < end) {
    yg_update();
    if (!r->fired) nap(2);
  }
}

static void pump_ms(int ms) {
  double end = yg__now() + ms / 1000.0;
  while (yg__now() < end) {
    yg_update();
    nap(2);
  }
}

/* Hooks */
static int ready_fired, ready_in_update, quit_fired, push_fired, volume_fired, line_fired, log_count;
static char last_log[256];
static float last_volume;
static char last_push_type[64], last_push_json[256], last_line[512];
static int open_count, open_result = 1;
static char opened_url[512];

static void on_ready(void *user) {
  (void)user;
  ++ready_fired;
  ready_in_update = yg__g.in_update;
}
static void on_quit(void *user) {
  (void)user;
  ++quit_fired;
}
static void on_volume(void *user, float v) {
  (void)user;
  ++volume_fired;
  last_volume = v;
}
static void on_push(void *user, const char *type, const char *json) {
  (void)user;
  if (!strcmp(type, "signedOut")) {
    CHECK(yg_player_status() == YG_PLAYER_NONE);
    CHECK_STR(yg_player_id(), "");
    CHECK_STR(yg_player_name(), "");
    CHECK_STR(yg_hello_json(), "");
  }
  ++push_fired;
  copy(last_push_type, sizeof last_push_type, type);
  copy(last_push_json, sizeof last_push_json, json);
}
static void on_line(void *user, const char *line, size_t len) {
  (void)user;
  (void)len;
  ++line_fired;
  copy(last_line, sizeof last_line, line);
}
static void quiet_log(void *user, int level, const char *message) {
  (void)user;
  (void)level;
  ++log_count;
  copy(last_log, sizeof last_log, message);
  if (getenv("YG_TEST_VERBOSE")) fprintf(stderr, "  log: %s\n", message);
}
static int fake_open(const char *url) {
  ++open_count;
  copy(opened_url, sizeof opened_url, url);
  return open_result;
}

static yg_config base_config(const char *slug) {
  yg_config c;
  memset(&c, 0, sizeof c);
  c.game_slug = slug;
  c.log = quiet_log;
  c.on_ready = on_ready;
  c.on_quit = on_quit;
  c.on_volume = on_volume;
  c.on_push = on_push;
  c.on_line = on_line;
  return c;
}

/* ------------------------------------------------------------------------------------------- */
/* The other end of a channel: reads lines, writes lines */

typedef struct peer {
  int rfd, wfd;
  char buf[1 << 18];
  size_t len;
} peer;

static peer app; /* static: the buffer is big */

/* The next line (without "\n") into out; 0 when none came in time. */
static int peer_line(peer *p, char *out, size_t size, int timeout_ms) {
  double end = yg__now() + timeout_ms / 1000.0;
  char *nl;
  size_t n;
  ssize_t got;
  struct pollfd pf;
  for (;;) {
    nl = (char *)memchr(p->buf, '\n', p->len);
    if (nl) {
      n = (size_t)(nl - p->buf);
      if (n >= size) n = size - 1;
      memcpy(out, p->buf, n);
      out[n] = 0;
      n = (size_t)(nl - p->buf) + 1;
      memmove(p->buf, p->buf + n, p->len - n);
      p->len -= n;
      return 1;
    }
    if (yg__now() >= end || p->len == sizeof p->buf) return 0;
    pf.fd = p->rfd;
    pf.events = POLLIN;
    pf.revents = 0;
    if (poll(&pf, 1, 10) <= 0) continue;
    got = read(p->rfd, p->buf + p->len, sizeof p->buf - p->len);
    if (got <= 0) return 0;
    p->len += (size_t)got;
  }
}

static void peer_send(peer *p, const char *s) {
  size_t n = strlen(s);
  ssize_t w;
  while (n > 0) {
    w = write(p->wfd, s, n);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) return;
    s += w;
    n -= (size_t)w;
  }
}

static long long line_id(const char *line) {
  double d = -1;
  if (strncmp(line, "yg ", 3) != 0 || !yg_json_number(line + 3, "id", &d)) return -1;
  return (long long)d;
}

static void reply(peer *p, long long id, const char *rest) {
  char line[4096];
  snprintf(line, sizeof line, "yg {\"re\":%lld,%s}\n", id, rest);
  peer_send(p, line);
}

/* ------------------------------------------------------------------------------------------- */
/* JSON */

static void test_json_reader(void) {
  char out[64];
  double d = 0;
  int b = -1;
  const char *doc =
      " { \"a\" : { \"b\" : [ 10 , { \"c\" : \"deep\" } ] } , \"esc\" : \"q\\\"b\\\\s\\/n\\nt\\tu\\u00e9\" ,"
      " \"pair\" : \"\\ud83d\\ude00\" , \"lone\" : \"x\\ud800y\" , \"lowlone\" : \"\\udc00\" ,"
      " \"dup\" : 1 , \"dup\" : 2 , \"t\" : true , \"f\" : false , \"n\" : null ,"
      " \"neg\" : -12.5e1 , \"utf\" : \"\xc3\xa9\xf0\x9f\x98\x80\" } ";
  CHECK(yg_json_string(doc, "a.b.1.c", out, sizeof out) == 4);
  CHECK_STR(out, "deep");
  CHECK(yg_json_number(doc, "a.b.0", &d) && d == 10);
  CHECK(yg_json_string(doc, "esc", out, sizeof out) > 0);
  CHECK_STR(out, "q\"b\\s/n\nt\tu\xc3\xa9");
  CHECK(yg_json_string(doc, "pair", out, sizeof out) == 4);
  CHECK_STR(out, "\xf0\x9f\x98\x80"); /* U+1F600 from a surrogate pair */
  CHECK(yg_json_string(doc, "lone", out, sizeof out) == 5);
  CHECK_STR(out, "x\xef\xbf\xbdy"); /* a lone high surrogate is U+FFFD */
  CHECK(yg_json_string(doc, "lowlone", out, sizeof out) == 3);
  CHECK_STR(out, "\xef\xbf\xbd");
  CHECK(yg_json_string(doc, "utf", out, sizeof out) == 6);
  CHECK_STR(out, "\xc3\xa9\xf0\x9f\x98\x80");
  CHECK(yg_json_number(doc, "dup", &d) && d == 2); /* the last one wins */
  CHECK(yg_json_bool(doc, "t", &b) && b == 1);
  CHECK(yg_json_bool(doc, "f", &b) && b == 0);
  CHECK(!yg_json_bool(doc, "n", &b));
  CHECK(yg_json_number(doc, "neg", &d) && d == -125.0);
  CHECK(yg_json_count(doc, "a.b") == 2);
  CHECK(yg_json_count(doc, NULL) == 12); /* both "dup" members count */
  CHECK(yg_json_string(doc, "missing", out, sizeof out) == -1 && out[0] == 0);
  CHECK(yg_json_string(doc, "a.b.5", out, sizeof out) == -1);
  CHECK(yg_json_string(doc, "a.b.x", out, sizeof out) == -1);
  CHECK(yg_json_string(doc, "t", out, sizeof out) == -1); /* not a string */
  CHECK(yg_json_raw(doc, "a.b.1", out, sizeof out) > 0);
  CHECK_STR(out, "{ \"c\" : \"deep\" }");
  /* A cut never splits a character: "é😀" into 4 bytes keeps only "é". */
  CHECK(yg_json_string(doc, "utf", out, 4) == 6);
  CHECK_STR(out, "\xc3\xa9");

  /* Bad input: every getter says "absent". */
  {
    static const char *bad[] = {
        "",           "   ",         "{",           "{\"a\":1,}",     "[1,]",      "{\"a\" 1}",
        "{a:1}",      "\"open",      "\"tab\there\"", "\"\\x\"",      "\"\\u12g4\"", "01",
        "1.",         ".5",          "-",           "1e",             "+1",        "tru",
        "nul",        "{} {}",       "[1] x",       "{\"a\":1}}",     "\"\\u00\"", "[\"a\"\"b\"]",
        "\x7b\x0b\x7d" /* vertical tab is not JSON whitespace */};
    size_t i;
    for (i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
      ++checks;
      if (yg_json_count(bad[i], NULL) != -1 || yg_json_raw(bad[i], NULL, out, sizeof out) != -1) {
        ++failures;
        fprintf(stderr, "FAIL: accepted bad JSON [%s]\n", bad[i]);
      }
    }
    CHECK(yg_json_raw(NULL, NULL, out, sizeof out) == -1);
  }
  /* Nesting: 128 deep is fine, 129 is refused (no stack overflow on hostile input). */
  {
    char deep[600];
    int i;
    for (i = 0; i < 128; ++i) deep[i] = '[';
    for (i = 0; i < 128; ++i) deep[128 + i] = ']';
    deep[256] = 0;
    CHECK(yg_json_count(deep, NULL) == 1);
    for (i = 0; i < 129; ++i) deep[i] = '[';
    for (i = 0; i < 129; ++i) deep[129 + i] = ']';
    deep[258] = 0;
    CHECK(yg_json_count(deep, NULL) == -1);
  }
  /* A string holding NUL decodes (the length says so), and the copy stops at it. */
  CHECK(yg_json_string("\"a\\u0000b\"", NULL, out, sizeof out) == 3);
  CHECK_STR(out, "a");
}

static void test_json_writer(void) {
  yg__buf b = {NULL, 0, 0, 0};
  yg__span v;
  const char *in;
  yg__json_str(&b, "a\"b\\c\n\r\t\b\f\x01\x1f/\xff\xc3\xa9", 16);
  CHECK_STR(b.p, "\"a\\\"b\\\\c\\n\\r\\t\\b\\f\\u0001\\u001f/\xef\xbf\xbd\xc3\xa9\"");
  yg__buf_free(&b);

  in = " { \"a\" : [ 1 , 2.5e3 , \"\\u00e9\\ud83d\\ude00\\/\\u0007\" ] , \"b\" : null , \"\\u0041\" : {} } ";
  CHECK(yg__json_check(in, strlen(in), &v));
  yg__emit(&b, v);
  CHECK_STR(b.p, "{\"a\":[1,2.5e3,\"\xc3\xa9\xf0\x9f\x98\x80/\\u0007\"],\"b\":null,\"A\":{}}");
  yg__buf_free(&b);

  in = "\"\\ud800x\"";
  CHECK(yg__json_check(in, strlen(in), &v));
  yg__emit(&b, v);
  CHECK_STR(b.p, "\"\xef\xbf\xbdx\"");
  yg__buf_free(&b);

  /* Integers are written without printf. */
  yg__buf_int(&b, 0);
  yg__buf_putc(&b, ' ');
  yg__buf_int(&b, -42);
  yg__buf_putc(&b, ' ');
  yg__buf_int(&b, LLONG_MIN);
  CHECK_STR(b.p, "0 -42 -9223372036854775808");
  yg__buf_free(&b);

  /* Saves: what sdk.js encodeSave takes. */
  {
    yg__buf s = {NULL, 0, 0, 0};
    char *big;
    CHECK(yg__check_save("null", &s) != NULL);
    yg__buf_free(&s);
    CHECK(yg__check_save("{\"a\":", &s) != NULL);
    yg__buf_free(&s);
    CHECK(yg__check_save(NULL, &s) != NULL);
    yg__buf_free(&s);
    CHECK_STR(yg__check_save("{\"s\":\"a\\u0000\"}", &s), "The save cannot contain NUL characters");
    yg__buf_free(&s);
    CHECK(yg__check_save(" { \"level\" : 3 } ", &s) == NULL);
    CHECK_STR(s.p, "{\"level\":3}");
    yg__buf_free(&s);
    big = (char *)malloc(70010);
    memset(big, 'x', 70000);
    big[0] = '"';
    big[69999] = '"';
    big[70000] = 0;
    CHECK(yg__check_save(big, &s) != NULL);
    yg__buf_free(&s);
    big[65535] = '"'; /* "xxx...x" of 65536 bytes exactly */
    big[65536] = 0;
    CHECK(yg__check_save(big, &s) == NULL);
    yg__buf_free(&s);
    free(big);
  }
}

/* ------------------------------------------------------------------------------------------- */
/* Lines */

static char got_lines[8][64];
static size_t got_lens[8];
static int got_count;

static void collect(void *ctx, char *line, size_t len) {
  (void)ctx;
  if (got_count < 8) {
    copy(got_lines[got_count], sizeof got_lines[0], line);
    got_lens[got_count] = len;
  }
  ++got_count;
}

static void test_lines(void) {
  yg__lines s;
  char big[100];
  memset(&s, 0, sizeof s);
  s.limit = 16;
  got_count = 0;
  yg__lines_feed(&s, "one\r\ntw", 7, collect, NULL);
  CHECK(got_count == 1);
  yg__lines_feed(&s, "o\n\nthree", 8, collect, NULL);
  CHECK(got_count == 3);
  CHECK_STR(got_lines[0], "one");
  CHECK_STR(got_lines[1], "two");
  CHECK(got_lens[2] == 0);
  /* Over the limit: the whole line goes, up to its newline, in pieces too; the next one is kept. */
  memset(big, 'x', sizeof big);
  yg__lines_feed(&s, big, 10, collect, NULL); /* "three" + 10 = 15: still fits */
  yg__lines_feed(&s, big, 10, collect, NULL); /* 25: over */
  CHECK(s.dropping == 1 && s.dropped == 1 && s.p == NULL);
  yg__lines_feed(&s, big, 100, collect, NULL); /* still the same line: nothing grows */
  CHECK(s.p == NULL && s.len == 0);
  yg__lines_feed(&s, "x\nfour\n", 7, collect, NULL);
  CHECK(got_count == 4);
  CHECK_STR(got_lines[3], "four");
  CHECK(s.dropped == 1);
  /* Exactly the limit fits; one more byte does not. */
  yg__lines_feed(&s, "0123456789abcdef\n0123456789abcdefg\nok\n", 38, collect, NULL);
  CHECK(got_count == 6);
  CHECK_STR(got_lines[4], "0123456789abcdef");
  CHECK_STR(got_lines[5], "ok");
  CHECK(s.dropped == 2);
  yg__lines_free(&s);

  /* The contract's sizes. */
  CHECK(YG__LOCAL_LINE_MAX == 200 * 1024); /* local-channel.ts CHANNEL_LINE_LIMIT: a 65536-byte save and its request */
  CHECK(YG__STDIO_LINE_MAX == 48u * 1024 * 1024);
}

static void test_host_lines(void) {
  yg__host h;
  const char *l;
  l = "yg {\"re\":7,\"ok\":true,\"result\":{\"x\":1}}";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_ANSWER && h.id == 7);
  l = "yg {\"re\":7.5,\"ok\":true}";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_IGNORED);
  l = "yg {\"re\":\"7\",\"push\":{\"type\":\"x\"}}"; /* a bad re: not an answer, and not a push either */
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_IGNORED);
  l = "yg {\"re\":9007199254740993}";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_IGNORED);
  l = "yg {\"re\":-9007199254740991}";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_ANSWER && h.id == -9007199254740991LL);
  l = "yg {\"push\":{\"type\":\"friend\"}}\r";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_PUSH);
  l = "yg {\"push\":[1]}";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_IGNORED);
  l = "yg {not json}";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_IGNORED);
  l = "yg [1]";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_IGNORED);
  l = "embed quit";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_QUIT);
  l = "embed volume 0.25";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_VOLUME && h.volume == 0.25f);
  l = "embed volume 1";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_VOLUME && h.volume == 1.0f);
  l = "embed volume 1.5";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_EMBED);
  l = "embed volume 0.5.1";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_EMBED);
  l = "embed volume 0.000000001";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_EMBED);
  l = "embed volume -0";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_EMBED);
  l = "hello there";
  yg__parse_host(l, strlen(l), &h);
  CHECK(h.kind == YG__HOST_IGNORED);
}

/* ------------------------------------------------------------------------------------------- */
/* Request rules, links and names */

static void test_rules(void) {
  yg__buf b = {NULL, 0, 0, 0};
  char v[65], url[512];
  char paths[3][256];
  int i, n;
  char long_name[100];

  yg__clean_name(&b, "  Ada \t\n  Lovelace  ");
  CHECK_STR(b.p, "Ada Lovelace");
  yg__buf_free(&b);
  yg__clean_name(&b, " \xc2\xa0 \t");
  CHECK(b.len == 0);
  yg__buf_free(&b);
  memset(long_name, 'n', 30);
  long_name[30] = 0;
  yg__clean_name(&b, long_name);
  CHECK(b.len == 24);
  yg__buf_free(&b);
  /* 23 letters then an emoji (2 UTF-16 units): the emoji does not fit whole, so it goes. */
  memset(long_name, 'n', 23);
  strcpy(long_name + 23, "\xf0\x9f\x98\x80");
  yg__clean_name(&b, long_name);
  CHECK(b.len == 23);
  yg__buf_free(&b);
  /* A cut after a space leaves no trailing space. */
  memset(long_name, 'n', 23);
  strcpy(long_name + 23, " word");
  yg__clean_name(&b, long_name);
  CHECK(b.len == 23);
  yg__buf_free(&b);

  {
    char *draft = (char *)malloc(2100);
    memset(draft, 'd', 1999);
    strcpy(draft + 1999, "\xf0\x9f\x98\x80tail");
    yg__cut_draft(&b, draft);
    CHECK(b.len == 1999); /* never half a pair */
    yg__buf_free(&b);
    memset(draft, 'd', 2050);
    draft[2050] = 0;
    yg__cut_draft(&b, draft);
    CHECK(b.len == 2000);
    yg__buf_free(&b);
    yg__cut_draft(&b, NULL);
    CHECK(b.len == 0);
    yg__buf_free(&b);
    free(draft);
  }

  yg__clean_version(v, "  1.2\x01.3\xc3\xa9  ");
  CHECK_STR(v, "1.2.3");
  yg__clean_version(v, " \t ");
  CHECK_STR(v, "unknown");
  yg__clean_version(v, NULL);
  CHECK_STR(v, "unknown");

  CHECK(yg_valid_slug("my-game-2"));
  CHECK(!yg_valid_slug(""));
  CHECK(!yg_valid_slug(NULL));
  CHECK(!yg_valid_slug("My-Game"));
  CHECK(!yg_valid_slug("a/b"));
  CHECK(!yg_valid_slug("a?feedback=1"));
  CHECK(!yg_valid_slug("../x"));
  CHECK(!yg_valid_slug("a b"));
  memset(long_name, 'a', 80);
  long_name[80] = 0;
  CHECK(yg_valid_slug(long_name));
  long_name[80] = 'a';
  long_name[81] = 0;
  CHECK(!yg_valid_slug(long_name));

  CHECK(yg_feedback_page_url(NULL, "my-game", YG_FEEDBACK_BUG, url, sizeof url) > 0);
  CHECK_STR(url, "https://yougame.co/g/my-game?feedback=bug");
  CHECK(yg_feedback_page_url("", "my-game", YG_FEEDBACK_IDEA, url, sizeof url) > 0);
  CHECK_STR(url, "https://yougame.co/g/my-game?feedback=idea");
  CHECK(yg_feedback_page_url(" HTTPS://Staging.YouGame.co/ ", "my-game", YG_FEEDBACK_ASK, url, sizeof url) > 0);
  CHECK_STR(url, "https://staging.yougame.co/g/my-game?feedback=1");
  CHECK(yg_feedback_page_url("http://localhost:3000", "g", YG_FEEDBACK_BUG, url, sizeof url) > 0);
  CHECK_STR(url, "http://localhost:3000/g/g?feedback=bug");
  CHECK(yg_feedback_page_url("http://127.0.0.1:8787/", "g", YG_FEEDBACK_BUG, url, sizeof url) > 0);
  CHECK_STR(url, "http://127.0.0.1:8787/g/g?feedback=bug");
  {
    static const char *bad_sites[] = {"http://yougame.co",       "ftp://yougame.co",   "yougame.co",
                                      "https://a.com/path",      "https://a.com?x=1",  "https://a.com#x",
                                      "https://user@a.com",      "https://a.com:0",    "https://a.com:65536",
                                      "https://a.com:",          "https://a.com:12ab", "https://.a.com",
                                      "https://a..com",          "https://a.com.",     "https://",
                                      "https://a.com//",         "javascript:alert(1)", "https://a_b.com"};
    size_t k;
    for (k = 0; k < sizeof bad_sites / sizeof bad_sites[0]; ++k) {
      ++checks;
      if (yg_feedback_page_url(bad_sites[k], "g", YG_FEEDBACK_BUG, url, sizeof url) != -1 || url[0]) {
        ++failures;
        fprintf(stderr, "FAIL: took feedback site [%s] -> [%s]\n", bad_sites[k], url);
      }
    }
  }
  CHECK(yg_feedback_page_url(NULL, "", YG_FEEDBACK_BUG, url, sizeof url) == -1 && !url[0]);
  CHECK(yg_feedback_page_url(NULL, "Bad Slug", YG_FEEDBACK_BUG, url, sizeof url) == -1);
  CHECK(yg_feedback_page_url(NULL, "my-game", YG_FEEDBACK_BUG, url, 20) == -1 && !url[0]);
  CHECK(yg_feedback_page_url(NULL, "my-game", YG_FEEDBACK_BUG, url, 42) == 41); /* exactly fits */

  CHECK(yg__valid_sid("S-1-5-21-3623811015-3361044348-30300820-1013"));
  CHECK(yg__valid_sid("S-1-5-18"));
  CHECK(!yg__valid_sid("S-1-5"));
  CHECK(!yg__valid_sid("S-1-5-"));
  CHECK(!yg__valid_sid("S-1-5-21-12345678901"));
  CHECK(!yg__valid_sid("S-1-5-21\\..\\x"));
  CHECK(!yg__valid_sid("s-1-5-18"));
  CHECK(yg__pipe_name(0, "S-1-5-18", url, sizeof url));
  CHECK_STR(url, "\\\\.\\pipe\\yougame-sdk-v1-S-1-5-18");
  CHECK(yg__pipe_name(1, "S-1-5-18", url, sizeof url));
  CHECK_STR(url, "\\\\.\\pipe\\yougame-staging-sdk-v1-S-1-5-18");
  CHECK(!yg__pipe_name(0, "S-1-5-18-x", url, sizeof url));

  {
    const char *saved = yg__test_socket_root;
    yg__test_socket_root = NULL;
    n = yg__socket_paths(0, 0, 501, NULL, paths);
    CHECK(n == 1);
    CHECK_STR(paths[0], "/tmp/yougame-501/sdk-v1.sock");
    n = yg__socket_paths(0, 1, 501, NULL, paths);
    CHECK_STR(paths[0], "/tmp/yougame-staging-501/sdk-v1.sock");
    n = yg__socket_paths(1, 0, 1000, "/run/user/1000//", paths);
    CHECK(n == 2); /* the XDG one and /run/user/1000 are the same: listed once */
    CHECK_STR(paths[0], "/run/user/1000/yougame/sdk-v1.sock");
    CHECK_STR(paths[1], "/tmp/yougame-1000/sdk-v1.sock");
    n = yg__socket_paths(1, 1, 1000, "/var/xdg", paths);
    CHECK(n == 3);
    CHECK_STR(paths[0], "/var/xdg/yougame-staging/sdk-v1.sock");
    CHECK_STR(paths[1], "/run/user/1000/yougame-staging/sdk-v1.sock");
    CHECK_STR(paths[2], "/tmp/yougame-staging-1000/sdk-v1.sock");
    n = yg__socket_paths(1, 0, 1000, "relative/dir", paths); /* not absolute: skipped */
    CHECK(n == 2);
    CHECK_STR(paths[0], "/run/user/1000/yougame/sdk-v1.sock");
    yg__test_socket_root = saved;
  }

  for (i = 0; i <= 9; ++i) CHECK(yg_reason_name(i)[0] != 0);
  CHECK_STR(yg_reason_name(YG_REASON_TOO_SOON), "TooSoon");
}

/* ------------------------------------------------------------------------------------------- */
/* Before yg_init, and with nothing to talk to */

static void test_no_host(void) {
  rec r;
  yg_config c = base_config("");
  memset(&r, 0, sizeof r);
  CHECK(yg_request_name(on_result, &r) == 0); /* before init: no id, never a callback */
  CHECK(yg_update_check() == -1); /* before init */
  yg_update();
  CHECK(r.fired == 0);

  unsetenv("YOUGAME_STDIO");
  unsetenv("YOUGAME_BRIDGE");
  unsetenv("YOUGAME_TOKEN");
  open_count = 0;
  CHECK(yg_init(&c) == 0);
  CHECK(yg_init(&c) == -1);
  CHECK(yg_transport_kind() == YG_TRANSPORT_NONE);
  CHECK(yg_started_by() == YG_STARTED_ALONE);
  CHECK(yg_update_check() == 0); /* not started by the app: nothing to ask */
  CHECK(!yg_connected());
  CHECK(!yg_should_show_feedback_button());
  CHECK(yg_request_name(on_result, &r) > 0);
  CHECK(r.fired == 0); /* never inside the call */
  pump(&r, 500);
  CHECK(r.fired == 1 && r.in_update && !r.ok);
  CHECK_STR(r.code, "notAvailable");
  memset(&r, 0, sizeof r);
  yg_open_feedback(YG_FEEDBACK_BUG, "x", on_result, &r);
  pump(&r, 500);
  CHECK(r.fired == 1 && r.reason == YG_REASON_NOT_AVAILABLE && !r.opened && !r.in_browser);
  CHECK(open_count == 0); /* an empty slug never opens anything */
  yg_shutdown();

  /* Started by the app over the bridge, which this header does not speak: not available, and never
   * the local channel. */
  setenv("YOUGAME_BRIDGE", "http://127.0.0.1:1", 1);
  setenv("YOUGAME_TOKEN", "t", 1);
  c = base_config("my-game");
  yg_init(&c);
  CHECK(yg_transport_kind() == YG_TRANSPORT_NONE);
  CHECK(yg_started_by() == YG_STARTED_BY_APP);
  memset(&r, 0, sizeof r);
  yg_open_feedback(YG_FEEDBACK_BUG, NULL, on_result, &r);
  pump(&r, 500);
  CHECK(r.reason == YG_REASON_NOT_AVAILABLE && open_count == 0);
  yg_shutdown();
  unsetenv("YOUGAME_BRIDGE");
  unsetenv("YOUGAME_TOKEN");

  /* An invalid slug: no local channel, no page. */
  c = base_config("Not A Slug");
  yg_init(&c);
  CHECK(yg_transport_kind() == YG_TRANSPORT_NONE);
  yg_shutdown();
}

/* ------------------------------------------------------------------------------------------- */
/* stdio, end to end against a fake app on a pipe pair */

static void test_stdio(void) {
  int to_game[2], from_game[2], saved_in, saved_out;
  char line[8192];
  rec s, l, n, t, e, nm, sv, fb, fb2, mn, ld, cl, late, sh;
  long long sid, lid, nid, tid;
  yg_config c = base_config("my-game");
  c.engine = "test engine\x01";

  saved_in = dup(STDIN_FILENO);
  saved_out = dup(STDOUT_FILENO);
  CHECK(pipe(to_game) == 0 && pipe(from_game) == 0);
  dup2(to_game[0], STDIN_FILENO);
  close(to_game[0]);
  dup2(from_game[1], STDOUT_FILENO);
  close(from_game[1]);
  app.rfd = from_game[0];
  app.wfd = to_game[1];
  app.len = 0;

  setenv("YOUGAME_STDIO", "1", 1);
  ready_fired = quit_fired = push_fired = volume_fired = line_fired = 0;
  CHECK(yg_init(&c) == 0);
  CHECK(yg_transport_kind() == YG_TRANSPORT_STDIO);
  CHECK(yg_started_by() == YG_STARTED_BY_APP);
  CHECK(yg_connected());
  CHECK(!yg_ready());

  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_STR(line, "yg {\"id\":1,\"type\":\"hello\",\"v\":\"0.1.0\",\"engine\":\"testengine\"}");

  /* Calls made before hello answers wait for it. */
  memset(&s, 0, sizeof s);
  sid = yg_submit_score(1234, on_result, &s);
  CHECK(sid == 2);
  CHECK(!peer_line(&app, line, sizeof line, 150));

  reply(&app, 1,
        "\"ok\":true,\"result\":{\"game\":{\"id\":\"g-1\"},\"player\":{\"id\":\"p-1\",\"name\":\"Ada \\u00e9\"},"
        "\"nameShared\":true}");
  nap(100);
  CHECK(ready_fired == 0); /* nothing runs outside yg_update */
  CHECK(!yg_ready());
  pump_ms(50);
  CHECK(ready_fired == 1 && ready_in_update);
  CHECK(yg_ready());
  CHECK_STR(yg_player_name(), "Ada \xc3\xa9");
  CHECK_STR(yg_player_id(), "p-1");
  CHECK_STR(yg_game_id(), "g-1");
  CHECK(yg_name_shared());
  CHECK_HAS(yg_hello_json(), "\"nameShared\":true");

  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_STR(line, "yg {\"id\":2,\"type\":\"submitScore\",\"score\":1234}");

  /* Two calls in flight, answered in the other order: each gets its own answer. */
  memset(&l, 0, sizeof l);
  lid = yg_leaderboard(YG_PERIOD_DAY, 500, 1, on_result, &l);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK(line_id(line) == lid);
  CHECK_HAS(line, "\"type\":\"leaderboard\",\"period\":\"day\",\"limit\":100,\"scope\":\"friends\"}");
  reply(&app, lid,
        "\"ok\":true,\"result\":{\"entries\":[{\"id\":\"s1\",\"rank\":1,\"name\":\"Bo\",\"score\":900,"
        "\"player_id\":\"q\",\"at\":\"2026-11-10\"},{\"id\":\"s2\",\"rank\":2,\"name\":\"Cy\",\"score\":800}],"
        "\"me\":{\"id\":\"s9\",\"rank\":7,\"name\":\"Ada\",\"score\":100}}");
  reply(&app, sid,
        "\"ok\":true,\"result\":{\"score_id\":\"abc\",\"rank\":3,\"total\":40,\"best\":1234,"
        "\"previous_best\":null,\"is_personal_best\":true,\"status\":\"ranked\",\"share_url\":\"https://x\"}");
  pump(&s, 2000);
  pump(&l, 2000);
  CHECK(s.fired == 1 && s.ok && s.id == sid && s.in_update);
  CHECK_STR(s.type, "submitScore");
  CHECK(s.rank == 3 && s.total == 40 && s.best == 1234 && s.prev == -1 && s.is_pb);
  CHECK_STR(s.status, "ranked");
  CHECK_STR(s.error, "");
  CHECK_HAS(s.result, "\"score_id\":\"abc\"");
  CHECK(l.fired == 1 && l.ok && l.id == lid);
  CHECK(l.count == 2 && l.e0score == 900 && l.total == 2 && l.has_me);
  CHECK_STR(l.e0name, "Bo");
  CHECK_STR(l.me_name, "Ada");

  /* notYet: passed through as YouGame said it. */
  memset(&n, 0, sizeof n);
  nid = yg_save_load(on_result, &n);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_STR(strstr(line, "\"type\""), "\"type\":\"saveLoad\"}");
  reply(&app, nid, "\"ok\":false,\"error\":\"Saves are not ready yet\",\"code\":\"notYet\"");
  pump(&n, 2000);
  CHECK(n.fired == 1 && !n.ok);
  CHECK_STR(n.code, "notYet");
  CHECK_STR(n.error, "Saves are not ready yet");
  CHECK_STR(n.result, "");

  /* A refusal with no words gets some. */
  memset(&n, 0, sizeof n);
  nid = yg_save_clear(on_result, &n);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  reply(&app, nid, "\"ok\":false");
  pump(&n, 2000);
  CHECK_STR(n.error, "YouGame refused the request");
  CHECK_STR(n.code, "");

  /* Saves round trip. */
  memset(&sv, 0, sizeof sv);
  nid = yg_save_write(" { \"level\" : 3 , \"name\" : \"\\u00e9\" } ", on_result, &sv);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"saveWrite\",\"data\":{\"level\":3,\"name\":\"\xc3\xa9\"}}");
  reply(&app, nid, "\"ok\":true,\"result\":{\"cloud\":true,\"updated_at\":\"now\"}");
  pump(&sv, 2000);
  CHECK(sv.ok && sv.cloud);
  memset(&ld, 0, sizeof ld);
  nid = yg_save_load(on_result, &ld);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  reply(&app, nid, "\"ok\":true,\"result\":{\"cloud\":true,\"save\":{\"data\":{\"level\":3},\"build\":\"b7\"}}");
  pump(&ld, 2000);
  CHECK(ld.ok && ld.has_data);
  CHECK_STR(ld.data, "{\"level\":3}");
  CHECK_STR(ld.build, "b7");
  memset(&ld, 0, sizeof ld);
  nid = yg_save_load(on_result, &ld);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  reply(&app, nid, "\"ok\":true,\"result\":{\"cloud\":false,\"save\":{\"data\":null}}");
  pump(&ld, 2000);
  CHECK(ld.ok && !ld.has_data && !ld.cloud);

  /* Refused here, answered on the next update, never inside the call. */
  memset(&e, 0, sizeof e);
  yg_save_write("null", on_result, &e);
  CHECK(e.fired == 0);
  pump(&e, 500);
  CHECK(e.fired == 1 && !e.ok);
  CHECK_HAS(e.error, "The save must be JSON");
  memset(&e, 0, sizeof e);
  yg_set_name(" \t ", on_result, &e);
  CHECK(e.fired == 0);
  pump(&e, 500);
  CHECK_STR(e.error, "Name is empty");
  CHECK_STR(e.code, "");
  memset(&e, 0, sizeof e);
  yg_submit_score(-1, on_result, &e);
  pump(&e, 500);
  CHECK_STR(e.error, "Score must be a non-negative number");
  memset(&e, 0, sizeof e);
  yg_call("bad type!", NULL, 0, on_result, &e);
  pump(&e, 500);
  CHECK(e.fired == 1 && !e.ok);
  memset(&e, 0, sizeof e);
  yg_call("thing", "[1]", 0, on_result, &e);
  pump(&e, 500);
  CHECK_STR(e.error, "The body must be a JSON object");
  CHECK(!peer_line(&app, line, sizeof line, 50)); /* none of those went out */

  /* A huge score is capped as sdk.js does. */
  memset(&e, 0, sizeof e);
  nid = yg_submit_score(LLONG_MAX, on_result, &e);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"score\":1000000000000000}");
  reply(&app, nid, "\"ok\":true,\"result\":{\"rank\":1e30,\"best\":-1e300}"); /* clamped, not wrapped */
  pump(&e, 2000);
  CHECK(e.rank == INT_MAX && e.best == -9000000000000000000LL);

  /* Names. */
  memset(&nm, 0, sizeof nm);
  nid = yg_set_name("  Ada   \"Q\"  ", on_result, &nm);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"setName\",\"name\":\"Ada \\\"Q\\\"\"}");
  reply(&app, nid, "\"ok\":true,\"result\":{\"player\":{\"id\":\"p-1\",\"name\":\"Ada Q\"}}");
  pump(&nm, 2000);
  CHECK(nm.ok && nm.shared == 1); /* setName: what hello said */
  CHECK_STR(yg_player_name(), "Ada Q");
  memset(&nm, 0, sizeof nm);
  nid = yg_request_name(on_result, &nm);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  reply(&app, nid, "\"ok\":true,\"result\":{\"shared\":false,\"player\":{\"id\":\"p-1\",\"name\":\"Secret\"}}");
  pump(&nm, 2000);
  CHECK_STR(nm.name, "Player");
  CHECK(!nm.shared && !yg_name_shared());
  CHECK_STR(yg_player_name(), "Ada Q"); /* not taken while not shared */

  /* Timeouts: noAnswer after the time; a late answer is ignored (and seen by on_line). */
  memset(&t, 0, sizeof t);
  tid = yg_call("ping", "{\"id\":99,\"type\":\"x\",\"k\":[true]}", 0.2, on_result, &t);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK(line_id(line) == tid);
  CHECK_HAS(line, "\"type\":\"ping\",\"k\":[true]}"); /* the body cannot change id or type */
  pump(&t, 1500);
  CHECK(t.fired == 1 && !t.ok);
  CHECK_STR(t.code, "noAnswer");
  CHECK_STR(t.error, "YouGame did not answer in time");
  line_fired = 0;
  reply(&app, tid, "\"ok\":true,\"result\":{}");
  pump_ms(100);
  CHECK(t.fired == 1);
  CHECK(line_fired == 1);
  CHECK_HAS(last_line, "\"re\":");

  /* Pushes, embed lines, lines that are not ours. */
  peer_send(&app, "yg {\"push\":{\"type\":\"friendOnline\",\"name\":\"Bo\"}}\n");
  peer_send(&app, "embed volume 0.5\nembed volume 7\nembed quit\nembed quit\nnoise\n");
  pump_ms(150);
  CHECK(push_fired == 1);
  CHECK_STR(last_push_type, "friendOnline");
  CHECK_HAS(last_push_json, "\"name\":\"Bo\"");
  CHECK(volume_fired == 1 && last_volume == 0.5f);
  CHECK(quit_fired == 1 && yg_quit_requested());
  CHECK_STR(last_line, "noise");

  /* Feedback. The app started this game, so no browser, ever. */
  open_count = 0;
  CHECK(yg_should_show_feedback_button());
  memset(&fb, 0, sizeof fb);
  nid = yg_open_feedback(YG_FEEDBACK_IDEA, "It \"would\" be\nnice", on_result, &fb);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"openFeedback\",\"kind\":\"idea\",\"draftText\":\"It \\\"would\\\" be\\nnice\"}");
  reply(&app, nid, "\"ok\":true,\"result\":{\"opened\":false,\"reason\":\"tooSoon\",\"retryInMs\":1500}");
  pump(&fb, 2000);
  CHECK(!fb.opened && fb.reason == YG_REASON_TOO_SOON && fb.retry == 2);
  CHECK_STR(fb.msg, "Feedback opens again in 2 s");
  memset(&fb, 0, sizeof fb);
  nid = yg_open_feedback(YG_FEEDBACK_ASK, NULL, on_result, &fb);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"openFeedback\"}");
  reply(&app, nid, "\"ok\":true,\"result\":{\"opened\":true}");
  pump(&fb, 2000);
  CHECK(fb.opened && fb.reason == YG_REASON_NONE && !fb.in_browser);
  memset(&fb, 0, sizeof fb);
  nid = yg_open_feedback(YG_FEEDBACK_BUG, NULL, on_result, &fb);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  reply(&app, nid, "\"ok\":true,\"result\":{\"opened\":false,\"reason\":\"notHere\"}");
  pump(&fb, 2000);
  CHECK(fb.reason == YG_REASON_NOT_HERE);
  CHECK_STR(fb.msg, "Open YouGame to send feedback");
  memset(&fb, 0, sizeof fb);
  nid = yg_open_feedback(YG_FEEDBACK_BUG, NULL, on_result, &fb);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  reply(&app, nid, "\"ok\":true,\"result\":{\"opened\":false,\"alreadyOpen\":true}");
  pump(&fb, 2000);
  CHECK(fb.reason == YG_REASON_ALREADY_OPEN);
  memset(&fb2, 0, sizeof fb2);
  nid = yg_open_feedback(YG_FEEDBACK_BUG, NULL, on_result, &fb2);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  reply(&app, nid, "\"ok\":false,\"error\":\"Unknown request type: openFeedback\"");
  pump(&fb2, 2000);
  CHECK(fb2.reason == YG_REASON_UNSUPPORTED);
  CHECK(!yg_should_show_feedback_button());
  memset(&fb2, 0, sizeof fb2);
  nid = yg_open_feedback(YG_FEEDBACK_BUG, NULL, on_result, &fb2);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  reply(&app, nid, "\"ok\":false,\"error\":\"x\",\"code\":\"notAvailable\"");
  pump(&fb2, 2000);
  CHECK(fb2.reason == YG_REASON_NOT_AVAILABLE && !fb2.in_browser);
  CHECK(open_count == 0);

  /* Match hints use ordinary deferred completions; refusals do not change later calls. */
  {
    const char *answers[] = {
      "\"ok\":true,\"result\":{\"open\":true}",
      "\"ok\":false,\"code\":\"notYet\",\"error\":\"Unsupported\"",
      "\"ok\":false,\"code\":\"notAvailable\",\"error\":\"Unavailable\"",
      "\"ok\":false,\"code\":\"busy\",\"error\":\"Busy\""
    };
    int i;
    for (i = 0; i < 4; ++i) {
      rec hint;
      memset(&hint, 0, sizeof hint);
      nid = yg_match_state(i % 2 ? 0 : -1, on_result, &hint);
      CHECK(nid > 0 && !hint.fired);
      CHECK(peer_line(&app, line, sizeof line, 2000));
      CHECK(line_id(line) == nid);
      CHECK_HAS(line, i % 2 ? "\"type\":\"matchState\",\"open\":false}" :
                             "\"type\":\"matchState\",\"open\":true}");
      reply(&app, nid, answers[i]);
      nap(20);
      CHECK(!hint.fired);
      pump(&hint, 2000);
      CHECK(hint.fired == 1 && hint.in_update && hint.id == nid);
      CHECK_STR(hint.type, "matchState");
      CHECK(hint.ok == (i == 0));
      if (i) CHECK_STR(hint.code, i == 1 ? "notYet" : i == 2 ? "notAvailable" : "busy");
      pump_ms(20);
      CHECK(hint.fired == 1);
    }
    nid = yg_match_state(1, NULL, NULL); /* best-effort callers can ignore every answer */
    CHECK(peer_line(&app, line, sizeof line, 2000));
    CHECK(line_id(line) == nid);
    reply(&app, nid, "\"ok\":false,\"code\":\"notYet\",\"error\":\"Unsupported\"");
    pump_ms(20);
  }

  /* The game reports input it already received: both messages stay on its existing channel. */
  {
    const char *kinds[] = {"keys", "ps", "pad", "gc"};
    int i;
    for (i = 0; i < 4; ++i) {
      nid = yg_set_input_kind(kinds[i], NULL, NULL);
      CHECK(peer_line(&app, line, sizeof line, 2000));
      CHECK(line_id(line) == nid);
      CHECK_HAS(line, "\"type\":\"inputKind\"");
      CHECK_HAS(line, kinds[i]);
      reply(&app, nid, "\"ok\":true,\"result\":{}");
    }
    memset(&mn, 0, sizeof mn);
    nid = yg_menu_button("ps", on_result, &mn);
    CHECK(peer_line(&app, line, sizeof line, 2000));
    CHECK_HAS(line, "\"type\":\"menuButton\"");
    CHECK_HAS(line, "\"kind\":\"ps\"");
    reply(&app, nid, "\"ok\":true,\"result\":{\"opened\":true}");
    pump(&mn, 2000);
    CHECK(mn.menu == 1);
    memset(&mn, 0, sizeof mn);
    yg_set_input_kind("touch", on_result, &mn);
    pump(&mn, 2000);
    CHECK(mn.ok == 0);
  }

  /* The menu, and keys. */
  memset(&mn, 0, sizeof mn);
  nid = yg_open_menu(on_result, &mn);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"openMenu\"}");
  reply(&app, nid, "\"ok\":true,\"result\":{\"opened\":true}");
  pump(&mn, 2000);
  CHECK(mn.menu == 1);
  yg_relay_key("escape");
  yg_relay_key("rm -rf");
  yg_relay_key("shift-escape");
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_STR(line, "yg {\"key\":\"escape\"}");
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_STR(line, "yg {\"key\":\"shift-escape\"}");
  /* An update check: the app's own plain line, not a yg request. */
  CHECK(yg_update_check() == 1);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_STR(line, "yougame: update check");
  /* Another client's raw line, and its id from the shared counter. */
  CHECK(yg_next_id() > nid);
  CHECK(yg_write_line("yg {\"id\":5000,\"type\":\"net\"}\n", 28) == 0);
  CHECK(yg_write_line("two\nlines", 9) == -1);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_STR(line, "yg {\"id\":5000,\"type\":\"net\"}");

  /* The app closes its end: what is waiting fails, and so does every later call. */
  memset(&cl, 0, sizeof cl);
  yg_request_name(on_result, &cl);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  memset(&late, 0, sizeof late);
  close(app.wfd);
  app.wfd = -1;
  pump(&cl, 2000);
  CHECK(cl.fired == 1 && !cl.ok);
  CHECK_STR(cl.code, "noAnswer");
  CHECK_STR(cl.error, "YouGame closed the channel");
  CHECK(!yg_connected());
  yg_request_name(on_result, &late);
  pump(&late, 500);
  CHECK_STR(late.error, "YouGame closed the channel");
  CHECK(!yg_should_show_feedback_button());

  /* Shutdown drops callbacks still waiting. */
  memset(&sh, 0, sizeof sh);
  yg_shutdown();
  yg_update();
  CHECK(sh.fired == 0);
  CHECK(yg_request_name(on_result, &sh) == 0);

  dup2(saved_in, STDIN_FILENO);
  dup2(saved_out, STDOUT_FILENO);
  close(saved_in);
  close(saved_out);
  close(app.rfd);
  unsetenv("YOUGAME_STDIO");
}

/* Controllers and controller settings from the app (yg-pads, yg-controls), and the caps line. */
static int wait_pad_seq(uint64_t want) {
  uint64_t seq = 0;
  double end = yg__now() + 2;
  while (yg__now() < end) {
    yg_pads_latest(0, NULL, &seq);
    if (seq >= want) return 1;
    nap(5);
  }
  return 0;
}

static void test_pads(void) {
  int to_game[2], from_game[2], saved_in, saved_out;
  char line[8192], json[256];
  yg_pad pad;
  uint64_t seq = 99;
  yg_config c = base_config("my-game");
  c.on_line = NULL; /* pads are kept without a listener */
  c.caps = " pads, controls rumble ";

  /* Before init: nothing, and no crash. */
  CHECK(yg_pads_latest(0, &pad, &seq) == 0 && seq == 0 && pad.id[0] == 0);
  CHECK(yg_controls_latest(json, sizeof json, &seq) == 0 && seq == 0);

  saved_in = dup(STDIN_FILENO);
  saved_out = dup(STDOUT_FILENO);
  CHECK(pipe(to_game) == 0 && pipe(from_game) == 0);
  dup2(to_game[0], STDIN_FILENO);
  close(to_game[0]);
  dup2(from_game[1], STDOUT_FILENO);
  close(from_game[1]);
  app.rfd = from_game[0];
  app.wfd = to_game[1];
  app.len = 0;
  setenv("YOUGAME_STDIO", "1", 1);
  CHECK(yg_init(&c) == 0);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"hello\"");
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_STR(line, "yg {\"caps\":[\"pads\",\"controls\",\"rumble\"]}");

  peer_send(&app, "yg-controls {\"first\":true,\"models\":[]}\n");
  peer_send(&app,
            "yg-pads {\"seq\":1,\"t\":50,\"hs\":1234.5,\"pads\":[{\"slot\":2,\"id\":\"p1\",\"name\":\"Xbox Wireless "
            "Controller\",\"kind\":\"xbox\",\"b\":4097,\"lx\":-32768,\"ly\":32767,\"rx\":5,\"ry\":-5,\"lt\":255,\"rt\":"
            "999,\"familyIndex\":0},{\"slot\":0,\"id\":\"virtual\",\"name\":\"Keyboard\",\"kind\":\"other\",\"b\":0,"
            "\"lx\":0,\"ly\":0,\"rx\":0,\"ry\":0,\"lt\":0,\"rt\":0,\"familyIndex\":1}]}\n");
  CHECK(wait_pad_seq(1));
  CHECK(yg_pads_latest(2, &pad, &seq) == 1 && seq == 1);
  CHECK_STR(pad.id, "p1");
  CHECK_STR(pad.name, "Xbox Wireless Controller");
  CHECK_STR(pad.kind, "xbox");
  CHECK(pad.buttons == (YG_PAD_A | YG_PAD_UP));
  CHECK(pad.lx == -32768 && pad.ly == 32767 && pad.rx == 5 && pad.ry == -5);
  CHECK(pad.lt == 255 && pad.rt == 255 && pad.family_index == 0 && pad.sampled_ms == 1234.5);
  CHECK(yg_pads_latest(0, &pad, NULL) == 1);
  CHECK_STR(pad.id, "virtual");
  CHECK(pad.family_index == 1 && pad.sampled_ms == 1234.5);
  CHECK(yg_pads_latest(1, &pad, NULL) == 0 && pad.id[0] == 0);
  CHECK(yg_pads_latest(4, &pad, NULL) == 0 && yg_pads_latest(-1, NULL, NULL) == 0);
  CHECK(yg_controls_latest(json, sizeof json, &seq) == 26 && seq == 1);
  CHECK_STR(json, "{\"first\":true,\"models\":[]}");
  CHECK(yg_controls_latest(json, 10, NULL) == 26); /* too small: length only */

  /* A broken line leaves the last one; a pad missing from the next line has left. */
  peer_send(&app, "yg-pads {\"seq\":2,\"pads\":[{\"slot\":0\n");
  peer_send(&app, "yg-pads {\"seq\":3,\"t\":60,\"pads\":[{\"slot\":0,\"id\":\"virtual\",\"name\":\"Keyboard\","
                  "\"kind\":\"other\",\"b\":16,\"familyIndex\":1},{\"slot\":7,\"id\":\"bad\"}]}\n");
  CHECK(wait_pad_seq(3));
  CHECK(yg_pads_latest(2, &pad, &seq) == 0 && seq == 3);
  CHECK(yg_pads_latest(0, &pad, NULL) == 1 && pad.buttons == YG_PAD_START && pad.sampled_ms == 0);
  /* Out of range: sticks clamp, a bit mask drops bits it does not know, a strange hs reads as 0. */
  peer_send(&app, "yg-pads {\"seq\":4,\"hs\":-5,\"pads\":[{\"slot\":1,\"b\":65552,\"lx\":-40000,\"ly\":1e9,\"lt\":-3}]}\n");
  CHECK(wait_pad_seq(4));
  CHECK(yg_pads_latest(1, &pad, NULL) == 1 && pad.buttons == YG_PAD_START && pad.lx == -32768 && pad.ly == 32767);
  CHECK(pad.lt == 0 && pad.sampled_ms == 0 && pad.rx == 0);
  CHECK_STR(pad.kind, "other");
  peer_send(&app, "yg-pads {\"seq\":5,\"t\":70,\"pads\":[]}\n");
  CHECK(wait_pad_seq(5));
  CHECK(yg_pads_latest(0, &pad, NULL) == 0);
  pump_ms(30);

  yg_shutdown();
  CHECK(yg_pads_latest(0, &pad, &seq) == 0 && seq == 0);
  CHECK(yg_controls_latest(json, sizeof json, &seq) == 0 && seq == 0);
  dup2(saved_in, STDIN_FILENO);
  dup2(saved_out, STDOUT_FILENO);
  close(saved_in);
  close(saved_out);
  close(app.rfd);
  close(app.wfd);
  unsetenv("YOUGAME_STDIO");

  /* Caps that are not names are not sent. */
  CHECK(pipe(to_game) == 0 && pipe(from_game) == 0);
  saved_in = dup(STDIN_FILENO);
  saved_out = dup(STDOUT_FILENO);
  dup2(to_game[0], STDIN_FILENO);
  close(to_game[0]);
  dup2(from_game[1], STDOUT_FILENO);
  close(from_game[1]);
  app.rfd = from_game[0];
  app.wfd = to_game[1];
  app.len = 0;
  setenv("YOUGAME_STDIO", "1", 1);
  c.caps = "pads\"],\"x\":[\"";
  CHECK(yg_init(&c) == 0);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"hello\"");
  CHECK(!peer_line(&app, line, sizeof line, 150));
  yg_shutdown();
  /* One token the app can't read is left out on its own: the others, omc's "omc1:0" included, still go. */
  app.len = 0;
  c.caps = "pads, omc1:0 bad\"x  Caps, controls:12 x:1a, rumble";
  CHECK(yg_init(&c) == 0);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"hello\"");
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_STR(line, "yg {\"caps\":[\"pads\",\"omc1:0\",\"controls:12\",\"rumble\"]}");
  yg_shutdown();
  dup2(saved_in, STDIN_FILENO);
  dup2(saved_out, STDOUT_FILENO);
  close(saved_in);
  close(saved_out);
  close(app.rfd);
  close(app.wfd);
  unsetenv("YOUGAME_STDIO");
}

static void shutdown_in_callback(void *user, const yg_result *r) {
  on_result(user, r);
  yg_shutdown();
}

static void test_shutdown_inside_callback(void) {
  int to_game[2], from_game[2], saved_in, saved_out;
  char line[512];
  rec a, b;
  long long ia, ib;
  yg_config c = base_config("");
  saved_in = dup(STDIN_FILENO);
  saved_out = dup(STDOUT_FILENO);
  CHECK(pipe(to_game) == 0 && pipe(from_game) == 0);
  dup2(to_game[0], STDIN_FILENO);
  close(to_game[0]);
  dup2(from_game[1], STDOUT_FILENO);
  close(from_game[1]);
  app.rfd = from_game[0];
  app.wfd = to_game[1];
  app.len = 0;
  setenv("YOUGAME_STDIO", "1", 1);
  yg_init(&c);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  reply(&app, 1, "\"ok\":false,\"error\":\"no\"");
  memset(&a, 0, sizeof a);
  memset(&b, 0, sizeof b);
  /* Held until hello: a failed hello still lets calls go over stdio. */
  ia = yg_save_clear(shutdown_in_callback, &a);
  ib = yg_save_clear(on_result, &b);
  CHECK(a.fired == 0 && b.fired == 0);
  pump_ms(100); /* hello's refusal arrives; the held calls go */
  CHECK(peer_line(&app, line, sizeof line, 2000) && line_id(line) == ia);
  CHECK(peer_line(&app, line, sizeof line, 2000) && line_id(line) == ib);
  reply(&app, ia, "\"ok\":true,\"result\":{}");
  reply(&app, ib, "\"ok\":true,\"result\":{}");
  nap(100);
  yg_update();
  CHECK(a.fired == 1 && b.fired == 0);
  CHECK(!yg__g.inited);
  yg_update();
  CHECK(b.fired == 0);
  close(app.wfd);
  dup2(saved_in, STDIN_FILENO);
  dup2(saved_out, STDOUT_FILENO);
  close(saved_in);
  close(saved_out);
  close(app.rfd);
  unsetenv("YOUGAME_STDIO");
}

/* ------------------------------------------------------------------------------------------- */
/* Stdio under pressure: an app that floods stdin, or stops reading stdout */

static int saved_in_fd, saved_out_fd;

/* stdin and stdout become pipes to `app`. */
static void stdio_open(void) {
  int to_game[2], from_game[2];
  saved_in_fd = dup(STDIN_FILENO);
  saved_out_fd = dup(STDOUT_FILENO);
  CHECK(pipe(to_game) == 0 && pipe(from_game) == 0);
  dup2(to_game[0], STDIN_FILENO);
  close(to_game[0]);
  dup2(from_game[1], STDOUT_FILENO);
  close(from_game[1]);
  app.rfd = from_game[0];
  app.wfd = to_game[1];
  app.len = 0;
  setenv("YOUGAME_STDIO", "1", 1);
}

static void stdio_close(void) {
  close(app.wfd);
  dup2(saved_in_fd, STDIN_FILENO);
  dup2(saved_out_fd, STDOUT_FILENO);
  close(saved_in_fd);
  close(saved_out_fd);
  close(app.rfd);
  unsetenv("YOUGAME_STDIO");
}

/* Each typed call crosses the pipe exactly once and gets its structured answer on yg_update. */
static void typed_answer(rec *r, long long id, const char *type, const char *fields, const char *result) {
  char line[1024] = "", want[1024], answer[1024];
  CHECK(id > 0 && r->fired == 0);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  snprintf(want, sizeof want, "yg {\"id\":%lld,\"type\":\"%s\"%s}", id, type, fields);
  CHECK_STR(line, want);
  snprintf(answer, sizeof answer, "\"ok\":true,\"result\":%s", result);
  reply(&app, id, answer);
  pump(r, 2000);
  CHECK(r->fired == 1 && r->in_update && r->id == id && r->ok);
  CHECK_STR(r->type, type);
  CHECK_STR(r->result, result);
  memset(r, 0, sizeof *r);
}

static int chat_fired;
static void on_chat_message(void *user, const char *message) {
  char body[32];
  CHECK(user == &chat_fired && yg__g.in_update);
  CHECK(yg_json_string(message, "body", body, sizeof body) > 0);
  CHECK_STR(body, chat_fired ? "two" : "one");
  ++chat_fired;
}

static int notification_fired;
static void on_notification(void *user, const char *row) {
  CHECK(user == &chat_fired && yg__g.in_update);
  CHECK_STR(row, "{\"id\":\"n\"}");
  ++notification_fired;
}

static int invite_fired;
static void on_invite(void *user, const char *invite) {
  CHECK(user == &chat_fired && yg__g.in_update);
  CHECK_STR(invite, "{\"id\":\"i\"}");
  ++invite_fired;
}

static int checkin_fired;
static void on_tournament_checkin(void *user, const char *cup) {
  char id[32];
  CHECK(user == &chat_fired && yg__g.in_update);
  CHECK(yg_json_string(cup, "id", id, sizeof id) > 0);
  CHECK_STR(id, "c");
  ++checkin_fired;
}

static const char replay_meta[] =
  "{\"id\":\"r\",\"match\":true,\"format\":\"omr\",\"build\":{\"id\":\"old\","
  "\"sha256\":\"abc\",\"netplay_key\":\"v2\"},\"engine_release\":\"yg5\",\"receipt\":\"result\",\"size\":257}";
static int replay_fired;
static int open_lobby_fired;
static void on_open_lobby(void *user) {
  CHECK(user == &chat_fired);
  ++open_lobby_fired;
}

static void on_replay_request(void *user, const char *request) {
  CHECK(user == &chat_fired && yg__g.in_update);
  CHECK_STR(request, replay_meta);
  ++replay_fired;
  yg_replay_claim("r");
}

static void test_typed_calls(void) {
  yg_config c = base_config("");
  rec r;
  char line[512];
  long long id;
  memset(&r, 0, sizeof r);
  c.user = &chat_fired;
  c.on_notification = on_notification;
  c.on_invite = on_invite;
  c.on_chat_message = on_chat_message;
  c.on_tournament_checkin = on_tournament_checkin;
  c.on_replay_request = on_replay_request;
  c.on_open_lobby = on_open_lobby;
  stdio_open();
  CHECK(yg_init(&c) == 0);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  reply(&app, line_id(line), "\"ok\":true,\"result\":{}");
  pump_ms(100);
  CHECK(yg_ready());

  CHECK_HAS(line, "\"caps\":[\"replays\",\"openLobby\"]");
  typed_answer(&r, yg_profile_get(NULL, on_result, &r), "profileGet", "", "{}");
  typed_answer(&r, yg_profile_get("bo", on_result, &r), "profileGet", ",\"username\":\"bo\"", "{}");
  typed_answer(&r, yg_players_block("bo", on_result, &r), "playerBlock", ",\"username\":\"bo\"", "{}");
  typed_answer(&r, yg_players_unblock("bo", on_result, &r), "playerUnblock", ",\"username\":\"bo\"", "{}");
  typed_answer(&r, yg_players_report("bo", "other", "a\"b", on_result, &r), "playerReport",
               ",\"username\":\"bo\",\"reason\":\"other\",\"note\":\"a\\\"b\"", "{}");
  typed_answer(&r, yg_notifications_unread(on_result, &r), "notificationsUnread", "", "{}");
  typed_answer(&r, yg_notifications_list(10, on_result, &r), "notificationsList", ",\"limit\":10", "{}");
  {
    const char *ids[] = {"a", "b"};
    typed_answer(&r, yg_notifications_read(ids, 2, on_result, &r), "notificationsRead", ",\"ids\":[\"a\",\"b\"]", "{}");
  }
  typed_answer(&r, yg_notifications_read_all(on_result, &r), "notificationsRead", ",\"all\":true", "{}");
  typed_answer(&r, yg_presence_set("Ready", on_result, &r), "presenceSet", ",\"status\":\"Ready\"", "{}");
  peer_send(&app, "yg {\"push\":{\"type\":\"notification\",\"notification\":null}}\n");
  peer_send(&app, "yg {\"push\":{\"type\":\"notification\",\"notification\":{\"id\":\"n\"}}}\n");
  pump_ms(100);
  CHECK(notification_fired == 1);
  CHECK_STR(last_push_type, "notification");
  peer_send(&app, "yg {\"push\":{\"type\":\"openLobby\",\"friendsOnly\":false}}\n");
  peer_send(&app, "yg {\"push\":{\"type\":\"openLobby\",\"friendsOnly\":true}}\n");
  CHECK(open_lobby_fired == 0);
  pump_ms(100);
  CHECK(open_lobby_fired == 1);
  CHECK_STR(last_push_type, "openLobby");
  typed_answer(&r, yg_invites_list(on_result, &r), "invitesList", "", "{}");
  typed_answer(&r, yg_invites_accept("i", on_result, &r), "invitesAccept", ",\"invite\":\"i\"", "{}");
  typed_answer(&r, yg_invites_decline("i", on_result, &r), "invitesDecline", ",\"invite\":\"i\"", "{}");
  typed_answer(&r, yg_together_invite("ada", on_result, &r), "togetherInvite", ",\"username\":\"ada\"", "{}");
  typed_answer(&r, yg_together_join("ada", on_result, &r), "togetherJoin", ",\"username\":\"ada\"", "{}");
  push_fired = invite_fired = 0;
  peer_send(&app, "yg {\"push\":{\"type\":\"invite\",\"invite\":null}}\n");
  peer_send(&app, "yg {\"push\":{\"type\":\"invite\",\"invite\":{\"id\":\"i\"}}}\n");
  pump_ms(100);
  CHECK(invite_fired == 1 && push_fired == 2);
  CHECK_STR(last_push_type, "invite");
  typed_answer(&r, yg_friends_list(on_result, &r), "friendsList", "", "{\"friends\":[],\"incoming\":[]}");
  typed_answer(&r, yg_friends_add("ada", on_result, &r), "friendAction",
               ",\"action\":\"add\",\"username\":\"ada\"", "{\"state\":\"outgoing\"}");
  typed_answer(&r, yg_friends_accept("ada", on_result, &r), "friendAction",
               ",\"action\":\"accept\",\"username\":\"ada\"", "{\"state\":\"friends\"}");
  typed_answer(&r, yg_friends_decline("ada", on_result, &r), "friendAction",
               ",\"action\":\"decline\",\"username\":\"ada\"", "{\"state\":\"none\"}");
  typed_answer(&r, yg_friends_cancel("ada", on_result, &r), "friendAction",
               ",\"action\":\"cancel\",\"username\":\"ada\"", "{\"state\":\"none\"}");
  typed_answer(&r, yg_friends_remove("ada", on_result, &r), "friendAction",
               ",\"action\":\"remove\",\"username\":\"ada\"", "{\"state\":\"none\"}");
  typed_answer(&r, yg_get_rank("duel", 1, on_result, &r), "mpRank",
               ",\"standing\":true,\"mode\":\"duel\",\"history\":true", "{\"me\":{\"rating\":1500,\"history\":[]}}");
  typed_answer(&r, yg_get_rank(NULL, 0, on_result, &r), "mpRank", ",\"standing\":true", "{\"me\":null}");
  typed_answer(&r, yg_chat_messages(NULL, NULL, 1, on_result, &r), "gameChat",
               ",\"live\":true", "{\"messages\":[],\"live\":true}");
  typed_answer(&r, yg_chat_messages("a", "b", 0, on_result, &r), "gameChat", ",\"before\":\"a\"", "{\"older\":\"c\"}");
  typed_answer(&r, yg_chat_messages("", "b", 0, on_result, &r), "gameChat", ",\"after\":\"b\"", "{\"newer\":\"c\"}");
  typed_answer(&r, yg_chat_send("a\"b\\c\n", on_result, &r), "gameChatSend",
               ",\"body\":\"a\\\"b\\\\c\\n\"", "{\"message\":{\"id\":\"m\"}}");
  push_fired = chat_fired = 0;
  peer_send(&app, "yg {\"push\":{\"type\":\"gameChat\",\"messages\":[{\"body\":\"one\"},null,{\"body\":\"two\"}]}}\n");
  peer_send(&app, "yg {\"push\":{\"type\":\"gameChat\",\"removed\":\"m\"}}\n");
  pump_ms(100);
  CHECK(chat_fired == 2 && push_fired == 2);
  CHECK_STR(last_push_type, "gameChat");
  CHECK_HAS(last_push_json, "\"removed\":\"m\"");

  typed_answer(&r, yg_tournaments_list("open", on_result, &r), "tournamentsList", ",\"state\":\"open\"", "{\"cups\":[]}");
  typed_answer(&r, yg_tournaments_list(NULL, on_result, &r), "tournamentsList", "", "{\"cups\":[]}");
  typed_answer(&r, yg_tournaments_mine(on_result, &r), "tournamentsMine", "", "{\"cups\":[{\"id\":\"c\"}]}");
  typed_answer(&r, yg_tournaments_get("c", on_result, &r), "tournamentsGet", ",\"cup\":\"c\"",
               "{\"id\":\"c\",\"checkIn\":{\"minutes\":10},\"players\":[{\"checkedIn\":true}],\"you\":{\"checkedIn\":true}}");
  typed_answer(&r, yg_tournaments_join("c", "v1", on_result, &r), "tournamentsJoin",
               ",\"cup\":\"c\",\"notice\":\"v1\"", "{\"you\":{\"joined\":true}}");
  typed_answer(&r, yg_tournaments_join("c", NULL, on_result, &r), "tournamentsJoin", ",\"cup\":\"c\"", "{\"id\":\"c\"}");
  typed_answer(&r, yg_tournaments_leave("c", on_result, &r), "tournamentsLeave", ",\"cup\":\"c\"", "{\"you\":{\"joined\":false}}");
  typed_answer(&r, yg_tournaments_play("c", on_result, &r), "tournamentsPlay", ",\"cup\":\"c\"", "{\"room\":\"abc123\"}");
  typed_answer(&r, yg_tournaments_spectate("c", "m", on_result, &r), "tournamentsSpectate",
               ",\"cup\":\"c\",\"match\":\"m\"", "{\"watch\":\"/watch/abc123\"}");
  typed_answer(&r, yg_tournaments_rules(on_result, &r), "tournamentsRules", "", "{\"canHost\":true,\"formats\":[\"single\"]}");
  typed_answer(&r, yg_tournaments_create("Open", NULL, on_result, &r), "tournamentsCreate",
               ",\"name\":\"Open\"", "{\"id\":\"c\"}");
  {
    yg_tournament_options options = {"2027-01-02T12:00:00Z", 5, 8, 1, "double", 1, "{\n \"bestOf\": 3}"};
    typed_answer(&r, yg_tournaments_create("A\"B", &options, on_result, &r), "tournamentsCreate",
                 ",\"name\":\"A\\\"B\",\"startsAt\":\"2027-01-02T12:00:00Z\",\"seatMinutes\":5,\"max\":8,"
                 "\"private\":true,\"format\":\"double\",\"grandReset\":false,\"rules\":{\"bestOf\":3}", "{\"id\":\"c\"}");
    options.rules_json = "[],\"max\":4";
    id = yg_tournaments_create("Cup", &options, on_result, &r);
    pump(&r, 2000);
    CHECK(r.fired == 1 && r.in_update && r.id == id && !r.ok);
    CHECK_STR(r.type, "tournamentsCreate");
    memset(&r, 0, sizeof r);
  }
  typed_answer(&r, yg_tournaments_start("c", on_result, &r), "tournamentsStart", ",\"cup\":\"c\"", "{\"ok\":true}");
  typed_answer(&r, yg_tournaments_cancel("c", on_result, &r), "tournamentsCancel", ",\"cup\":\"c\"", "{\"ok\":true}");
  typed_answer(&r, yg_tournaments_invite("c", "ada", on_result, &r), "tournamentsInvite",
               ",\"cup\":\"c\",\"user\":\"ada\"", "{\"ok\":true,\"notified\":false}");
  typed_answer(&r, yg_tournaments_uninvite("c", "ada", on_result, &r), "tournamentsUninvite",
               ",\"cup\":\"c\",\"user\":\"ada\"", "{\"ok\":true}");
  typed_answer(&r, yg_tournaments_set_result("c", "m", 2, on_result, &r), "tournamentsSetResult",
               ",\"cup\":\"c\",\"match\":\"m\",\"winner\":2", "{\"ok\":true}");
  typed_answer(&r, yg_tournaments_cheer("c", "m", on_result, &r), "tournamentsCheer",
               ",\"cup\":\"c\",\"match\":\"m\"", "{\"total\":5}");
  typed_answer(&r, yg_tournaments_cheers("c", on_result, &r), "tournamentsCheers",
               ",\"cup\":\"c\"", "{\"totals\":{\"m\":5}}");
  typed_answer(&r, yg_tournaments_chat("c", NULL, NULL, on_result, &r), "tournamentsChat",
               ",\"cup\":\"c\"", "{\"messages\":[]}");
  typed_answer(&r, yg_tournaments_chat("c", "a", "b", on_result, &r), "tournamentsChat",
               ",\"cup\":\"c\",\"before\":\"a\"", "{\"older\":\"o\"}");
  typed_answer(&r, yg_tournaments_chat("c", NULL, "b", on_result, &r), "tournamentsChat",
               ",\"cup\":\"c\",\"after\":\"b\"", "{\"newer\":\"n\"}");
  typed_answer(&r, yg_tournaments_chat_send("c", "a\"b\n", on_result, &r), "tournamentsChatSend",
               ",\"cup\":\"c\",\"body\":\"a\\\"b\\n\"", "{\"message\":{\"id\":\"m\"}}");
  push_fired = checkin_fired = 0;
  peer_send(&app, "yg {\"push\":{\"type\":\"checkin\",\"cup\":null}}\n");
  peer_send(&app, "yg {\"push\":{\"type\":\"checkin\",\"cup\":{\"id\":\"c\"}}}\n");
  pump_ms(100);
  CHECK(checkin_fired == 1 && push_fired == 2);
  CHECK_STR(last_push_type, "checkin");
  CHECK_HAS(last_push_json, "\"cup\":{\"id\":\"c\"}");
  typed_answer(&r, yg_tournaments_check_in("c", on_result, &r), "tournamentsCheckIn",
               ",\"cup\":\"c\"", "{\"checkedIn\":true}");
  /* Unreal supplies the same logical {id} body on both platforms. */
  typed_answer(&r, yg_call("tournamentsCheckIn", "{\"id\":\"c\"}", 0, on_result, &r), "tournamentsCheckIn",
               ",\"cup\":\"c\"", "{\"checkedIn\":true}");
  {
    const char *codes[] = {"not_joined", "window_closed", "not_open"};
    size_t i;
    for (i = 0; i < sizeof codes / sizeof codes[0]; ++i) {
      id = yg_tournaments_check_in("c", on_result, &r);
      CHECK(peer_line(&app, line, sizeof line, 2000) && line_id(line) == id);
      snprintf(line, sizeof line, "\"ok\":false,\"code\":\"%s\",\"error\":\"Refused\"", codes[i]);
      reply(&app, id, line);
      pump(&r, 2000);
      CHECK(r.fired == 1 && r.in_update && !r.ok && r.id == id);
      CHECK_STR(r.code, codes[i]);
      memset(&r, 0, sizeof r);
    }
  }
  peer_send(&app, "yg {\"push\":{\"type\":\"replayRequest\",\"id\":null}}\n");
  {
    char line[512];
    snprintf(line, sizeof line, "yg {\"push\":{\"type\":\"replayRequest\",%s}\n", replay_meta + 1);
    peer_send(&app, line);
  }
  pump_ms(100);
  CHECK(replay_fired == 1);
  CHECK_STR(last_push_type, "replayRequest");
  CHECK(peer_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"replayClaim\",\"replayId\":\"r\"");
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"claimed\":true}");
  typed_answer(&r, yg_call("replayClaim", "{\"id\":\"r\"}", 2, on_result, &r), "replayClaim",
               ",\"replayId\":\"r\"", "{\"claimed\":true}");
  typed_answer(&r, yg_live_list("toy", NULL, NULL, "a", on_result, &r), "liveList", ",\"game\":\"toy\",\"after\":\"a\"", "{}");
  typed_answer(&r, yg_live_watch_match("m", on_result, &r), "liveWatch", ",\"match\":\"m\"", "{}");
  typed_answer(&r, yg_tournaments_report("c","p","r",on_result,&r), "tournamentsReport", ",\"cup\":\"c\",\"match\":\"p\",\"receipt\":\"r\"", "{}");
  typed_answer(&r, yg_replay_list_shared("toy",NULL,NULL,NULL,NULL,on_result,&r), "replayList", ",\"scope\":\"shared\",\"game\":\"toy\"", "{}");
  typed_answer(&r, yg_replay_list(on_result, &r), "replayList", "", "{\"replays\":[{\"id\":\"r\"}]}");
  typed_answer(&r, yg_replay_read("r", on_result, &r), "replayRead", ",\"replayId\":\"r\"", "{\"replay\":{\"frames\":[1]}}");
  typed_answer(&r, yg_live_watch("abc123", on_result, &r), "liveWatch", ",\"room\":\"abc123\"", "{\"room\":\"abc123\"}");
  typed_answer(&r, yg_friends_live(on_result, &r), "friendsLive", "", "{\"matches\":[]}");

  id = yg_friends_add("ada", on_result, &r);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  reply(&app, id, "\"ok\":false,\"code\":\"cancelled\",\"error\":\"Declined\"");
  pump(&r, 2000);
  CHECK(r.fired == 1 && r.in_update && !r.ok && !*r.result);
  CHECK_STR(r.code, "cancelled");
  yg_shutdown();
  stdio_close();
}

/* Until the thread has read everything written to its stdin, and a little more. */
static void wait_stdin_drained(void) {
  int left = 1, tries = 0;
  while (left > 0 && tries++ < 2000) {
    if (ioctl(STDIN_FILENO, FIONREAD, &left) != 0) break;
    if (left > 0) nap(5);
  }
  nap(200);
}

static void flood(const char *unit, size_t unit_len, size_t times) {
  static char chunk[65536];
  size_t per = sizeof chunk / unit_len, i, n;
  ssize_t w;
  for (i = 0; i < per; ++i) memcpy(chunk + i * unit_len, unit, unit_len);
  while (times > 0) {
    n = (times < per ? times : per) * unit_len;
    times -= n / unit_len;
    for (i = 0; i < n; i += (size_t)w) {
      w = write(app.wfd, chunk + i, n - i);
      if (w < 0 && errno == EINTR) w = 0;
      else if (w <= 0) return;
    }
  }
}

static void test_inbox_flood(void) {
  char line[512];
  yg_config c = base_config("");
  yg__event *e;
  size_t real = 0, counted = 0, events = 0;
  long dropped;
  int rounds = 0;
  c.on_line = NULL; /* 600k callbacks are not the point */
  stdio_open();
  CHECK(yg_init(&c) == 0);
  CHECK(peer_line(&app, line, sizeof line, 2000));
  yg_update(); /* yg_init's log lines */

  /* 2 MiB of empty lines: nothing is queued for them. */
  flood("\n", 1, (size_t)2 * 1024 * 1024);
  wait_stdin_drained();
  yg__lock();
  for (e = yg__g.in_head, events = 0; e; e = e->next) ++events;
  yg__unlock();
  CHECK(events == 0);

  /* 2M one-byte lines without a yg_update: what they really take stays under the cap. */
  flood("a\n", 2, (size_t)2 * 1024 * 1024);
  wait_stdin_drained();
  yg__lock();
  for (e = yg__g.in_head, events = 0; e; e = e->next) {
    ++events;
    real += e->len + 1 + sizeof *e; /* the two allocations, without the allocator's own slack */
    counted += yg__event_cost(e->len);
  }
  dropped = yg__g.in_dropped;
  CHECK(counted == yg__g.in_bytes);
  yg__unlock();
  if (getenv("YG_TEST_VERBOSE")) fprintf(stderr, "  flood: %zu events, %zu bytes, %ld dropped\n", events, real, dropped);
  CHECK(events > 0 && events < (size_t)2 * 1024 * 1024);
  CHECK(real <= YG__INBOX_MAX);
  CHECK(dropped > 0);

  /* Read out, the queue's count returns to nothing. */
  while (yg__g.in_head && rounds++ < 10000) yg_update();
  yg__lock();
  CHECK(yg__g.in_head == NULL && yg__g.in_bytes == 0);
  yg__unlock();
  yg_shutdown();
  stdio_close();
}

static double shutdown_took;
static void on_alarm(int sig) {
  static const char m[] = "FAIL: yg_shutdown was still blocked after 5 s\n";
  (void)sig;
  if (write(2, m, sizeof m - 1) < 0) _exit(1);
  _exit(1);
}

/* Bytes the app finds on stdout until none come for 300 ms, appended to out. */
static size_t drain_app(char *out, size_t size) {
  size_t len = 0;
  ssize_t got;
  struct pollfd pf;
  char tmp[65536];
  for (;;) {
    pf.fd = app.rfd;
    pf.events = POLLIN;
    pf.revents = 0;
    if (poll(&pf, 1, 300) <= 0) break;
    got = read(app.rfd, tmp, sizeof tmp);
    if (got <= 0) break;
    if (len + (size_t)got < size) {
      memcpy(out + len, tmp, (size_t)got);
      len += (size_t)got;
    }
  }
  if (len < size) out[len] = 0;
  return len;
}

static int contains(const char *hay, size_t n, const char *needle) {
  size_t m = strlen(needle), i;
  for (i = 0; i + m <= n; ++i)
    if (!memcmp(hay + i, needle, m)) return 1;
  return 0;
}

static void test_blocked_stdout(void) {
  static char big[60001], board[16384], seen[1 << 20];
  char line[512];
  yg_config c = base_config("");
  rec f, b, p, busy;
  long long id;
  int i, before, wrote_all = 1;
  size_t n, len;
  double t0;
  for (i = 0; i < 60000; ++i) big[i] = 'a';
  big[60000] = 0;
  stdio_open();

  /* yg_init's own log lines wait for yg_update: config.log never runs inside yg_init. */
  before = log_count;
  CHECK(yg_init(&c) == 0);
  CHECK(log_count == before);
  yg_update();
  CHECK(log_count > before);

  CHECK(peer_line(&app, line, sizeof line, 2000));
  reply(&app, 1, "\"ok\":true,\"result\":{\"player\":{\"id\":\"p\",\"name\":\"Ada\"}}");
  pump_ms(50);
  CHECK(yg_ready());

  /* {"opened":false} with no reason: the app answers at most one sheet a minute. */
  memset(&f, 0, sizeof f);
  id = yg_open_feedback(YG_FEEDBACK_BUG, NULL, on_result, &f);
  CHECK(peer_line(&app, line, sizeof line, 2000) && line_id(line) == id);
  reply(&app, id, "\"ok\":true,\"result\":{\"opened\":false}");
  pump(&f, 2000);
  CHECK(f.fired == 1 && f.ok && !f.opened && f.reason == YG_REASON_UNKNOWN && !f.in_browser);
  CHECK_STR(f.msg, "");

  /* At most 100 leaderboard rows are kept, whatever the answer holds. */
  memset(&b, 0, sizeof b);
  id = yg_leaderboard(YG_PERIOD_ALL, 100, 0, on_result, &b);
  CHECK(peer_line(&app, line, sizeof line, 2000) && line_id(line) == id);
  len = (size_t)snprintf(board, sizeof board, "yg {\"re\":%lld,\"ok\":true,\"result\":{\"entries\":[", id);
  for (i = 0; i < 150; ++i)
    len += (size_t)snprintf(board + len, sizeof board - len, "%s{\"rank\":%d,\"name\":\"n\",\"score\":%d}",
                            i ? "," : "", i + 1, 1000 - i);
  snprintf(board + len, sizeof board - len, "]}}\n");
  peer_send(&app, board);
  pump(&b, 2000);
  CHECK(b.fired == 1 && b.ok && b.count == 100 && b.e0score == 1000);

  /* The app stops reading: 480 KB of lines fill its pipe. */
  for (i = 0; i < 8; ++i)
    if (yg_write_line(big, 60000) != 0) wrote_all = 0;
  CHECK(wrote_all);
  nap(300);

  /* Its answers and `embed quit` still get read while the write waits. */
  quit_fired = 0;
  peer_send(&app, "embed quit\n");
  pump_ms(300);
  CHECK(quit_fired == 1);

  /* A call that expires before its line went out is never sent. */
  memset(&p, 0, sizeof p);
  yg_call("ping", NULL, 0.2, on_result, &p);
  pump(&p, 2000);
  CHECK(p.fired == 1 && !p.ok);
  CHECK_STR(p.code, "noAnswer");

  /* Over the queue's cap, a call answers "busy" and a raw line is refused. */
  yg__test_outbox_max = 1000;
  memset(&busy, 0, sizeof busy);
  yg_call("pong", NULL, 5, on_result, &busy);
  pump(&busy, 500);
  CHECK(busy.fired == 1 && !busy.ok);
  CHECK_STR(busy.code, "busy");
  CHECK(yg_write_line("yg {\"x\":1}", 10) == -1);
  yg__test_outbox_max = 0;

  /* The app reads again: the big lines arrive, the expired and refused ones never do. */
  n = drain_app(seen, sizeof seen);
  CHECK(n >= (size_t)8 * 60001);
  CHECK(!contains(seen, n, "\"ping\""));
  CHECK(!contains(seen, n, "\"pong\""));
  CHECK(!contains(seen, n, "{\"x\":1}"));
  yg__lock();
  CHECK(yg__g.out_head == NULL && yg__g.out_bytes == 0);
  yg__unlock();

  /* Blocked again, yg_shutdown still returns at once (POSIX) or within about 2 s (Windows). */
  for (i = 0; i < 8; ++i) yg_write_line(big, 60000);
  nap(300);
  signal(SIGALRM, on_alarm);
  alarm(5);
  t0 = yg__now();
  yg_shutdown();
  alarm(0);
  signal(SIGALRM, SIG_DFL);
  shutdown_took = yg__now() - t0;
  CHECK(shutdown_took < 2.5);
  CHECK(!yg__g.inited);
  stdio_close();
}

/* ------------------------------------------------------------------------------------------- */
/* The local channel (unix socket), against a fake YouGame app in this process */

static char sock_dir[64], sock_path[128];

static int listen_socket(void) {
  struct sockaddr_un addr;
  int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  memset(&addr, 0, sizeof addr);
  addr.sun_family = AF_UNIX;
  strcpy(addr.sun_path, sock_path);
  unlink(sock_path);
  if (fd < 0 || bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(fd, 4) != 0) {
    fprintf(stderr, "cannot listen on %s: %s\n", sock_path, strerror(errno));
    if (fd >= 0) close(fd);
    return -1;
  }
  return fd;
}

/* While yg_update keeps running: the next connection, or -1. */
static int accept_one(int lfd, int ms) {
  double end = yg__now() + ms / 1000.0;
  struct pollfd pf;
  while (yg__now() < end) {
    yg_update();
    pf.fd = lfd;
    pf.events = POLLIN;
    pf.revents = 0;
    if (poll(&pf, 1, 10) == 1) return accept(lfd, NULL, NULL);
  }
  return -1;
}

/* A line from the game while yg_update keeps running. */
static int game_line(peer *p, char *out, size_t size, int ms) {
  double end = yg__now() + ms / 1000.0;
  while (yg__now() < end) {
    yg_update();
    if (peer_line(p, out, size, 10)) return 1;
  }
  return 0;
}

static void test_local(void) {
  rec f, r, h, big, gone, held, wait;
  char line[8192];
  int lfd, cfd;
  long long gen, nid, hid;
  yg_config c;
  char *body;

  unsetenv("YOUGAME_STDIO");
  unsetenv("YOUGAME_BRIDGE");
  unsetenv("YOUGAME_TOKEN");
  yg__test_socket_root = ".";
  yg__test_open_url = fake_open;
  snprintf(sock_dir, sizeof sock_dir, "./yougame-%lu", (unsigned long)getuid());
  snprintf(sock_path, sizeof sock_path, "%s/sdk-v1.sock", sock_dir);
  unlink(sock_path);
  rmdir(sock_dir);

  /* 1. Started alone with a slug and no app: feedback opens the page in the browser. */
  c = base_config("my-game");
  open_count = 0;
  yg_init(&c);
  CHECK(yg_transport_kind() == YG_TRANSPORT_LOCAL);
  CHECK(yg_started_by() == YG_STARTED_ALONE);
  CHECK(!yg_connected());
  memset(&f, 0, sizeof f);
  yg_open_feedback(YG_FEEDBACK_BUG, "draft words stay here", on_result, &f);
  pump(&f, 3000);
  CHECK(f.fired == 1 && f.in_update);
  CHECK(f.opened && f.in_browser && f.reason == YG_REASON_NONE);
  CHECK(open_count == 1);
  CHECK_STR(opened_url, "https://yougame.co/g/my-game?feedback=bug"); /* no draft in the address */
  CHECK(yg_should_show_feedback_button());
  /* The opener failed: the answer says not available, and it is not tried twice. */
  open_result = 0;
  yg__test_probe_cooldown = 0;
  memset(&f, 0, sizeof f);
  yg_open_feedback(YG_FEEDBACK_ASK, NULL, on_result, &f);
  pump(&f, 3000);
  CHECK(f.fired == 1 && !f.opened && !f.in_browser && f.reason == YG_REASON_NOT_AVAILABLE);
  CHECK(open_count == 2);
  CHECK_STR(opened_url, "https://yougame.co/g/my-game?feedback=1");
  open_result = 1;
  /* Another call within 5 s of the last look does not look again. */
  yg__test_probe_cooldown = -1;
  pump_ms(100);
  gen = yg__g.local_gen;
  memset(&r, 0, sizeof r);
  yg_request_name(on_result, &r);
  pump(&r, 1000);
  CHECK_STR(r.code, "notAvailable");
  CHECK(yg__g.local_gen == gen);
  /* A look that found nothing keeps yg_update looking on its own (the game started first). */
  CHECK(yg__g.relook);
  yg_shutdown();

  /* 1a. A staging build (config.staging = 1) started alone: the feedback page is on staging, and a
   * feedback_site it names still wins. */
  c = base_config("my-game");
  c.staging = 1;
  open_count = 0;
  yg__test_probe_cooldown = 0; /* look for the app right away, as case 1 did */
  yg_init(&c);
  memset(&f, 0, sizeof f);
  yg_open_feedback(YG_FEEDBACK_BUG, NULL, on_result, &f);
  pump(&f, 3000);
  CHECK(f.opened && f.in_browser && open_count == 1);
  CHECK_STR(opened_url, "https://staging.yougame.co/g/my-game?feedback=bug");
  yg_shutdown();
  c.feedback_site = "https://example.test";
  yg_init(&c);
  memset(&f, 0, sizeof f);
  yg_open_feedback(YG_FEEDBACK_BUG, NULL, on_result, &f);
  pump(&f, 3000);
  CHECK_STR(opened_url, "https://example.test/g/my-game?feedback=bug");
  yg_shutdown();
  c.feedback_site = NULL;
  c.staging = 0;
  yg__test_probe_cooldown = -1;

  /* 1b. Started before the app: once the app opens, yg_update finds it with no call of its own,
   * and a failed look while already looking never stretches the 5 minutes. */
  c = base_config("my-game");
  yg_init(&c);
  pump_ms(100);
  CHECK(!yg_connected() && yg__g.relook);
  {
    double until = yg__g.relook_until;
    long long gen_before = yg__g.local_gen;
    yg__test_relook_every = 0;
    pump_ms(50);
    CHECK(yg__g.local_gen > gen_before); /* it did look again */
    CHECK(!yg_connected() && yg__g.relook && yg__g.relook_until == until);
  }
  CHECK(mkdir(sock_dir, 0700) == 0);
  chmod(sock_dir, 0700);
  lfd = listen_socket();
  CHECK(lfd >= 0);
  pump_ms(50);
  cfd = accept_one(lfd, 3000);
  CHECK(cfd >= 0);
  {
    peer p1;
    memset(&p1, 0, sizeof p1);
    p1.rfd = p1.wfd = cfd;
    CHECK(game_line(&p1, line, sizeof line, 3000));
    CHECK_HAS(line, "\"type\":\"hello\"");
    reply(&p1, line_id(line), "\"ok\":true,\"result\":{\"started\":\"outside\",\"player\":{\"id\":\"p\",\"name\":\"Bo\"}}");
  }
  pump_ms(100);
  CHECK(yg_connected() && !yg__g.relook);
  yg__test_relook_every = -1;
  yg_shutdown();
  close(cfd);
  close(lfd);
  unlink(sock_path);
  rmdir(sock_dir);

  /* 1c. Only the production app is open and the build is set to staging: it never connects to it. */
  CHECK(mkdir(sock_dir, 0700) == 0);
  chmod(sock_dir, 0700);
  lfd = listen_socket();
  CHECK(lfd >= 0);
  c = base_config("my-game");
  c.staging = 1;
  yg__test_probe_cooldown = 0;
  yg_init(&c);
  pump_ms(200);
  cfd = accept_one(lfd, 300);
  CHECK(cfd < 0);
  CHECK(!yg_connected());
  yg_shutdown();
  if (cfd >= 0) close(cfd);
  close(lfd);
  unlink(sock_path);
  rmdir(sock_dir);
  yg__test_probe_cooldown = -1;

  /* 2. The app is open: a socket in a user-only folder. */
  CHECK(mkdir(sock_dir, 0700) == 0);
  chmod(sock_dir, 0700);
  lfd = listen_socket();
  CHECK(lfd >= 0);
  c = base_config("my-game");
  c.game_version = "  2.0\x07-beta ";
  yg__test_probe_cooldown = 0;
  yg_init(&c);
  memset(&h, 0, sizeof h);
  nid = yg_request_name(on_result, &h); /* held until hello */
  cfd = accept_one(lfd, 3000);
  CHECK(cfd >= 0);
  app.rfd = app.wfd = cfd;
  app.len = 0;
  CHECK(game_line(&app, line, sizeof line, 3000));
  hid = line_id(line);
  CHECK(hid > nid);
#ifdef YOUGAME_TEST_BUILD
  CHECK_HAS(line, "\"type\":\"hello\",\"v\":\"0.1.0\",\"engine\":\"native\",\"game\":\"my-game\",\"version\":\"2.0-beta\",\"channel\":1,\"testBuild\":true}");
#else
  CHECK_HAS(line, "\"type\":\"hello\",\"v\":\"0.1.0\",\"engine\":\"native\",\"game\":\"my-game\",\"version\":\"2.0-beta\",\"channel\":1}");
#endif
  CHECK(!game_line(&app, line, sizeof line, 100)); /* requestName waits */
  CHECK(!yg_connected());
  reply(&app, hid, "\"ok\":true,\"result\":{\"started\":\"outside\",\"player\":{\"id\":\"p\",\"name\":\"Bo\"},\"nameShared\":false}");
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK(line_id(line) == nid);
  CHECK(yg_connected() && yg_ready());
  CHECK_STR(yg_player_name(), "Bo");
  reply(&app, nid, "\"ok\":true,\"result\":{\"shared\":true,\"player\":{\"id\":\"p\",\"name\":\"Bo B\"}}");
  pump(&h, 2000);
  CHECK(h.ok && h.shared);
  CHECK_STR(h.name, "Bo B");
  CHECK_STR(yg_player_name(), "Bo B");

  /* This app's hello named no lineMax (an older app): over 64 KB is refused here with tooLong,
   * never sent (that app closes the channel on a longer line); a 66 KB request too. */
  CHECK(yg__g.local_line_max == 64 * 1024);
  body = (char *)malloc(70100);
  strcpy(body, "{\"s\":\"");
  memset(body + 6, 'x', 66000);
  strcpy(body + 66006, "\"}");
  memset(&big, 0, sizeof big);
  yg_call("bigThing", body, 0, on_result, &big);
  pump(&big, 1000);
  CHECK_STR(big.code, "tooLong");
  CHECK_STR(big.error, "The request is longer than this YouGame app's local channel takes (64 KB): update YouGame");
  CHECK(!game_line(&app, line, sizeof line, 50));
  CHECK(yg_write_line(body, strlen(body)) == -1);
  memset(body + 6, 'x', 70000);
  strcpy(body + 70006, "\"}");
  memset(&big, 0, sizeof big);
  yg_call("bigThing", body, 0, on_result, &big);
  pump(&big, 1000);
  CHECK_STR(big.code, "tooLong");
  free(body);
  CHECK(!game_line(&app, line, sizeof line, 50));
  CHECK(yg_connected());
  /* embed lines mean nothing here. */
  quit_fired = 0;
  peer_send(&app, "embed quit\n");
  pump_ms(100);
  CHECK(quit_fired == 0);
  /* A line longer than 1 MB from the app is dropped whole; the next one still lands. */
  {
    char *huge = (char *)malloc(1100000);
    memset(huge, 'z', 1099998);
    huge[1099998] = '\n';
    huge[1099999] = 0;
    peer_send(&app, huge);
    free(huge);
  }
  memset(&r, 0, sizeof r);
  nid = yg_save_clear(on_result, &r);
  CHECK(game_line(&app, line, sizeof line, 3000));
  reply(&app, nid, "\"ok\":true,\"result\":{\"cloud\":true}");
  pump(&r, 3000);
  CHECK(r.fired == 1 && r.ok && r.cloud);

  /* The app goes away: what was asked fails; the next call looks again. */
  memset(&gone, 0, sizeof gone);
  yg_save_load(on_result, &gone);
  CHECK(game_line(&app, line, sizeof line, 3000));
  close(cfd);
  pump(&gone, 3000);
  CHECK_STR(gone.code, "noAnswer");
  CHECK_STR(gone.error, "YouGame closed the channel");
  CHECK(!yg_connected());
  CHECK(yg__g.relook);
  /* While the app is down (restarting to update), its looks fail and it keeps looking. */
  close(lfd);
  unlink(sock_path);
  yg__test_relook_every = 0;
  pump_ms(50);
  CHECK(!yg_connected() && yg__g.relook);
  /* ...and once the app is back, yg_update finds it on its own, with no call: the game
   * reconnects and hears the player. */
  lfd = listen_socket();
  CHECK(lfd >= 0);
  pump_ms(50);
  cfd = accept_one(lfd, 3000);
  CHECK(cfd >= 0);
  app.rfd = app.wfd = cfd;
  app.len = 0;
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK_HAS(line, "\"type\":\"hello\"");
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"started\":\"outside\",\"player\":{\"id\":\"p\",\"name\":\"Bo\"}}");
  pump_ms(100);
  CHECK(yg_connected() && !yg__g.relook);
  /* Gone again, past the 5 minutes: it keeps looking on its own, at the slow pace (not the 5 s one),
   * and finds the app when it is back. */
  yg__test_relook_every = -1;
  close(cfd);
  pump_ms(100);
  CHECK(!yg_connected() && yg__g.relook);
  yg__g.relook_until = yg__now() - 1;
  yg__g.last_probe_at = yg__now();
  yg__test_relook_every = 0;
  pump_ms(50);
  CHECK(yg__g.relook && yg__g.local_state == YG__IDLE);
  CHECK(accept_one(lfd, 200) < 0);
  yg__test_relook_slow = 0;
  pump_ms(50);
  cfd = accept_one(lfd, 3000);
  CHECK(cfd >= 0);
  app.rfd = app.wfd = cfd;
  app.len = 0;
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK_HAS(line, "\"type\":\"hello\"");
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"started\":\"outside\",\"player\":{\"id\":\"p\",\"name\":\"Bo\"}}");
  pump_ms(100);
  CHECK(yg_connected() && !yg__g.relook);
  yg__test_relook_every = -1;
  yg__test_relook_slow = -1;
  close(cfd);
  pump_ms(100);
  CHECK(!yg_connected() && yg__g.relook);

  /* 2b. An app whose hello says it takes longer lines (lineMax, local-channel.ts): a 66 KB
   * request is sent, over 68 KB is still refused here. A lineMax past 68 KB is held to 68 KB. */
  memset(&held, 0, sizeof held);
  yg_save_load(on_result, &held);
  cfd = accept_one(lfd, 3000);
  CHECK(cfd >= 0);
  app.rfd = app.wfd = cfd;
  app.len = 0;
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK_HAS(line, "\"type\":\"hello\"");
  CHECK(yg__g.local_line_max == 64 * 1024); /* every new look starts at the old limit */
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"started\":\"outside\",\"player\":{\"id\":\"p\",\"name\":\"Bo\"},\"lineMax\":204800}");
  CHECK(game_line(&app, line, sizeof line, 3000)); /* the held saveLoad */
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"cloud\":true,\"save\":null}");
  pump(&held, 3000);
  CHECK(held.fired == 1 && held.ok);
  CHECK(yg__g.local_line_max == 200 * 1024);
  body = (char *)malloc(210100);
  strcpy(body, "{\"s\":\"");
  memset(body + 6, 'x', 66000);
  strcpy(body + 66006, "\"}");
  memset(&big, 0, sizeof big);
  nid = yg_call("bigThing", body, 0, on_result, &big);
  {
    char *whole = (char *)malloc(80000); /* the whole line, so its id reads */
    CHECK(game_line(&app, whole, 80000, 3000));
    CHECK(strlen(whole) > 64 * 1024 && line_id(whole) == nid);
    free(whole);
  }
  reply(&app, nid, "\"ok\":true,\"result\":{}");
  pump(&big, 3000);
  CHECK(big.fired == 1 && big.ok);
  memset(body + 6, 'x', 210000);
  strcpy(body + 210006, "\"}");
  memset(&big, 0, sizeof big);
  yg_call("bigThing", body, 0, on_result, &big);
  pump(&big, 1000);
  CHECK_STR(big.code, "tooLong");
  CHECK_STR(big.error, "The request is longer than YouGame's local channel takes (200 KB)");
  free(body);
  CHECK(!game_line(&app, line, sizeof line, 50));
  memset(&gone, 0, sizeof gone);
  yg_save_load(on_result, &gone);
  CHECK(game_line(&app, line, sizeof line, 3000));
  close(cfd);
  pump(&gone, 3000);
  CHECK_STR(gone.code, "noAnswer");
  CHECK(!yg_connected());

  /* 3. hello refused: held calls answer not available. */
  gen = yg__g.local_gen;
  memset(&held, 0, sizeof held);
  yg_save_load(on_result, &held);
  CHECK(yg__g.local_gen == gen + 1);
  cfd = accept_one(lfd, 3000);
  CHECK(cfd >= 0);
  app.rfd = app.wfd = cfd;
  app.len = 0;
  CHECK(game_line(&app, line, sizeof line, 3000));
  reply(&app, line_id(line), "\"ok\":false,\"error\":\"Not this game\",\"code\":\"unknownGame\"");
  pump(&held, 3000);
  CHECK(held.fired == 1);
  CHECK_STR(held.code, "notAvailable");
  CHECK(!yg_connected());
  close(cfd);

  /* 4. hello never answered: after the hello timeout, held calls answer not available. */
  yg__test_local_hello_timeout = 0.3;
  memset(&wait, 0, sizeof wait);
  yg_save_load(on_result, &wait);
  cfd = accept_one(lfd, 3000);
  CHECK(cfd >= 0);
  app.rfd = app.wfd = cfd;
  app.len = 0;
  CHECK(game_line(&app, line, sizeof line, 3000));
  pump(&wait, 3000);
  CHECK(wait.fired == 1);
  CHECK_STR(wait.code, "notAvailable");
  CHECK(yg__g.relook); /* it may only be slow: the next look, on its own, connects */
  close(cfd);
  yg__test_local_hello_timeout = 0;
  yg__test_relook_every = 0;
  yg_update();
  cfd = accept_one(lfd, 3000);
  CHECK(cfd >= 0);
  app.rfd = app.wfd = cfd;
  app.len = 0;
  {
    double t = yg__now();
    int n;
    for (n = 0; n == 0 && yg__now() - t < 3; ) {
      yg_update();
      n = game_line(&app, line, sizeof line, 20);
    }
    CHECK(n);
    reply(&app, line_id(line), "\"ok\":true,\"result\":{}");
    for (t = yg__now(); !yg_connected() && yg__now() - t < 3; ) yg_update();
  }
  CHECK(yg_connected() && !yg__g.relook);
  yg__test_relook_every = -1;
  close(cfd);
  yg_shutdown();

  /* 5. A folder others can enter is not YouGame's: never connected. */
  chmod(sock_dir, 0755);
  c = base_config("my-game");
  yg_init(&c);
  memset(&r, 0, sizeof r);
  yg_save_load(on_result, &r);
  cfd = accept_one(lfd, 600);
  CHECK(cfd < 0);
  pump(&r, 2000);
  CHECK_STR(r.code, "notAvailable");
  yg_shutdown();

  close(lfd);
  unlink(sock_path);
  rmdir(sock_dir);
  yg__test_probe_cooldown = -1;
  yg__test_open_url = NULL;
  yg__test_socket_root = NULL;
}

/* ------------------------------------------------------------------------------------------- */
/* The local channel: the player pending after hello (contract section 4), and late lines */

static int player_fired;
static char player_name_at_cb[64];

static void on_player_cb(void *user) {
  (void)user;
  ++player_fired;
  copy(player_name_at_cb, sizeof player_name_at_cb, yg_player_name());
}

/* The game connects to the fake app and says hello: the connection, and hello's id in *hid. */
static int local_connect(int lfd, long long *hid) {
  char line[8192];
  int cfd = accept_one(lfd, 3000);
  if (cfd < 0) return -1;
  app.rfd = app.wfd = cfd;
  app.len = 0;
  if (!game_line(&app, line, sizeof line, 3000) || !strstr(line, "\"type\":\"hello\"")) {
    close(cfd);
    return -1;
  }
  *hid = line_id(line);
  return cfd;
}

static void pump_until_ready(int ms) {
  double end = yg__now() + ms / 1000.0;
  while (!yg_ready() && yg__now() < end) {
    yg_update();
    nap(2);
  }
}

static void pump_until_player(int ms) {
  double end = yg__now() + ms / 1000.0;
  while (!player_fired && yg__now() < end) {
    yg_update();
    nap(2);
  }
}

#define PENDING_HELLO "\"ok\":true,\"result\":{\"game\":{\"slug\":\"my-game\"},\"player\":null,\"coins\":null," \
                      "\"started\":\"outside\",\"host\":\"app\",\"verified\":false,\"channel\":1,\"playerPending\":true}"
#define ARRIVED(name) "yg {\"push\":{\"type\":\"playerArrived\",\"result\":{\"game\":{\"id\":\"g1\",\"slug\":\"my-game\"}," \
                      "\"player\":{\"id\":\"p-" name "\",\"name\":\"" name "\"},\"nameShared\":true,\"started\":\"outside\"}}}\n"

/* The online library beside the app: it hears the app's lines and takes the game's connections. */
static char lib_heard[256], lib_wrote[256];
static int lib_open, lib_fails;
static int lib_start(void *ctx, int staging, void (*say)(void *to, const char *line, size_t len), void *to) {
  (void)ctx; (void)staging; (void)say; (void)to;
  if (lib_fails) return 0;
  return ++lib_open;
}
static void lib_take(char *out, const char *line, size_t len) {
  if (len > 255) len = 255;
  memcpy(out, line, len);
  out[len] = 0;
}
static int lib_write(void *ctx, const char *line, size_t len) { (void)ctx; lib_take(lib_wrote, line, len); return 1; }
static void lib_close(void *ctx) { (void)ctx; --lib_open; }
static void lib_hear(void *ctx, const char *line, size_t len) { (void)ctx; if (!lib_heard[0]) lib_take(lib_heard, line, len); }
static int lib_connects(void *ctx, const char *line, size_t len) {
  char all[256];
  (void)ctx;
  lib_take(all, line, len);
  return strstr(all, "\"type\":\"net") != NULL;
}

static void test_local_library(void) {
  static const yg_host lib = {NULL, lib_start, lib_write, lib_close, lib_hear, lib_connects, NULL};
  char line[8192];
  long long hid;
  int lfd, cfd;
  rec r;
  yg_config c;

  yg__test_socket_root = ".";
  snprintf(sock_dir, sizeof sock_dir, "./yougame-%lu", (unsigned long)getuid());
  snprintf(sock_path, sizeof sock_path, "%s/sdk-v1.sock", sock_dir);
  CHECK(mkdir(sock_dir, 0700) == 0);
  chmod(sock_dir, 0700);
  lfd = listen_socket();
  for (lib_fails = 0; lib_fails < 2; ++lib_fails) {
    lib_heard[0] = lib_wrote[0] = 0;
    c = base_config("my-game");
    c.host = &lib;
    yg_init(&c);
    cfd = local_connect(lfd, &hid);
    CHECK(cfd >= 0);
    reply(&app, hid, PENDING_HELLO);
    pump_until_ready(3000);
    CHECK(lib_open == !lib_fails);
    CHECK(!!strstr(lib_heard, "playerPending") == !lib_fails);
    memset(&r, 0, sizeof r);
    yg_call("netOpen", "{}", 5, on_result, &r);
    yg_save_load(on_result, &r);
    CHECK(game_line(&app, line, sizeof line, 1000));
    CHECK(!!strstr(line, "netOpen") == lib_fails);
    CHECK(!!strstr(lib_wrote, "netOpen") == !lib_fails);
    close(cfd);
    yg_shutdown();
    CHECK(lib_open == 0);
  }
  close(lfd);
  unlink(sock_path);
  rmdir(sock_dir);
  yg__test_socket_root = NULL;
}

static void test_local_player(void) {
  rec r, late;
  char line[8192];
  int lfd, cfd;
  long long hid, nid, rid;
  double at;
  yg_config c;

  unsetenv("YOUGAME_STDIO");
  unsetenv("YOUGAME_BRIDGE");
  unsetenv("YOUGAME_TOKEN");
  yg__test_socket_root = ".";
  snprintf(sock_dir, sizeof sock_dir, "./yougame-%lu", (unsigned long)getuid());
  snprintf(sock_path, sizeof sock_path, "%s/sdk-v1.sock", sock_dir);
  unlink(sock_path);
  rmdir(sock_dir);
  CHECK(mkdir(sock_dir, 0700) == 0);
  chmod(sock_dir, 0700);
  lfd = listen_socket();
  CHECK(lfd >= 0);
  yg__test_probe_cooldown = 0;

  /* 1. hello says the player is pending; the push brings them 3 s later, before any re-ask is due.
   * A call answered 3 s after it went out is delivered too: one read stays pending across waits. */
  yg__test_player_retry[0] = 4.5;
  yg__test_player_retry[1] = 5.0;
  c = base_config("my-game");
  c.on_player = on_player_cb;
  ready_fired = player_fired = push_fired = 0;
  yg_init(&c);
  CHECK(yg_player_status() == YG_PLAYER_UNKNOWN);
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  reply(&app, hid, PENDING_HELLO);
  pump_until_ready(3000);
  CHECK(yg_ready() && ready_fired == 1);
  CHECK(yg_player_status() == YG_PLAYER_PENDING); /* not yet, and not an error */
  CHECK_STR(yg_player_name(), "");
  CHECK_STR(yg_player_id(), "");
  memset(&late, 0, sizeof late);
  nid = yg_save_load(on_result, &late);
  CHECK(game_line(&app, line, sizeof line, 1000));
  CHECK(line_id(line) == nid);
  pump_ms(3000);
  CHECK(!late.fired);
  CHECK(player_fired == 0);
  peer_send(&app, ARRIVED("Ada"));
  reply(&app, nid, "\"ok\":true,\"result\":{\"cloud\":false,\"save\":null}");
  pump(&late, 2000);
  pump_until_player(1000);
  CHECK(late.fired == 1 && late.ok);
  CHECK(player_fired == 1);
  CHECK_STR(player_name_at_cb, "Ada");
  CHECK(yg_player_status() == YG_PLAYER_KNOWN);
  CHECK_STR(yg_player_id(), "p-Ada");
  CHECK_STR(yg_game_id(), "g1");
  CHECK(yg_name_shared());
  CHECK_HAS(yg_hello_json(), "\"name\":\"Ada\"");
  CHECK(push_fired == 0); /* playerArrived is the header's, never on_push */
  /* The re-asks were due 4.5 s and 5 s after the pending answer: the push came first, so none goes. */
  CHECK(!game_line(&app, line, sizeof line, 2500));
  /* Told once; other pushes still reach on_push. */
  peer_send(&app, ARRIVED("Ada"));
  peer_send(&app, "yg {\"push\":{\"type\":\"join\",\"room\":\"r1\"}}\n");
  pump_ms(200);
  CHECK(player_fired == 1);
  CHECK(push_fired == 1);
  CHECK_STR(last_push_type, "join");
  /* Online play came after hello: hello is asked again, and on_push hears netReady once it says so. */
  peer_send(&app, "yg {\"push\":{\"type\":\"netReady\"}}\n");
  CHECK(game_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"hello\"");
  CHECK(push_fired == 1);
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"player\":{\"id\":\"p-Ada\",\"name\":\"Ada\"},"
                             "\"netBroker\":{\"version\":1}}");
  pump_ms(200);
  CHECK(push_fired == 2);
  CHECK_STR(last_push_type, "netReady");
  CHECK_HAS(yg_hello_json(), "netBroker");
  CHECK(player_fired == 1);

  /* 2. The app ends the connection (another account signed in): the next connection's hello names
   * the player afresh, and the old one is not kept. */
  close(cfd);
  pump_ms(300);
  CHECK(!yg_connected());
  memset(&r, 0, sizeof r);
  nid = yg_save_load(on_result, &r);
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  reply(&app, hid, "\"ok\":true,\"result\":{\"game\":{\"slug\":\"my-game\"},\"player\":null,\"started\":\"outside\"}");
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK(line_id(line) == nid);
  CHECK(yg_player_status() == YG_PLAYER_NONE);
  CHECK_STR(yg_player_name(), "");
  CHECK_STR(yg_player_id(), "");
  reply(&app, nid, "\"ok\":true,\"result\":{\"cloud\":true}");
  pump(&r, 2000);
  CHECK(r.ok);
  /* retryAfter on a refusal reaches the result, rounded up to whole seconds. */
  memset(&r, 0, sizeof r);
  nid = yg_call("mpRank", "{\"mode\":\"singles\"}", 0, on_result, &r);
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK_HAS(line, "\"type\":\"mpRank\",\"mode\":\"singles\"}");
  reply(&app, nid, "\"ok\":false,\"error\":\"Too many rank asks at once.\",\"code\":\"busy\",\"retryAfter\":1.2");
  pump(&r, 2000);
  CHECK(!r.ok && r.retry_after == 2);
  CHECK_STR(r.code, "busy");
  yg_shutdown();
  close(cfd);

  /* 3. Pending, and no push: hello is asked again, and the second re-ask brings the player. */
  yg__test_player_retry[0] = 0.3;
  yg__test_player_retry[1] = 0.8;
  player_fired = 0;
  yg_init(&c);
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  reply(&app, hid, PENDING_HELLO);
  pump_until_ready(3000);
  at = yg__now();
  CHECK(yg_player_status() == YG_PLAYER_PENDING);
  CHECK(game_line(&app, line, sizeof line, 2000));
  CHECK(yg__now() - at >= 0.25);
  CHECK_HAS(line, "\"type\":\"hello\"");
  CHECK_HAS(line, "\"game\":\"my-game\"");
  CHECK_HAS(line, "\"channel\":1");
  rid = line_id(line);
  CHECK(rid > hid);
  reply(&app, rid, PENDING_HELLO);
  CHECK(game_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"hello\"");
  rid = line_id(line);
  CHECK(player_fired == 0 && yg_player_status() == YG_PLAYER_PENDING);
  reply(&app, rid, "\"ok\":true,\"result\":{\"game\":{\"id\":\"g1\",\"slug\":\"my-game\"},\"player\":{\"id\":\"p-Cy\",\"name\":\"Cy\"},\"started\":\"outside\"}");
  pump_until_player(2000);
  CHECK(player_fired == 1);
  CHECK_STR(player_name_at_cb, "Cy");
  CHECK(yg_player_status() == YG_PLAYER_KNOWN);
  /* The push crossing that answer: not told twice, and no third hello. */
  peer_send(&app, ARRIVED("Cy"));
  pump_ms(150);
  CHECK(player_fired == 1);
  CHECK(!game_line(&app, line, sizeof line, 1200));
  yg_shutdown();
  close(cfd);

  /* 4. Both re-asks still pending: the game plays without a player. A push after that still counts. */
  player_fired = 0;
  yg_init(&c);
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  reply(&app, hid, PENDING_HELLO);
  CHECK(game_line(&app, line, sizeof line, 2000));
  reply(&app, line_id(line), PENDING_HELLO);
  CHECK(game_line(&app, line, sizeof line, 2000));
  reply(&app, line_id(line), PENDING_HELLO);
  pump_ms(150);
  CHECK(yg_player_status() == YG_PLAYER_NONE);
  CHECK(player_fired == 0);
  CHECK(!game_line(&app, line, sizeof line, 1200));
  peer_send(&app, ARRIVED("Di"));
  pump_until_player(1000);
  CHECK(player_fired == 1);
  CHECK_STR(yg_player_name(), "Di");
  CHECK(yg_player_status() == YG_PLAYER_KNOWN);
  yg_shutdown();
  close(cfd);

  /* 5. A re-ask answered with no player and no longer pending (signed out meanwhile): as the app's
   * comment says, the second re-ask still follows; after it, the game plays without a player. */
  player_fired = 0;
  yg_init(&c);
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  reply(&app, hid, PENDING_HELLO);
  CHECK(game_line(&app, line, sizeof line, 2000));
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"game\":{\"slug\":\"my-game\"},\"player\":null,\"started\":\"outside\"}");
  pump_ms(150);
  CHECK(yg_player_status() == YG_PLAYER_PENDING);
  CHECK(game_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"hello\"");
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"game\":{\"slug\":\"my-game\"},\"player\":null,\"started\":\"outside\"}");
  pump_ms(150);
  CHECK(yg_player_status() == YG_PLAYER_NONE);
  CHECK(player_fired == 0);
  CHECK(!game_line(&app, line, sizeof line, 1200));
  /* 6. The connection ends while pending: unknown, and nothing is asked on it again. */
  yg_shutdown();
  close(cfd);
  yg_init(&c);
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  reply(&app, hid, PENDING_HELLO);
  pump_until_ready(3000);
  CHECK(yg_player_status() == YG_PLAYER_PENDING);
  close(cfd);
  pump_ms(1200);
  CHECK(!yg_connected());
  CHECK(yg_player_status() == YG_PLAYER_UNKNOWN);
  CHECK(player_fired == 0);
  yg_shutdown();

  /* 7. A known player belongs to their connection: when it ends, the name and id go with it. */
  yg_init(&c);
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  reply(&app, hid, "\"ok\":true,\"result\":{\"game\":{\"id\":\"g1\",\"slug\":\"my-game\"},\"player\":{\"id\":\"p-Ed\",\"name\":\"Ed\"},\"started\":\"outside\"}");
  pump_until_ready(3000);
  CHECK(yg_player_status() == YG_PLAYER_KNOWN);
  CHECK_STR(yg_player_name(), "Ed");
  close(cfd);
  pump_ms(1200);
  CHECK(!yg_connected());
  CHECK(yg_player_status() == YG_PLAYER_UNKNOWN);
  CHECK_STR(yg_player_name(), "");
  CHECK_STR(yg_player_id(), "");
  yg_shutdown();

  /* 8. The running game signs in. Two notices while hello is outstanding are one
   * refresh, and the original push is delivered only after the player callback. */
  ready_fired = player_fired = push_fired = 0;
  yg_init(&c);
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  reply(&app, hid, "\"ok\":true,\"result\":{\"signedIn\":false,\"player\":null}");
  pump_until_ready(3000);
  peer_send(&app, "yg {\"push\":{\"type\":\"signedIn\",\"name\":\"Blue\"}}\n"
                  "yg {\"push\":{\"type\":\"signedIn\"}}\n");
  CHECK(game_line(&app, line, sizeof line, 2000));
  CHECK_HAS(line, "\"type\":\"hello\"");
  rid = line_id(line);
  CHECK(!game_line(&app, line, sizeof line, 100));
  CHECK(player_fired == 0 && push_fired == 0);
  reply(&app, rid, "\"ok\":true,\"result\":{\"signedIn\":true,\"player\":{\"id\":\"p1\",\"name\":\"Blue\"},"
                   "\"nameShared\":true,\"netBroker\":{\"mode\":\"yougame\"}}");
  pump_ms(100);
  CHECK(ready_fired == 1 && player_fired == 1 && push_fired == 1);
  CHECK_STR(last_push_type, "signedIn");
  CHECK_HAS(last_push_json, "\"name\":\"Blue\"");
  CHECK_HAS(yg_hello_json(), "netBroker");
  CHECK(yg_player_status() == YG_PLAYER_KNOWN);
  CHECK_STR(yg_player_id(), "p1");

  peer_send(&app, "yg {\"push\":{\"type\":\"netReady\"}}\n");
  CHECK(game_line(&app, line, sizeof line, 2000));
  peer_send(&app, "yg {\"push\":{\"type\":\"signedOut\"}}\n");
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"signedIn\":true,\"player\":{\"name\":\"Blue\"}}");
  pump_ms(100);
  CHECK_STR(last_push_type, "signedOut");
  CHECK_STR(yg_player_name(), "");
  --push_fired;

  /* A notice can cross sign-out. No name, id or broker outlives that account. */
  peer_send(&app, "yg {\"push\":{\"type\":\"signedIn\",\"name\":\"Blue\"}}\n");
  CHECK(game_line(&app, line, sizeof line, 2000));
  CHECK_STR(yg_player_name(), "");
  CHECK_STR(yg_player_id(), "");
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"signedIn\":false,\"player\":null}");
  pump_ms(100);
  CHECK(yg_player_status() == YG_PLAYER_NONE);
  CHECK(player_fired == 1 && push_fired == 2);
  CHECK(!strstr(last_push_json, "Blue") && !strstr(yg_hello_json(), "netBroker"));

  /* The new account's player is pending. Its retry can cross playerArrived. */
  peer_send(&app, "yg {\"push\":{\"type\":\"signedIn\"}}\n");
  CHECK(game_line(&app, line, sizeof line, 2000));
  reply(&app, line_id(line), PENDING_HELLO);
  pump_ms(100);
  CHECK(yg_player_status() == YG_PLAYER_PENDING);
  CHECK_STR(yg_player_id(), "");
  CHECK(player_fired == 1 && push_fired == 3);
  CHECK(game_line(&app, line, sizeof line, 2000));
  peer_send(&app, ARRIVED("Green"));
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"player\":{\"id\":\"p-Green\",\"name\":\"Green\"}}");
  pump_ms(100);
  CHECK_STR(yg_player_name(), "Green");
  CHECK_STR(yg_player_id(), "p-Green");
  CHECK(player_fired == 2 && push_fired == 3);

  /* The re-ask is refused (the account changed under it): the game still hears the sign-in, and the next re-ask brings
   * the whole hello, so nothing is left empty for the rest of the run. */
  peer_send(&app, "yg {\"push\":{\"type\":\"signedIn\"}}\n");
  CHECK(game_line(&app, line, sizeof line, 2000));
  reply(&app, line_id(line), "\"ok\":false,\"error\":\"The account changed.\",\"code\":\"accountChanged\"");
  pump_ms(50);
  CHECK(player_fired == 2 && push_fired == 4);
  CHECK_STR(last_push_type, "signedIn");
  CHECK(yg_player_status() == YG_PLAYER_PENDING);
  CHECK(game_line(&app, line, sizeof line, 2000));
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"signedIn\":true,\"player\":null,\"netBroker\":{\"mode\":\"yougame\"}}");
  pump_ms(50);
  CHECK_HAS(yg_hello_json(), "netBroker");
  CHECK(game_line(&app, line, sizeof line, 2000));
  reply(&app, line_id(line), "\"ok\":true,\"result\":{\"signedIn\":true,\"player\":{\"id\":\"p-Red\",\"name\":\"Red\"},"
                             "\"netBroker\":{\"mode\":\"yougame\"}}");
  pump_ms(50);
  CHECK_STR(yg_player_name(), "Red");
  CHECK(player_fired == 3 && push_fired == 4);

  /* Disconnect between the notice and its answer: no stale callbacks or whole hello. */
  peer_send(&app, "yg {\"push\":{\"type\":\"signedIn\"}}\n");
  CHECK(game_line(&app, line, sizeof line, 2000));
  close(cfd);
  pump_ms(300);
  CHECK(!yg_connected() && yg_player_status() == YG_PLAYER_UNKNOWN);
  CHECK_STR(yg_player_name(), "");
  CHECK_STR(yg_player_id(), "");
  CHECK_STR(yg_hello_json(), "");
  CHECK(player_fired == 3 && push_fired == 4);
  yg_shutdown();

  close(lfd);
  unlink(sock_path);
  rmdir(sock_dir);
  yg__test_player_retry[0] = yg__test_player_retry[1] = 0;
  yg__test_probe_cooldown = -1;
  yg__test_socket_root = NULL;
}

/* yg_set_game_state: sent on change only, after hello, and once more on every new connection. */
static void test_game_state(void) {
  rec r;
  char line[8192];
  int lfd, cfd, got;
  long long hid, gid;
  yg_config c;

  CHECK(yg_set_game_state(YG_GAME_PAUSED) == -1); /* before yg_init */
  unsetenv("YOUGAME_STDIO");
  unsetenv("YOUGAME_BRIDGE");
  unsetenv("YOUGAME_TOKEN");
  yg__test_socket_root = ".";
  snprintf(sock_dir, sizeof sock_dir, "./yougame-%lu", (unsigned long)getuid());
  snprintf(sock_path, sizeof sock_path, "%s/sdk-v1.sock", sock_dir);
  unlink(sock_path);
  rmdir(sock_dir);
  CHECK(mkdir(sock_dir, 0700) == 0);
  chmod(sock_dir, 0700);
  lfd = listen_socket();
  CHECK(lfd >= 0);
  yg__test_probe_cooldown = 0;

  /* 1. Said before YouGame answered: kept, then sent once hello is answered, never before. */
  c = base_config("my-game");
  yg_init(&c);
  CHECK(yg_set_game_state(YG_GAME_MENU) == 0);
  CHECK(yg_set_game_state(YG_GAME_PAUSED) == 0); /* only the latest goes */
  CHECK(yg_set_game_state((yg_game_state)0) == -1);
  CHECK(yg_set_game_state((yg_game_state)9) == -1);
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  CHECK(!game_line(&app, line, sizeof line, 100)); /* nothing before hello's answer */
  reply(&app, hid, "\"ok\":true,\"result\":{\"started\":\"outside\",\"player\":null}");
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK_HAS(line, "\"type\":\"gameState\",\"state\":\"paused\"}");
  gid = line_id(line);
  CHECK(gid > hid);
  CHECK(!game_line(&app, line, sizeof line, 100));

  /* 2. Only changes go; the answer, even a refusal from an older app, reaches no one. */
  CHECK(yg_set_game_state(YG_GAME_PAUSED) == 0);
  CHECK(!game_line(&app, line, sizeof line, 100));
  CHECK(yg_set_game_state(YG_GAME_PLAYING) == 1);
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK_HAS(line, "\"type\":\"gameState\",\"state\":\"playing\"}");
  reply(&app, gid, "\"ok\":false,\"code\":\"badRequest\",\"error\":\"unknown type\"");
  reply(&app, line_id(line), "\"ok\":true,\"result\":{}");
  pump_ms(100);
  CHECK(yg__g.calls == NULL); /* both answered and gone */
  CHECK(yg_set_game_state(YG_GAME_MENU) == 1);
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK_HAS(line, "\"type\":\"gameState\",\"state\":\"menu\"}");

  /* 3. The app went away: a change waits for the next look and goes after its hello. */
  close(cfd);
  pump_ms(1200);
  CHECK(!yg_connected());
  CHECK(yg_set_game_state(YG_GAME_PLAYING) == 0);
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  reply(&app, hid, "\"ok\":true,\"result\":{\"started\":\"outside\",\"player\":null}");
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK_HAS(line, "\"type\":\"gameState\",\"state\":\"playing\"}");

  /* 4. A new connection with no change since still hears the latest state once. */
  close(cfd);
  pump_ms(1200);
  CHECK(!yg_connected());
  memset(&r, 0, sizeof r);
  yg_request_name(on_result, &r); /* any call looks again */
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  reply(&app, hid, "\"ok\":true,\"result\":{\"started\":\"outside\",\"player\":null}");
  got = 0;
  while (game_line(&app, line, sizeof line, 1000)) {
    if (strstr(line, "\"type\":\"gameState\"")) {
      ++got;
      CHECK_HAS(line, "\"state\":\"playing\"}");
    }
  }
  CHECK(got == 1);
  close(cfd);
  pump_ms(1200);
  yg_shutdown();

  /* 5. No YouGame at all (no slug): kept, never sent, no answer to wait for. */
  c = base_config(NULL);
  yg_init(&c);
  CHECK(yg_transport_kind() == YG_TRANSPORT_NONE);
  CHECK(yg_set_game_state(YG_GAME_PAUSED) == 0);
  CHECK(yg__g.calls == NULL);
  yg_shutdown();

  close(lfd);
  unlink(sock_path);
  rmdir(sock_dir);
  yg__test_probe_cooldown = -1;
  yg__test_socket_root = NULL;
}

/* yg_report_disc: checked, kept until hello, sent once per connection, never twice unchanged. */
static void test_report_disc(void) {
  rec r;
  char line[8192];
  int lfd, cfd, got;
  long long hid;
  yg_config c;

  CHECK(yg_report_disc("/games/melee.iso") == -1); /* before yg_init */
  unsetenv("YOUGAME_STDIO");
  unsetenv("YOUGAME_BRIDGE");
  unsetenv("YOUGAME_TOKEN");
  yg__test_socket_root = ".";
  snprintf(sock_dir, sizeof sock_dir, "./yougame-%lu", (unsigned long)getuid());
  snprintf(sock_path, sizeof sock_path, "%s/sdk-v1.sock", sock_dir);
  unlink(sock_path);
  rmdir(sock_dir);
  CHECK(mkdir(sock_dir, 0700) == 0);
  chmod(sock_dir, 0700);
  lfd = listen_socket();
  CHECK(lfd >= 0);
  yg__test_probe_cooldown = 0;

  c = base_config("my-game");
  yg_init(&c);
  /* Not paths: refused. */
  CHECK(yg_report_disc(NULL) == -1);
  CHECK(yg_report_disc("") == -1);
  CHECK(yg_report_disc("melee.iso") == -1);
  CHECK(yg_report_disc("\\\\server\\share\\melee.iso") == -1);
  CHECK(yg_report_disc("//server/melee.iso") == -1);
  CHECK(yg_report_disc("C:melee.iso") == -1);
  CHECK(yg_report_disc("/games/a\nb.iso") == -1);
  /* 1. Said before YouGame answered: kept, then sent once hello is answered, escaped. */
  CHECK(yg_report_disc("C:\\Games\\Melee \"v1\".iso") == 0);
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  CHECK(!game_line(&app, line, sizeof line, 100)); /* nothing before hello's answer */
  reply(&app, hid, "\"ok\":true,\"result\":{\"started\":\"outside\",\"player\":null}");
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK_HAS(line, "\"type\":\"disc\",\"path\":\"C:\\\\Games\\\\Melee \\\"v1\\\".iso\"}");
  reply(&app, line_id(line), "\"ok\":true,\"result\":{}");
  pump_ms(100);

  /* 2. The same path again sends nothing; a new one goes at once. */
  CHECK(yg_report_disc("C:\\Games\\Melee \"v1\".iso") == 0);
  CHECK(!game_line(&app, line, sizeof line, 100));
  CHECK(yg_report_disc("/games/melee.iso") == 1);
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK_HAS(line, "\"type\":\"disc\",\"path\":\"/games/melee.iso\"}");
  reply(&app, line_id(line), "\"ok\":false,\"code\":\"notYet\",\"error\":\"older app\"");
  pump_ms(100);
  CHECK(yg__g.calls == NULL);

  /* 3. A new connection hears it once more. */
  close(cfd);
  pump_ms(1200);
  CHECK(!yg_connected());
  memset(&r, 0, sizeof r);
  yg_request_name(on_result, &r); /* any call looks again */
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  reply(&app, hid, "\"ok\":true,\"result\":{\"started\":\"outside\",\"player\":null}");
  got = 0;
  while (game_line(&app, line, sizeof line, 1000))
    if (strstr(line, "\"type\":\"disc\"")) {
      ++got;
      CHECK_HAS(line, "\"path\":\"/games/melee.iso\"}");
    }
  CHECK(got == 1);
  close(cfd);
  pump_ms(1200);
  yg_shutdown();

  close(lfd);
  unlink(sock_path);
  rmdir(sock_dir);
  yg__test_probe_cooldown = -1;
  yg__test_socket_root = NULL;
}

/* yg_overlay_safe_area: the app's overlaySafeArea push, kept per connection; yg_overlay_corner: sent
 * like yg_set_game_state. */
static void test_overlay_safe_area(void) {
  char line[8192];
  int lfd, cfd;
  long long hid;
  yg_rect rs[YG_OVERLAY_RECTS_MAX];
  double scale;
  yg_config c;

  scale = 7;
  CHECK(yg_overlay_safe_area(rs, YG_OVERLAY_RECTS_MAX, &scale) == 0); /* before yg_init */
  CHECK(scale == 1);
  CHECK(yg_overlay_corner(YG_CORNER_TOP_RIGHT) == -1);
  unsetenv("YOUGAME_STDIO");
  unsetenv("YOUGAME_BRIDGE");
  unsetenv("YOUGAME_TOKEN");
  yg__test_socket_root = ".";
  snprintf(sock_dir, sizeof sock_dir, "./yougame-%lu", (unsigned long)getuid());
  snprintf(sock_path, sizeof sock_path, "%s/sdk-v1.sock", sock_dir);
  unlink(sock_path);
  rmdir(sock_dir);
  CHECK(mkdir(sock_dir, 0700) == 0);
  chmod(sock_dir, 0700);
  lfd = listen_socket();
  CHECK(lfd >= 0);
  yg__test_probe_cooldown = 0;

  /* 1. Nothing pushed yet: none. A corner said early waits for hello's answer. */
  c = base_config("my-game");
  yg_init(&c);
  CHECK(yg_overlay_safe_area(NULL, 0, NULL) == 0);
  CHECK(yg_overlay_corner((yg_corner)0) == -1);
  CHECK(yg_overlay_corner((yg_corner)5) == -1);
  CHECK(yg_overlay_corner(YG_CORNER_BOTTOM_LEFT) == 0);
  CHECK(yg_overlay_corner(YG_CORNER_TOP_RIGHT) == 0); /* only the latest goes */
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  CHECK(!game_line(&app, line, sizeof line, 100));
  reply(&app, hid, "\"ok\":true,\"result\":{\"started\":\"outside\",\"player\":null}");
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK_HAS(line, "\"type\":\"overlayCorner\",\"corner\":\"tr\"}");
  reply(&app, line_id(line), "\"ok\":true,\"result\":{}");
  CHECK(yg_overlay_corner(YG_CORNER_TOP_RIGHT) == 0); /* unchanged */
  CHECK(!game_line(&app, line, sizeof line, 100));

  /* 2. The app pushes the button's rect: kept for the getter and still told to on_push. */
  push_fired = 0;
  peer_send(&app, "yg {\"push\":{\"type\":\"overlaySafeArea\",\"rects\":[{\"x\":0,\"y\":0,\"width\":"
                  "84,\"height\":84},{\"x\":84,\"y\":10,\"width\":300,\"height\":60}],\"scale\":1.5}}\n");
  pump_ms(200);
  CHECK(push_fired == 1);
  CHECK_STR(last_push_type, "overlaySafeArea");
  memset(rs, 0, sizeof rs);
  scale = 0;
  CHECK(yg_overlay_safe_area(rs, YG_OVERLAY_RECTS_MAX, &scale) == 2);
  CHECK(scale == 1.5);
  CHECK(rs[0].x == 0 && rs[0].y == 0 && rs[0].width == 84 && rs[0].height == 84);
  CHECK(rs[1].x == 84 && rs[1].y == 10 && rs[1].width == 300 && rs[1].height == 60);
  memset(rs, 0, sizeof rs);
  CHECK(yg_overlay_safe_area(rs, 1, NULL) == 2); /* the count, with only max copied */
  CHECK(rs[0].width == 84 && rs[1].width == 0);

  /* The online library's log push goes to config.log, never to on_push. */
  push_fired = 0;
  peer_send(&app, "yg {\"push\":{\"type\":\"log\",\"text\":\"direct link 1: up on the relay\"}}\n");
  pump_ms(200);
  CHECK(push_fired == 0);
  CHECK_STR(last_log, "YouGame online: direct link 1: up on the relay");

  /* 3. The button faded: none. A malformed push reads as none too. */
  peer_send(&app, "yg {\"push\":{\"type\":\"overlaySafeArea\",\"rects\":[],\"scale\":1.5}}\n");
  pump_ms(200);
  scale = 0;
  CHECK(yg_overlay_safe_area(rs, YG_OVERLAY_RECTS_MAX, &scale) == 0);
  CHECK(scale == 1);
  peer_send(&app, "yg {\"push\":{\"type\":\"overlaySafeArea\",\"rects\":[{\"x\":0,\"y\":0,\"width\":"
                  "84,\"height\":84}],\"scale\":2}}\n");
  pump_ms(200);
  CHECK(yg_overlay_safe_area(NULL, 0, &scale) == 1);
  CHECK(scale == 2);
  peer_send(&app, "yg {\"push\":{\"type\":\"overlaySafeArea\",\"rects\":[{\"x\":0,\"y\":0,\"width\":"
                  "0,\"height\":84}],\"scale\":2}}\n");
  pump_ms(200);
  CHECK(yg_overlay_safe_area(NULL, 0, NULL) == 0);
  peer_send(&app, "yg {\"push\":{\"type\":\"overlaySafeArea\",\"rects\":[{\"x\":0,\"y\":0,\"width\":"
                  "84,\"height\":84}],\"scale\":-3}}\n");
  pump_ms(200);
  CHECK(yg_overlay_safe_area(NULL, 0, &scale) == 1);
  CHECK(scale == 1); /* a bad scale reads as 1 */

  /* 4. The app went away: none, and the next connection hears the corner again. */
  close(cfd);
  pump_ms(1200);
  CHECK(!yg_connected());
  CHECK(yg_overlay_safe_area(NULL, 0, NULL) == 0);
  CHECK(yg_overlay_corner(YG_CORNER_TOP_RIGHT) == 0);
  cfd = local_connect(lfd, &hid);
  CHECK(cfd >= 0);
  reply(&app, hid, "\"ok\":true,\"result\":{\"started\":\"outside\",\"player\":null}");
  CHECK(game_line(&app, line, sizeof line, 3000));
  CHECK_HAS(line, "\"type\":\"overlayCorner\",\"corner\":\"tr\"}");
  close(cfd);
  pump_ms(1200);
  yg_shutdown();
  CHECK(yg_overlay_safe_area(NULL, 0, NULL) == 0);

  close(lfd);
  unlink(sock_path);
  rmdir(sock_dir);
  yg__test_probe_cooldown = -1;
  yg__test_socket_root = NULL;
}

int main(int argc, char **argv) {
  if (argc > 1 && chdir(argv[1]) != 0) {
    fprintf(stderr, "cannot enter %s\n", argv[1]);
    return 2;
  }
  test_json_reader();
  test_json_writer();
  test_lines();
  test_host_lines();
  test_rules();
  test_no_host();
  test_stdio();
  test_typed_calls();
  test_pads();
  test_shutdown_inside_callback();
  test_inbox_flood();
  test_blocked_stdout();
  test_local();
  test_local_player();
  test_local_library();
  test_game_state();
  test_report_disc();
  test_overlay_safe_area();
  fprintf(stderr, "%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
