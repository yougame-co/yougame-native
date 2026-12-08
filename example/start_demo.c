/* start_demo.c: the smallest program that uses the YouGame start hook (yougame_start.h).
 *
 *   start_demo [slug] [--production] [--quiet] [--wait] [--no-open] [--tray-from <version>]
 *              [--ask-later | --ask-on-use]
 *
 * It calls yg_start, as a game does when it starts, and prints what happened. Without --quiet
 * it may show YouGame's small window, open the download page, or (Windows) start YouGame in the tray.
 * While YouGame installs an update (Windows) it prints "yg_start: updating (to <version>)"; a game
 * shows its own "YouGame is updating" line then and calls yg_start again in about 10 seconds.
 * After Get YouGame it polls background download and install progress once a second until ready
 * or failed. A real game keeps playing and draws that progress itself.
 * --ask-later is a first-use game's launch call (quiet tray start, never a window); --ask-on-use is
 * its call when the player presses a YouGame feature (the window's Play offline goes back to the game).
 *   Windows: x86_64-w64-mingw32-gcc -std=c99 -O2 -o start_demo.exe start_demo.c -I.. -ladvapi32 -lshell32 -luser32 -lgdi32
 *   macOS:   clang -std=c99 -O2 -o start_demo start_demo.c -I.. -framework CoreServices -framework CoreFoundation
 *   Linux:   cc -std=c99 -O2 -o start_demo start_demo.c -I.. -pthread
 */
#define YOUGAME_START_IMPLEMENTATION
#include "yougame_start.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
  static const char *names[] = {"running",     "opened",    "offered", "declined",
                                "unavailable", "installed", "missing", "updating", "getting"};
  yg_start_options o;
  yg_start_result r;
  char update_to[40];
  int i;
  memset(&o, 0, sizeof o);
  o.game = "standalone-probe";
  o.update_to = update_to;
  o.update_to_cap = sizeof update_to;
  o.update_to_magic = YG_START_UPDATE_TO_MAGIC;
  o.staging = 1;
  for (i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--production") == 0) o.staging = 0;
    else if (strcmp(argv[i], "--quiet") == 0) o.quiet = 1;
    else if (strcmp(argv[i], "--wait") == 0) o.open_wait_ms = 25000;
    else if (strcmp(argv[i], "--no-open") == 0) o.no_open = 1;
    else if (strcmp(argv[i], "--tray-from") == 0 && i + 1 < argc) o.tray_from = argv[++i];
    else if (strcmp(argv[i], "--ask-later") == 0) o.ask = YG_START_ASK_LATER;
    else if (strcmp(argv[i], "--ask-on-use") == 0) o.ask = YG_START_ASK_ON_USE;
    else o.game = argv[i];
  }
  r = yg_start(&o);
  if (r == YG_START_UPDATING)
    printf("yg_start: updating (to %s)\n", update_to);
  else
    printf("yg_start: %s\n", (int)r >= 0 && (int)r <= 8 ? names[(int)r] : "?");
  if (r == YG_START_GETTING) {
    for (;;) {
      int percent = 0, stage = yg_start_get_progress(&percent);
      if (stage == YG_START_GET_DOWNLOADING) printf("yg_start: downloading (%d%%)\n", percent);
      else if (stage == YG_START_GET_INSTALLING) printf("yg_start: installing\n");
      else if (stage == YG_START_GET_READY) { printf("yg_start: ready\n"); break; }
      else if (stage == YG_START_GET_FAILED) { printf("yg_start: failed (download page opened)\n"); break; }
      else break;
      fflush(stdout);
      yg__start_sleep(1000);
    }
  }
  return 0;
}
