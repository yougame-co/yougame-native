/* Pads Probe: prints the player's controllers as the YouGame app relays them (yg_pads_latest) and the
 * app's controller settings (yg_controls_latest). Asks for the "pads controls" caps. Runs until the app
 * ends it, or for --seconds N (default 120).
 *
 *   Mac/Linux: cc -std=c99 -pthread example/pads_probe.c -o pads_probe
 *   Windows:   x86_64-w64-mingw32-gcc -std=c99 -O2 example/pads_probe.c -o pads_probe.exe
 *              -ladvapi32 -lshell32 -lole32
 *
 * Lines go to stderr and to pads_probe.log beside the program (or --log <file>), never stdout: when the
 * app starts the game, stdout is YouGame's. One line per change: seat, id, kind, buttons in hex and
 * names, sticks, triggers, and the app's sampled time. Pads only arrive when the app started the game. */
#define YOUGAME_IMPLEMENTATION
#include "../yougame.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
static void sleep_ms(int ms) { Sleep((DWORD)ms); }
#else
static void sleep_ms(int ms) { poll(NULL, 0, ms); }
#endif

static FILE *probe_log;
static int running = 1;

static void say(const char *fmt, ...) {
  va_list a;
  va_start(a, fmt);
  vfprintf(stderr, fmt, a);
  va_end(a);
  if (probe_log) {
    va_start(a, fmt);
    vfprintf(probe_log, fmt, a);
    va_end(a);
    fflush(probe_log);
  }
}

static void button_names(unsigned b, char *out, size_t cap) {
  static const struct { unsigned bit; const char *name; } names[] = {
    {YG_PAD_A, "A"}, {YG_PAD_B, "B"}, {YG_PAD_X, "X"}, {YG_PAD_Y, "Y"}, {YG_PAD_LB, "LB"}, {YG_PAD_RB, "RB"},
    {YG_PAD_BACK, "Back"}, {YG_PAD_START, "Start"}, {YG_PAD_LEFT_STICK, "LS"}, {YG_PAD_RIGHT_STICK, "RS"},
    {YG_PAD_UP, "Up"}, {YG_PAD_DOWN, "Down"}, {YG_PAD_LEFT, "Left"}, {YG_PAD_RIGHT, "Right"}};
  size_t i, n = 0;
  out[0] = 0;
  for (i = 0; i < sizeof names / sizeof names[0]; ++i)
    if ((b & names[i].bit) && n + strlen(names[i].name) + 2 < cap) n += (size_t)sprintf(out + n, "%s%s", n ? "+" : "", names[i].name);
  if (!n && cap > 1) sprintf(out, "-");
}

static int same_pad(const yg_pad *a, const yg_pad *b) {
  return !strcmp(a->id, b->id) && !strcmp(a->name, b->name) && !strcmp(a->kind, b->kind) && a->buttons == b->buttons &&
         a->lx == b->lx && a->ly == b->ly && a->rx == b->rx && a->ry == b->ry && a->lt == b->lt && a->rt == b->rt &&
         a->family_index == b->family_index;
}

static void on_ready(void *user) {
  (void)user;
  say("connected: transport %s\n", yg_transport_kind() == YG_TRANSPORT_STDIO ? "stdio (app-started)" : "not stdio");
}

static void on_quit(void *user) {
  (void)user;
  running = 0;
}

int main(int argc, char **argv) {
  yg_config config;
  int i, seconds = 120, frame, seat, had[YG_PAD_SEATS] = {0};
  const char *log_path = "pads_probe.log";
  uint64_t pads_seq = 0, controls_seq = 0, seq;
  yg_pad last[YG_PAD_SEATS], pad;
  char names[96], controls[4096];
  size_t len;

  for (i = 1; i + 1 < argc; ++i) {
    if (!strcmp(argv[i], "--seconds")) seconds = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--log")) log_path = argv[++i];
  }
  if (seconds < 1 || seconds > 3600) seconds = 120;
  probe_log = fopen(log_path, "a");
  memset(last, 0, sizeof last);
  memset(&config, 0, sizeof config);
  config.game_slug = getenv("PADS_PROBE_SLUG") ? getenv("PADS_PROBE_SLUG") : "pads-probe";
  config.game_version = "1.0.0";
  config.caps = "pads controls";
  config.on_ready = on_ready;
  config.on_quit = on_quit;
  yg_init(&config);
  say("pads probe: started %s, %d seconds\n", yg_started_by() == YG_STARTED_BY_APP ? "by YouGame" : "on its own", seconds);

  for (frame = 0; running && frame < seconds * 60; ++frame) {
    yg_update();
    len = yg_controls_latest(controls, sizeof controls, &seq);
    if (seq != controls_seq) {
      controls_seq = seq;
      if (len < sizeof controls) say("controls #%llu: %s\n", (unsigned long long)seq, controls);
      else say("controls #%llu: %u bytes (too long to print)\n", (unsigned long long)seq, (unsigned)len);
    }
    for (seat = 0; seat < YG_PAD_SEATS; ++seat) {
      int have = yg_pads_latest(seat, &pad, &seq);
      if (seat == 0 && seq == pads_seq) break; /* nothing new this frame */
      if (!have) {
        if (had[seat]) say("seat %d: gone\n", seat);
        had[seat] = 0;
        continue;
      }
      if (had[seat] && same_pad(&pad, &last[seat])) continue;
      button_names(pad.buttons, names, sizeof names);
      say("seat %d: %s \"%s\" kind %s family %d | b 0x%04x %s | L %d,%d R %d,%d | T %u,%u | hs %.0f\n", seat, pad.id,
          pad.name, pad.kind, pad.family_index, pad.buttons, names, pad.lx, pad.ly, pad.rx, pad.ry, pad.lt, pad.rt,
          pad.sampled_ms);
      last[seat] = pad;
      had[seat] = 1;
    }
    yg_pads_latest(0, &pad, &pads_seq);
    sleep_ms(16);
  }
  say("pads probe: done\n");
  yg_shutdown();
  if (probe_log) fclose(probe_log);
  return 0;
}
