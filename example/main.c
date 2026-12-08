/* A console "game" using yougame.h: asks for the player's name, submits a score, and opens
 * YouGame's feedback sheet when you type f then Enter (q then Enter quits).
 *
 *   Mac/Linux: cc -std=c99 -pthread example/main.c -o example
 *   Windows:   cl example\main.c      or  x86_64-w64-mingw32-gcc example/main.c -ladvapi32 -lshell32 -lole32
 *
 * It prints to stderr, never stdout: when the YouGame app starts a game, stdout is YouGame's. */
#define YOUGAME_IMPLEMENTATION
#include "../yougame.h"

#ifdef _WIN32
#include <conio.h>
static int key_pressed(void) { return _kbhit() ? _getch() : 0; }
static void sleep_ms(int ms) { Sleep((DWORD)ms); }
#else
static int key_pressed(void) {
  struct pollfd pf = {STDIN_FILENO, POLLIN, 0};
  char c = 0;
  return poll(&pf, 1, 0) == 1 && read(STDIN_FILENO, &c, 1) == 1 ? c : 0;
}
static void sleep_ms(int ms) { poll(NULL, 0, ms); }
#endif

static int running = 1;

static void on_name(void *user, const yg_result *r) {
  (void)user;
  if (r->ok) fprintf(stderr, "Hello, %s\n", r->player.name);
  else fprintf(stderr, "No name (%s: %s); playing as Player\n", r->code, r->error);
}

static void on_score(void *user, const yg_result *r) {
  (void)user;
  if (r->ok) fprintf(stderr, "Score saved: rank %d of %d, best %lld\n", r->score.rank, r->score.total, r->score.best);
  else fprintf(stderr, "Score not saved (%s: %s)\n", r->code, r->error);
}

static void on_feedback(void *user, const yg_result *r) {
  (void)user;
  if (r->feedback.opened) fprintf(stderr, r->feedback.in_browser ? "Feedback page opened in the browser\n" : "Feedback sheet opened\n");
  else if (*r->feedback.player_message) fprintf(stderr, "%s\n", r->feedback.player_message);
  else fprintf(stderr, "Feedback did not open (%s)\n", yg_reason_name(r->feedback.reason));
}

static void on_ready(void *user) {
  (void)user;
  fprintf(stderr, "YouGame is here (game %s)\n", yg_game_id());
  if (yg_player_status() == YG_PLAYER_PENDING) fprintf(stderr, "Playing as Player until YouGame says who you are\n");
}

static void on_player(void *user) {
  (void)user;
  fprintf(stderr, "YouGame says you are %s\n", *yg_player_name() ? yg_player_name() : "Player");
}

static void on_quit(void *user) {
  (void)user;
  running = 0; /* save here: the app ends the game a few seconds later */
}

int main(void) {
  yg_config config;
  int frame, key, keys;
  memset(&config, 0, sizeof config);
  config.game_slug = "my-game"; /* the part after /g/ in your listing's address */
  config.game_version = "1.0.0";
  config.on_ready = on_ready;
  config.on_quit = on_quit;
  config.on_player = on_player; /* a player YouGame finds after hello (a game started on its own) */
  yg_init(&config);
  /* Over stdio, stdin belongs to YouGame: read keys from the console only otherwise. */
  keys = yg_transport_kind() != YG_TRANSPORT_STDIO;
  fprintf(stderr, "Started %s. %s\n", yg_started_by() == YG_STARTED_BY_APP ? "by YouGame" : "on its own",
          keys ? "Type f then Enter for feedback, q then Enter to quit." : "Runs for 20 seconds.");

  yg_request_name(on_name, NULL); /* calls made before hello answers wait for it */

  for (frame = 0; running && frame < 60 * 20; ++frame) {
    yg_update(); /* once a frame: every callback runs in here */
    if (frame == 60 * 3) yg_submit_score(1000 + frame, on_score, NULL);
    key = keys ? key_pressed() : 0;
    if (key == 'f') {
      if (yg_should_show_feedback_button()) yg_open_feedback(YG_FEEDBACK_BUG, "Typed in the example", on_feedback, NULL);
      else fprintf(stderr, "No feedback here (no YouGame and no game slug)\n");
    }
    if (key == 'q') running = 0;
    sleep_ms(16);
  }
  yg_shutdown();
  return 0;
}
