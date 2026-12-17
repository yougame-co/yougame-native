/* Decision-table tests for yougame_start.h: no app, browser, socket, registry, file or window is
 * touched. The header's YOUGAME_START_TESTING seam swaps every system call for the fakes below,
 * and yg__start_test_windows / yg__start_test_macos / yg__start_test_linux select each platform's
 * path (all 0: a system with no tray start, which keeps the small-window-only rules covered).
 *
 *   clang -std=c99 -Wall -Wextra -Wpedantic tests/yougame_start_test.c -o yougame_start_test
 *   clang++ -x c++ -std=c++11 -Wall -Wextra -Wpedantic tests/yougame_start_test.c -o yougame_start_test_cpp
 */
#define YOUGAME_START_TESTING
#define YOUGAME_START_IMPLEMENTATION
/* The Linux tray floors, settable per case (0.0.0: no floor, so the tray_from tables apply as written). */
static const char *test_linux_floor = "0.0.0", *test_linux_floor_staging = "0.0.0";
#define YG__START_LINUX_TRAY_FLOOR test_linux_floor
#define YG__START_LINUX_TRAY_FLOOR_STAGING test_linux_floor_staging
#include "../yougame_start.h"
#include <limits.h>

/* What the fake system answers. */
static int running, after, installed, quiet_env, finds, version_reads, signed_ok, launches;
static int up_after_launch; /* nonzero: running once this many launches were made */
static const char *steam_env[4]; /* the fake environment's Steam markers (yg__start_steam_markers) */
static unsigned steam_calls, raised_calls;
static int raised; /* Windows administrator or Linux setuid/setgid */
/* The program the fake registry points at: its file name and version resource texts (NULL = missing). */
typedef struct program {
  const wchar_t *file, *product, *description, *internal, *company, *original;
} program;
static const program *program_now;
static int picks_get, download;
static int background_get, worker_starts, worker_launches;
static int press_main;  /* 1: the fake player presses the window's main button (its own answer);
                           0: the stub hands back picks_get as the answer, to drive each answer */
static int offline_seen; /* the Play offline note is on disk */
static yg__start_win last_win;
static int marker, marker_later; /* a valid update marker at the first look; while the hook waits */
static int marker_from = 2;      /* marker_later holds from this read on (2 = the first wait poll) */
static const char *marker_to = "0.13.1415";
static unsigned long fake_ms;   /* the fake clock: sleeps and marker reads move it */
static int frozen_clock;
static double marker_written_at = -20000; /* fake file modification time */
static unsigned marker_cost;    /* ms one marker read takes */
static unsigned have_version[3];
static int want_staging;
/* What the hook did. */
static int running_calls, installed_calls, find_calls, named_calls, version_calls, signed_calls, launch_calls;
static int close_calls, offer_calls, download_calls, sleeps, open_finds, marker_calls, installed_version_calls;
static int offline_reads, offline_notes;
static unsigned slept, last_sleep_ok;
static int offer_text, offer_on_use;
static unsigned checks, cases;
#define CHECK(expr) do { ++checks; if (!(expr)) { \
  fprintf(stderr, "case %u, line %d: %s\n", cases, __LINE__, #expr); exit(1); \
} } while (0)

static void reset(void) {
  running_calls = installed_calls = find_calls = named_calls = version_calls = signed_calls = launch_calls = 0;
  close_calls = offer_calls = download_calls = sleeps = open_finds = marker_calls = installed_version_calls = 0;
  offline_reads = offline_notes = offline_seen = 0; /* each call starts with no note; set it after */
  steam_calls = raised_calls = 0;
  slept = 0;
  last_sleep_ok = 1;
  offer_text = offer_on_use = -1;
}

static int yg__start_running(int staging) {
  CHECK(staging == want_staging);
  if (up_after_launch && launch_calls >= up_after_launch) return ++running_calls, 1;
  return ++running_calls == 1 ? running : after;
}
static int yg__start_installed(int staging) {
  CHECK(staging == want_staging);
  ++installed_calls;
  return installed;
}
static int yg__start_app_find(int staging, yg__start_app *app) {
  CHECK(staging == want_staging);
  ++find_calls;
  app->id = 77;
  if (finds) ++open_finds;
  return finds;
}
/* The real identity rule (yg__start_identity_ok) on the fake program's texts. */
static int yg__start_app_named(yg__start_app *app, int staging) {
  CHECK(app->id == 77 && open_finds == 1);
  CHECK(staging == want_staging);
  ++named_calls;
  return yg__start_identity_ok(staging, program_now->file, program_now->product,
                               program_now->description, program_now->internal,
                               program_now->company, program_now->original);
}
static int yg__start_app_version(yg__start_app *app, unsigned have[3]) {
  CHECK(app->id == 77 && open_finds == 1);
  ++version_calls;
  if (!version_reads) return 0;
  have[0] = have_version[0];
  have[1] = have_version[1];
  have[2] = have_version[2];
  return 1;
}
/* The leftover check's version read: by path, no program held (so never while one is open). */
static int yg__start_installed_version(int staging, unsigned have[3]) {
  CHECK(staging == want_staging && open_finds == 0);
  ++installed_version_calls;
  if (!version_reads) return 0;
  have[0] = have_version[0];
  have[1] = have_version[1];
  have[2] = have_version[2];
  return 1;
}
static int yg__start_app_signed(yg__start_app *app) {
  CHECK(app->id == 77 && open_finds == 1);
  ++signed_calls;
  return signed_ok;
}
static int yg__start_app_launch(yg__start_app *app, int staging) {
  CHECK(app->id == 77 && open_finds == 1);
  CHECK(staging == want_staging);
  ++launch_calls;
  return yg__start_test_macos ? yg__start_mac_opened(launches, staging) : launches;
}
static void yg__start_app_close(yg__start_app *app) {
  CHECK(app->id == 77 && open_finds == 1);
  ++close_calls;
  open_finds = 0;
}
static int yg__start_offer(const yg__start_win *w) {
  CHECK(w->which >= 0 && w->which < YG__START_TEXTS);
  CHECK(w->on_use == 0 || w->on_use == 1);
  CHECK(w->main_label && w->title[0] && w->body[0]);
  CHECK((w->answer == YG__START_ANSWER_LATER) == (w->later_label == NULL));
  ++offer_calls;
  offer_text = w->which;
  offer_on_use = w->on_use;
  last_win = *w;
  if (background_get && press_main && picks_get && yg__start_test_windows && YG__START_GET_INSTALL &&
      w->answer == YG__START_ANSWER_GET && w->which == YG__START_TEXT_MISSING &&
      yg__start_get_begin(w->staging, w->game))
    return YG__START_ANSWER_GETTING;
  if (press_main) return picks_get ? w->answer : YG__START_ANSWER_LATER;
  return picks_get;
}
static int yg__start_offline(int staging, const char *game, int note) {
  CHECK(staging == want_staging && strcmp(game, "start-test") == 0);
  if (note) {
    ++offline_notes;
    offline_seen = 1;
    return 1;
  }
  ++offline_reads;
  return offline_seen;
}
static const char *expect_url; /* set: the one address the next opens must be (the sign-in link) */
static void (*shell_hook)(void); /* set: runs inside the open, as messages pumped meanwhile would */
static int yg__start_shell_open(const char *url) {
  if (shell_hook) {
    void (*hook)(void) = shell_hook;
    shell_hook = NULL;
    hook();
  }
  if (expect_url) {
    CHECK(strcmp(url, expect_url) == 0);
    ++download_calls;
    return download;
  }
  CHECK(strcmp(url, want_staging ? "https://staging.yougame.co/desktop?from=game&game=start-test"
                                  : "https://yougame.co/desktop?from=game&game=start-test") == 0);
  ++download_calls;
  return download;
}
static int fake_get_launch(void) {
  ++worker_starts;
  return worker_launches;
}
static int yg__start_quiet_env(void) { return quiet_env; }
static int yg__start_raised(void) {
  ++raised_calls;
  return raised;
}
/* The real Linux check, over the fake environment. */
static int yg__start_from_steam(void) {
  size_t i;
  ++steam_calls;
  for (i = 0; i < sizeof yg__start_steam_markers / sizeof *yg__start_steam_markers; ++i)
    if (yg__start_linux_steam_value(steam_env[i])) return 1;
  return 0;
}
static int yg__start_marker(int staging, yg__start_mark *mark, char to[YG__START_TO_CAP]) {
  int valid;
  CHECK(staging == want_staging);
  CHECK(mark->looked == (marker_calls > 0)); /* one mark per yg_start call, fresh at its start */
  mark->looked = 1;
  fake_ms += marker_cost;
  valid = ++marker_calls == 1 ? marker : marker_later && marker_calls >= marker_from;
  if (valid) {
    memcpy(to, marker_to, strlen(marker_to) + 1);
    mark->age_ms = (double)fake_ms - marker_written_at;
  }
  return valid;
}
static unsigned long yg__start_ms(void) { return frozen_clock ? 0 : fake_ms & 0xFFFFFFFFUL; }
static void yg__start_sleep(unsigned ms) {
  ++sleeps;
  slept += ms;
  fake_ms += ms;
  if (ms == 0 || ms > 500) last_sleep_ok = 0;
}

/* tray_from cases: the option's text and the installed program's version. */
static const struct {
  const char *tray_from;
  unsigned have[3];
  int valid, new_enough;
} trays[] = {
  {NULL, {0, 13, 1407}, 0, 0},          /* unset */
  {"0.13", {0, 13, 1407}, 0, 0},        /* malformed: never starts */
  {"0.13.1407", {0, 13, 1406}, 1, 0},   /* older patch */
  {"0.13.1407", {0, 12, 65535}, 1, 0},  /* older minor */
  {"0.13.1407", {0, 13, 1407}, 1, 1},   /* equal */
  {"0.13.1407", {0, 13, 1408}, 1, 1},   /* newer patch */
  {"0.13.1407", {1, 0, 0}, 1, 1},       /* newer major */
};
#define TRAYS (sizeof trays / sizeof *trays)

/* [flavour]: the real app (staging read from signed staging 0.13.1408; production from config), and
   programs signed with the same certificate that must never be started. */
#define DESC_LONG L"YouGame desktop app: the site in a window, plus native game builds."
static const program genuine[2] = {
  {L"YouGame.exe", L"YouGame", L"YouGame", L"YouGame", L"YouGame", L""},
  {L"YouGame Staging.exe", L"YouGame Staging", L"YouGame Staging", L"YouGame Staging", L"YouGame", L""}};
static const program uninstaller[2] = {
  {L"Uninstall YouGame.exe", L"YouGame", DESC_LONG, NULL, L"YouGame", NULL},
  {L"Uninstall YouGame Staging.exe", L"YouGame Staging", DESC_LONG, NULL, L"YouGame", NULL}};
static const program refused[][2] = {
  /* the installer */
  {{L"YouGame-0.13.1408-win-x64.exe", L"YouGame", DESC_LONG, NULL, L"YouGame", NULL},
   {L"YouGame-0.13.1408-win-x64.exe", L"YouGame Staging", DESC_LONG, NULL, L"YouGame", NULL}},
  /* resources\elevate.exe (its texts assumed: none of them are the app's) */
  {{L"elevate.exe", L"elevate", L"elevate", L"elevate", NULL, NULL},
   {L"elevate.exe", L"elevate", L"elevate", L"elevate", NULL, NULL}},
  /* the uninstaller renamed to the app's file name */
  {{L"YouGame.exe", L"YouGame", DESC_LONG, NULL, L"YouGame", NULL},
   {L"YouGame Staging.exe", L"YouGame Staging", DESC_LONG, NULL, L"YouGame", NULL}},
  /* the other flavour's app */
  {{L"YouGame Staging.exe", L"YouGame Staging", L"YouGame Staging", L"YouGame Staging", L"YouGame", L""},
   {L"YouGame.exe", L"YouGame", L"YouGame", L"YouGame", L"YouGame", L""}},
  /* the app's texts but another company, a missing FileDescription, or an empty InternalName */
  {{L"YouGame.exe", L"YouGame", L"YouGame", L"YouGame", L"Fluo Inc.", L""},
   {L"YouGame Staging.exe", L"YouGame Staging", NULL, L"YouGame Staging", L"YouGame", L""}},
  {{L"YouGame.exe", L"YouGame", L"YouGame", L"", L"YouGame", L""},
   {L"YouGame Staging.exe", L"youGame Staging", L"youGame Staging", L"youGame Staging", L"YouGame", L""}},
  /* a non-empty OriginalFilename that is not the file name */
  {{L"YouGame.exe", L"YouGame", L"YouGame", L"YouGame", L"YouGame", L"electron.exe"},
   {L"YouGame Staging.exe", L"YouGame Staging", L"YouGame Staging", L"YouGame Staging", L"YouGame",
    L"electron.exe"}}};
#define REFUSED_SHAPES (sizeof refused / sizeof *refused)

static int wide_is(const wchar_t *a, const wchar_t *b) { return yg__start_wequal(a, b); }

static void path_tests(void) {
  /* The registered open command, as Electron writes it, and every shape around it. */
  static const struct { const wchar_t *command, *path; } commands[] = {
    {L"\"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-staging\\YouGame Staging.exe\" \"%1\"",
     L"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-staging\\YouGame Staging.exe"},
    {L"\"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop\\YouGame.exe\" \"%1\"",
     L"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop\\YouGame.exe"},
    /* extra arguments: accepted, they are never used (the start passes only the tray link) */
    {L"\"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop\\YouGame.exe\" \"%1\" --evil",
     L"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop\\YouGame.exe"},
    /* unquoted with no space in the path: accepted (the folder check still applies) */
    {L"  C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop\\YouGame.exe %1",
     L"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop\\YouGame.exe"},
    {L"c:\\a.EXE", L"c:\\a.EXE"}, /* the 8-character minimum */
    /* a junction-looking path is a well-formed string: the final-path and folder checks refuse it */
    {L"\"C:\\Users\\p\\x\\j\\YouGame.exe\" \"%1\"", L"C:\\Users\\p\\x\\j\\YouGame.exe"}};
  static const wchar_t *bad_commands[] = {
    /* unquoted with a space: "C:\...\YouGame" is no .exe */
    L"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-staging\\YouGame Staging.exe %1",
    L"\"C:\\Users\\p\\YouGame.exe", /* unclosed quote */
    L"\"\\\\server\\share\\YouGame.exe\" \"%1\"", L"\\\\server\\share\\YouGame.exe",
    L"\"\\\\?\\C:\\x\\YouGame.exe\"", L"\"\\\\.\\C:\\x\\YouGame.exe\"",
    L"\"\\\\?\\UNC\\server\\share\\YouGame.exe\"",
    L"C:YouGame.exe", L"YouGame.exe", L"x\\YouGame.exe", L"\\x\\YouGame.exe",
    L"\"C:\\a\\b:c.exe\"", L"\"C:/a/YouGame.exe\"", L"\"C:\\a\\YouGame.exe.bak\"",
    L"\"C:\\a\\YouGame.ex\"", L"\"C:\\.exe\"", L"\"C:\\a\\*.exe\"", L"\"C:\\a\\b?.exe\"",
    L"\"C:\\a\\b|c.exe\"", L"\"C:\\a\\\tb.exe\"", L"\"1:\\a\\YouGame.exe\"", L"", L"\"\"", L"   "};
  static const wchar_t *root = L"C:\\Users\\p\\AppData\\Local\\Programs";
  wchar_t out[YG__START_PATH_CAP], long_command[YG__START_PATH_CAP + 4];
  size_t i, f;
  ++cases;
  for (i = 0; i < sizeof commands / sizeof *commands; ++i) {
    CHECK(yg__start_exe_from_command(commands[i].command, out, YG__START_PATH_CAP));
    CHECK(wide_is(out, commands[i].path));
  }
  for (i = 0; i < sizeof bad_commands / sizeof *bad_commands; ++i)
    CHECK(!yg__start_exe_from_command(bad_commands[i], out, YG__START_PATH_CAP));
  /* The length cap: cap - 1 characters fit, cap do not. */
  long_command[0] = L'C';
  long_command[1] = L':';
  for (i = 2; i < YG__START_PATH_CAP - 1 - 4; ++i) long_command[i] = L'\\';
  long_command[i++] = L'.';
  long_command[i++] = L'e';
  long_command[i++] = L'x';
  long_command[i++] = L'e';
  long_command[i] = 0;
  CHECK(i == YG__START_PATH_CAP - 1 && yg__start_exe_from_command(long_command, out, YG__START_PATH_CAP));
  long_command[1] = L'X';
  CHECK(!yg__start_exe_from_command(long_command, out, YG__START_PATH_CAP)); /* sanity: no drive */
  long_command[1] = L':';
  long_command[i - 4] = L'\\';
  long_command[i] = L'.';
  long_command[i + 1] = L'e';
  long_command[i + 2] = L'x';
  long_command[i + 3] = L'e';
  long_command[i + 4] = 0;
  CHECK(!yg__start_exe_from_command(long_command, out, YG__START_PATH_CAP));
  CHECK(!yg__start_exe_from_command(L"\"C:\\a.exe\"", out, 8)); /* 8 characters need cap 9 */
  CHECK(yg__start_exe_from_command(L"\"C:\\a.exe\"", out, 9));

  /* The held file's final path must be the opened path. */
  ++cases;
  CHECK(yg__start_final_same(L"\\\\?\\C:\\Users\\p\\YouGame.exe", L"C:\\Users\\p\\YouGame.exe"));
  CHECK(yg__start_final_same(L"\\\\?\\c:\\USERS\\p\\youGame.EXE", L"C:\\Users\\p\\YouGame.exe"));
  CHECK(yg__start_final_same(L"C:\\Users\\p\\YouGame.exe", L"C:\\Users\\p\\YouGame.exe"));
  /* a junction j to another folder; a subst or redefined drive letter; a network file */
  CHECK(!yg__start_final_same(L"\\\\?\\C:\\Users\\p\\dirB\\YouGame.exe", L"C:\\Users\\p\\j\\YouGame.exe"));
  CHECK(!yg__start_final_same(L"\\\\?\\C:\\real\\YouGame.exe", L"S:\\YouGame.exe"));
  CHECK(!yg__start_final_same(L"\\\\?\\UNC\\server\\share\\YouGame.exe", L"W:\\YouGame.exe"));
  CHECK(!yg__start_final_same(L"\\\\?\\unc\\W:\\YouGame.exe", L"W:\\YouGame.exe"));
  CHECK(!yg__start_final_same(L"\\\\?\\Volume{1234}\\YouGame.exe", L"C:\\YouGame.exe"));
  CHECK(!yg__start_final_same(L"\\\\?\\UNC\\server\\YouGame.exe", L"UNC\\server\\YouGame.exe"));
  CHECK(!yg__start_final_same(L"\\\\?\\C:\\Users\\p\\YouGame.exe:x", L"C:\\Users\\p\\YouGame.exe"));
  CHECK(!yg__start_final_same(L"\\\\?\\C:\\Users\\p\\YouGame.ex", L"C:\\Users\\p\\YouGame.exe"));

  /* Directly in the flavour's folder under the per-user install root. */
  ++cases;
  for (f = 0; f < 2; ++f) {
    const yg__start_allowed *a = &yg__start_allow[f];
    wchar_t good[256];
    const wchar_t *tail = f ? L"\\yougame-staging\\YouGame Staging.exe" : L"\\yougame-desktop\\YouGame.exe";
    size_t at = 0, k;
    for (k = 0; root[k]; ++k) good[at++] = root[k];
    for (k = 0; tail[k]; ++k) good[at++] = tail[k];
    good[at] = 0;
    CHECK(yg__start_in_folder(good, root, a->folder, a->file));
    CHECK(wide_is(yg__start_basename(good), a->file));
    CHECK(!yg__start_in_folder(good, root, yg__start_allow[1 - f].folder, yg__start_allow[1 - f].file));
  }
  {
    const yg__start_allowed *a = &yg__start_allow[0];
    CHECK(yg__start_in_folder(L"c:\\users\\P\\appdata\\local\\programs\\YOUGAME-DESKTOP\\youGame.exe", root,
                              a->folder, a->file));
    CHECK(yg__start_in_folder(L"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop\\YouGame.exe",
                              L"C:\\Users\\p\\AppData\\Local\\Programs\\", a->folder, a->file));
    CHECK(yg__start_in_folder(L"C:\\yougame-desktop\\YouGame.exe", L"C:\\", a->folder, a->file));
    CHECK(!yg__start_in_folder(L"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop\\sub\\YouGame.exe",
                               root, a->folder, a->file));
    CHECK(!yg__start_in_folder(L"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop-x\\YouGame.exe",
                               root, a->folder, a->file));
    CHECK(!yg__start_in_folder(L"C:\\Users\\p\\AppData\\Local\\Programs2\\yougame-desktop\\YouGame.exe",
                               root, a->folder, a->file));
    CHECK(!yg__start_in_folder(L"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop\\Uninstall YouGame.exe",
                               root, a->folder, a->file));
    CHECK(!yg__start_in_folder(L"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop\\resources\\elevate.exe",
                               root, a->folder, a->file));
    CHECK(!yg__start_in_folder(L"C:\\Users\\p\\AppData\\Local\\Temp\\yougame-desktop\\YouGame.exe",
                               root, a->folder, a->file));
    CHECK(!yg__start_in_folder(L"C:\\Users\\p\\x\\j\\YouGame.exe", root, a->folder, a->file));
    /* a root or folder name that is only a prefix of the real one */
    CHECK(!yg__start_in_folder(L"C:\\PXyougame-desktop\\YouGame.exe", L"C:\\P", a->folder, a->file));
    CHECK(!yg__start_in_folder(L"C:\\P\\yougame-desktopXYouGame.exe", L"C:\\P", a->folder, a->file));
    CHECK(!yg__start_in_folder(L"C:\\Users\\p\\AppData\\Local\\Programs", root, a->folder, a->file));
    CHECK(!yg__start_in_folder(L"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop\\YouGame.exe",
                               L"Programs", a->folder, a->file));
    CHECK(!yg__start_in_folder(L"C:\\Users\\p\\AppData\\Local\\Programs\\yougame-desktop\\YouGame.exe",
                               NULL, a->folder, a->file));
  }

  /* Identity: the real app passes; everything else the certificate signs is refused. */
  ++cases;
  for (f = 0; f < 2; ++f) {
    const program *g = &genuine[f], *u = &uninstaller[f];
    CHECK(yg__start_identity_ok((int)f, g->file, g->product, g->description, g->internal, g->company,
                                g->original));
    CHECK(yg__start_identity_ok((int)f, g->file, g->product, g->description, g->internal, g->company, NULL));
    CHECK(yg__start_identity_ok((int)f, g->file, g->product, g->description, g->internal, g->company,
                                g->file));
    CHECK(!yg__start_identity_ok((int)f, u->file, u->product, u->description, u->internal, u->company,
                                 u->original));
    for (i = 0; i < REFUSED_SHAPES; ++i) {
      const program *r = &refused[i][f];
      CHECK(!yg__start_identity_ok((int)f, r->file, r->product, r->description, r->internal, r->company,
                                   r->original));
    }
    CHECK(!yg__start_identity_ok((int)f, g->file, NULL, g->description, g->internal, g->company, NULL));
    CHECK(!yg__start_identity_ok((int)f, g->file, g->product, g->description, g->internal, NULL, NULL));
    CHECK(!yg__start_identity_ok((int)f, NULL, g->product, g->description, g->internal, g->company, NULL));
  }

  /* Environment the started YouGame does not inherit. */
  ++cases;
  CHECK(yg__start_env_drop(L"ELECTRON_RUN_AS_NODE=1"));
  CHECK(yg__start_env_drop(L"electron_run_as_node=1"));
  CHECK(yg__start_env_drop(L"ELECTRON_ENABLE_LOGGING=1"));
  CHECK(yg__start_env_drop(L"NODE_OPTIONS=--require x.js"));
  CHECK(yg__start_env_drop(L"Node_Options="));
  CHECK(yg__start_env_drop(L"NODE_EXTRA_CA_CERTS=C:\\ca.pem"));
  CHECK(!yg__start_env_drop(L"NODE_OPTIONSX=1"));
  CHECK(!yg__start_env_drop(L"NODE_EXTRA_CA_CERTS_X=1"));
  CHECK(!yg__start_env_drop(L"NODE_PATH=C:\\x"));
  CHECK(!yg__start_env_drop(L"ELECTRON=1"));
  CHECK(!yg__start_env_drop(L"PATH=C:\\Windows"));
  CHECK(!yg__start_env_drop(L"=C:=C:\\Games"));
  CHECK(yg__start_env_drop(L"NODE_OPTIONS")); /* by name, with or without a value */
  CHECK(!yg__start_env_drop(L""));
  CHECK(!yg__start_env_drop(NULL));

  /* Signer: subject CN and O, issuer O and the issuer CN's prefix, read as separate attributes. */
  ++cases;
  CHECK(yg__start_signer_ok(L"Fluo Inc.", L"Fluo Inc.", L"Microsoft ID Verified CS EOC CA 03",
                            L"Microsoft Corporation"));
  CHECK(yg__start_signer_ok(L"Fluo Inc.", L"Fluo Inc.", L"Microsoft ID Verified CS AOC CA 01",
                            L"Microsoft Corporation"));
  CHECK(!yg__start_signer_ok(L"Fluo Inc.", L"Fluo Inc. of Elsewhere", L"Microsoft ID Verified CS EOC CA 03",
                             L"Microsoft Corporation"));
  CHECK(!yg__start_signer_ok(L"Fluo Inc.", NULL, L"Microsoft ID Verified CS EOC CA 03",
                             L"Microsoft Corporation"));
  CHECK(!yg__start_signer_ok(L"fluo inc.", L"Fluo Inc.", L"Microsoft ID Verified CS EOC CA 03",
                             L"Microsoft Corporation"));
  CHECK(!yg__start_signer_ok(L"Fluo Inc.", L"Fluo Inc.", L"DigiCert Trusted G4 Code Signing CA",
                             L"DigiCert, Inc."));
  CHECK(!yg__start_signer_ok(L"Fluo Inc.", L"Fluo Inc.", L"Microsoft ID Verified CS EOC CA 03",
                             L"Microsoft Corporation Evil"));
  CHECK(!yg__start_signer_ok(L"Fluo Inc.", L"Fluo Inc.", L"Microsoft ID Verified CS ", L"Microsoft Corporation"));
  CHECK(!yg__start_signer_ok(L"Fluo Inc.", L"Fluo Inc.", L"Microsoft ID Verified CA", L"Microsoft Corporation"));
  CHECK(!yg__start_signer_ok(L"Fluo Inc.", L"Fluo Inc.", L"Evil Microsoft ID Verified CS EOC CA 03",
                             L"Microsoft Corporation"));
  CHECK(!yg__start_signer_ok(L"Fluo Inc.", L"Fluo Inc.", NULL, L"Microsoft Corporation"));
  CHECK(!yg__start_signer_ok(L"Fluo Inc.", L"Fluo Inc.", L"Microsoft ID Verified CS EOC CA 03", NULL));
  CHECK(!yg__start_signer_ok(NULL, L"Fluo Inc.", L"Microsoft ID Verified CS EOC CA 03",
                             L"Microsoft Corporation"));
  CHECK(yg__start_wsame(L"AbC", L"aBc") && !yg__start_wsame(L"abc", L"abcd") && !yg__start_wsame(L"a", NULL));
}

static void unit_tests(void) {
  static const char *good[] = {"0.0.0", "0.13.1407", "65535.65535.65535", "00001.2.3"};
  static const unsigned good_v[][3] = {{0, 0, 0}, {0, 13, 1407}, {65535, 65535, 65535}, {1, 2, 3}};
  static const char *bad[] = {"", "0", "0.13", "0.13.", ".13.1407", "0..1407", "0.13.1407.0",
                              "0.13.65536", "0.13.000001", "0.13.1407 ", " 0.13.1407", "v0.13.1407",
                              "0.13.-1", "0.13.14a7", "0,13,1407"};
  static const unsigned lo[3] = {0, 13, 1407};
  unsigned v[3];
  size_t i, t;
  ++cases;
  CHECK(!yg__start_version_parse(NULL, v));
  for (i = 0; i < sizeof good / sizeof *good; ++i) {
    CHECK(yg__start_version_parse(good[i], v));
    CHECK(v[0] == good_v[i][0] && v[1] == good_v[i][1] && v[2] == good_v[i][2]);
  }
  for (i = 0; i < sizeof bad / sizeof *bad; ++i) CHECK(!yg__start_version_parse(bad[i], v));
  for (i = 0; i < TRAYS; ++i)
    if (trays[i].valid) CHECK(yg__start_version_at_least(trays[i].have, lo) == trays[i].new_enough);

  /* Raised (Windows): a UAC full token always; another elevated token unless the player's shell is
     the same user and elevated too; never a plain token. */
  ++cases;
  CHECK(yg__start_raised_rule(1, 1, 0) && yg__start_raised_rule(1, 1, 1) && yg__start_raised_rule(1, 0, 0));
  CHECK(yg__start_raised_rule(0, 1, 0));
  CHECK(!yg__start_raised_rule(0, 1, 1));
  CHECK(!yg__start_raised_rule(0, 0, 0) && !yg__start_raised_rule(0, 0, 1));

  /* The window's words (C3): exact copy for each state, "a free app" and never "the
     free app", the game's name where it was given, "this game" when it was not or is unusable, Quit
     for a game that needs YouGame, one button as administrator, ASCII, and always within the caps. */
  ++cases;
  {
    yg__start_win w;
    CHECK(yg__start_compose(YG__START_TEXT_MISSING, 0, "Melee Unlocked", 0, 1, &w));
    CHECK(strcmp(w.title, "Play Melee Unlocked online") == 0);
    CHECK(strcmp(w.body, "Online play needs the YouGame app.") == 0);
    CHECK(strcmp(w.main_label, "Get YouGame") == 0 && strcmp(w.later_label, "Play offline") == 0);
    CHECK(w.answer == YG__START_ANSWER_GET && w.facts);
    CHECK(yg__start_compose(YG__START_TEXT_MISSING, 0, NULL, 0, 1, &w));
    CHECK(strcmp(w.title, "Play online with YouGame") == 0 && strcmp(w.body, "Online play needs the YouGame app.") == 0);
    CHECK(yg__start_compose(YG__START_TEXT_MISSING, 0, "Orb Duel", 1, 1, &w));
    CHECK(strcmp(w.title, "Orb Duel needs YouGame") == 0);
    CHECK(strcmp(w.body, "YouGame is a free app. Get it, sign in or make an account, then start Orb Duel "
                         "again.") == 0);
    CHECK(strcmp(w.later_label, "Quit") == 0 && !w.facts);
    CHECK(yg__start_compose(YG__START_TEXT_UPDATE, 0, "Orb Duel", 0, 1, &w));
    CHECK(strcmp(w.title, "Update YouGame to play online") == 0);
    CHECK(strcmp(w.body, "Orb Duel needs a newer YouGame for online play.") == 0);
    CHECK(strcmp(w.main_label, "Update YouGame") == 0 && w.answer == YG__START_ANSWER_GET);
    CHECK(yg__start_compose(YG__START_TEXT_UPDATE, 0, NULL, 1, 1, &w));
    CHECK(strcmp(w.title, "Update YouGame to play") == 0 && strcmp(w.body, "This game needs a newer YouGame.") == 0);
    /* Installed: Open YouGame where the window can start it (Windows), else Get YouGame. */
    CHECK(yg__start_compose(YG__START_TEXT_NOT_RUNNING, 0, NULL, 0, 1, &w));
    CHECK(strcmp(w.title, "Open YouGame to play online") == 0);
    CHECK(strcmp(w.body, "YouGame is on this computer but isn't running.") == 0);
    CHECK(strcmp(w.main_label, "Open YouGame") == 0 && w.answer == YG__START_ANSWER_OPEN);
    CHECK(yg__start_compose(YG__START_TEXT_NOT_RUNNING, 0, NULL, 0, 0, &w));
    CHECK(strcmp(w.body, "YouGame is on this computer but isn't running. Open it yourself, or get the "
                         "latest version.") == 0);
    CHECK(strcmp(w.main_label, "Get YouGame") == 0 && w.answer == YG__START_ANSWER_GET);
    CHECK(yg__start_compose(YG__START_TEXT_DIDNT_OPEN, 0, NULL, 0, 1, &w));
    CHECK(strcmp(w.title, "YouGame didn't open") == 0);
    CHECK(strcmp(w.body, "Open YouGame yourself to play online.") == 0 && w.answer == YG__START_ANSWER_OPEN);
    CHECK(yg__start_compose(YG__START_TEXT_DIDNT_OPEN, 1, NULL, 0, 1, &w));
    CHECK(strcmp(w.body, "Open YouGame yourself, then try again.") == 0 && w.on_use);
    CHECK(yg__start_compose(YG__START_TEXT_DIDNT_OPEN, 0, "Orb Duel", 1, 1, &w));
    CHECK(strcmp(w.body, "Open YouGame yourself, then start Orb Duel again.") == 0);
    /* As administrator: one button, which only declines; no facts row. */
    CHECK(yg__start_compose(YG__START_TEXT_RAISED, 0, "Orb Duel", 0, 1, &w));
    CHECK(strcmp(w.title, "Online can't start from here") == 0);
    CHECK(strcmp(w.body, "Orb Duel was started as administrator. Close it and start it normally to play "
                         "online.") == 0);
    CHECK(w.answer == YG__START_ANSWER_LATER && strcmp(w.main_label, "Play offline") == 0 && !w.later_label);
    CHECK(!w.facts);
    CHECK(yg__start_compose(YG__START_TEXT_RAISED, 0, NULL, 1, 1, &w));
    CHECK(strcmp(w.title, "YouGame can't start from here") == 0 && strcmp(w.main_label, "Quit") == 0);
    CHECK(!yg__start_compose(YG__START_TEXTS, 0, NULL, 0, 1, &w) && !yg__start_compose(-1, 0, NULL, 0, 1, &w));
    /* First installs use the same words on every system. */
    CHECK(yg__start_compose(YG__START_TEXT_MISSING, 0, "Melee Unlocked", 0, 1, &w));
    CHECK(strcmp(w.title, "Play Melee Unlocked online") == 0);
    CHECK(strcmp(w.body, "Online play needs the YouGame app.") == 0);
    CHECK(strcmp(w.main_label, "Get YouGame") == 0 && strcmp(w.later_label, "Play offline") == 0);
    CHECK(w.answer == YG__START_ANSWER_GET && w.facts);
    CHECK(yg__start_compose(YG__START_TEXT_MISSING, 0, NULL, 0, 1, &w));
    CHECK(strcmp(w.title, "Play online with YouGame") == 0 && strcmp(w.body, "Online play needs the YouGame app.") == 0);
    CHECK(yg__start_compose(YG__START_TEXT_MISSING, 1, "Orb Duel", 0, 0, &w));
    CHECK(strcmp(w.main_label, "Get YouGame") == 0 && w.on_use && w.answer == YG__START_ANSWER_GET);
    CHECK(yg__start_compose(YG__START_TEXT_MISSING, 0, "Orb Duel", 1, 1, &w));
    CHECK(strcmp(w.title, "Orb Duel needs YouGame") == 0);
    CHECK(strcmp(w.body, "YouGame is a free app. Get it, sign in or make an account, then start "
                         "Orb Duel again.") == 0);
    CHECK(strcmp(w.main_label, "Get YouGame") == 0 && strcmp(w.later_label, "Quit") == 0);
    CHECK(!w.facts);
    CHECK(yg__start_compose(YG__START_TEXT_MISSING, 0, NULL, 1, 1, &w));
    CHECK(strcmp(w.title, "This game needs YouGame") == 0 && strstr(w.body, "then start this game again."));
  }
  /* The name: 1 to 40 allowed characters, no edge space; anything else reads "this game". */
  CHECK(yg__start_name_ok("Melee Unlocked") && yg__start_name_ok("Orb Duel: Round 2 (beta) & Co.+!'-,"));
  CHECK(yg__start_name_ok("abcdefghijabcdefghijabcdefghijabcdefghij"));
  CHECK(!yg__start_name_ok("abcdefghijabcdefghijabcdefghijabcdefghijk"));
  CHECK(!yg__start_name_ok("") && !yg__start_name_ok(NULL) && !yg__start_name_ok(" Orb") && !yg__start_name_ok("Orb "));
  CHECK(!yg__start_name_ok("Orb%sDuel") && !yg__start_name_ok("Orb\nDuel") && !yg__start_name_ok("Orb<b>"));
  CHECK(!yg__start_name_ok("Caf\xc3\xa9"));
  CHECK(YG__START_OFFERS_OPEN(YG__START_TEXT_NOT_RUNNING) && YG__START_OFFERS_OPEN(YG__START_TEXT_DIDNT_OPEN));
  CHECK(!YG__START_OFFERS_OPEN(YG__START_TEXT_MISSING) && !YG__START_OFFERS_OPEN(YG__START_TEXT_UPDATE) &&
        !YG__START_OFFERS_OPEN(YG__START_TEXT_RAISED));
  /* Every state, asked or not, needed or not, with each name: within the caps, ASCII, the approved
     words only. The longest allowed name fits everywhere. */
  for (t = 0; t < YG__START_TEXTS * 2 * 2 * 2 * 4; ++t) {
    static const char *names[4] = {NULL, "Melee Unlocked", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", "Tom & Jerry"};
    yg__start_win w;
    const char *s;
    int which = (int)(t % YG__START_TEXTS), on_use = (int)(t / 5 % 2), needs = (int)(t / 10 % 2);
    int open_ok = (int)(t / 20 % 2);
    CHECK(yg__start_compose(which, on_use, names[t / 40 % 4], needs, open_ok, &w));
    CHECK(strlen(w.title) < YG__START_TITLE_CAP && strlen(w.body) < YG__START_BODY_CAP);
    CHECK(!strstr(w.body, "the free app") && !strstr(w.title, "the free app"));
    CHECK(!strstr(w.body, "current version") && !strstr(w.body, "Not now") && !strstr(w.body, "helper"));
    CHECK(!strchr(w.body, '\n') && !strchr(w.body, '\r'));
    CHECK(needs ? !w.facts : w.facts == (which != YG__START_TEXT_RAISED));
    if (needs) CHECK(!strstr(w.title, "online"));
    if (w.later_label) CHECK(strcmp(w.later_label, needs ? "Quit" : "Play offline") == 0);
    for (s = w.title; *s; ++s) CHECK((unsigned char)*s < 128 && *s != '<'); /* & only from a name */
    for (s = w.body; *s; ++s) CHECK((unsigned char)*s < 128 && *s != '<');
  }
}

/* The update marker's body: the contract is {"v":1,"from":"0.13.1412","to":"0.13.1415","at":<ms>}. */
static int parse(const char *body, double now_ms, char to[YG__START_TO_CAP]) {
  memset(to, 'x', YG__START_TO_CAP);
  return yg__start_marker_parse(body, strlen(body), now_ms, to);
}

#define LONG10 "abcdefghij"
#define LONG100 LONG10 LONG10 LONG10 LONG10 LONG10 LONG10 LONG10 LONG10 LONG10 LONG10
static void marker_tests(void) {
  static const double now = 1763106830000.0; /* 2025-11-14, the contract's own example */
  char to[YG__START_TO_CAP], body[1100];
  wchar_t path[96];
  size_t i;
  static const char *good[] = {
    "{\"v\":1,\"from\":\"0.13.1412\",\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":1,\"from\":\"0.13.1412\",\"to\":\"0.13.1415\",\"at\":1763106830000}\n",
    "{\"v\":1,\"from\":\"0.13.1412\",\"to\":\"0.13.1415\",\"at\":1763106830000}\r\n",
    "\xEF\xBB\xBF{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    " { \"v\" : 1 , \"to\" : \"0.13.1415\" , \"at\" : 1763106830000 } ",
    "{\"at\":1763106830000,\"to\":\"0.13.1415\",\"v\":1}",            /* any key order */
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}",            /* no "from" */
    "{\"v\":1,\"from\":\"\",\"to\":\"0.13.1415\",\"at\":1763106830000}", /* an empty "from" */
    /* fields added later are skipped: strings, whole numbers, true, false, null */
    ("{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"pid\":4242,\"why\":\"auto\",\"ok\":true,"
     "\"no\":false,\"x\":null}"),
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"note\":\"caf\xC3\xA9\"}", /* UTF-8 text */
    /* skipped fields may hold escapes (JSON.stringify of a path or a quote) and be long; so may from */
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"dir\":\"C:\\\\Users\\\\p\\\"x\\u00e9\"}",
    "{\"v\":1,\"from\":\"a\\nb\",\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"a-key-longer-than-the-thirty-one-bytes\":1}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"k\\\"ey\":\"\\\\\"}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"why\":\"" LONG100 "\"}",
    "{\"v\":1,\"from\":\"" LONG100 "\",\"to\":\"0.13.1415\",\"at\":1763106830000}"};
  static const char *bad[] = {
    "", " ", "{", "}", "{}", "[]", "null", "garbage", "\x01\x02\x7f", "{\"v\":1}",
    /* missing fields */
    "{\"from\":\"0.13.1412\",\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":1,\"from\":\"0.13.1412\",\"at\":1763106830000}",
    "{\"v\":1,\"from\":\"0.13.1412\",\"to\":\"0.13.1415\"}",
    /* wrong v */
    "{\"v\":2,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":0,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":\"1\",\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":1.0,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":01,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":1e0,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":-1,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":true,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    /* a bad at */
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":\"1763106830000\"}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":-1763106830000}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000.5}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1.76310683e12}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":0001763106830000}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000000}", /* 16 digits */
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":null}",
    /* "to" with odd characters, or not a version */
    "{\"v\":1,\"to\":\"0.13.1415-beta\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"v0.13.1415\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0.13.1415 \",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0.13/../1415\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0.13\\u0000.1415\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0.13\\\".1415\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0.13\t1415\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0.13.1415\xC3\xA9\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\".13.1415\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0.13.\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0..1415\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":0.13,\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"123456789012345678901234567890123\",\"at\":1763106830000}", /* 33 chars */
    "{\"v\":1,\"to\":\"" LONG100 "\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0.13.1415\\u0030\",\"at\":1763106830000}", /* an escape in "to" */
    /* a bad "from", a known key twice, structure */
    "{\"v\":1,\"from\":0,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"to\":\"0.13.1416\",\"at\":1763106830000}",
    "{\"v\":1,\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"at\":1763106830000}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,}",
    "{\"v\":1,,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\":1 \"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{\"v\" 1,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{v:1,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "{'v':1,'to':'0.13.1415','at':1763106830000}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}x",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}{\"v\":1}",
    "x{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "[{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}]",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"extra\":{\"a\":1}}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"extra\":[1]}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"extra\":tru}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"extra\":truex}",
    /* an escape in a known key makes it an unknown key, so "v" is missing */
    "{\"\\u0076\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    /* a raw control character, even in a skipped field; an escape that runs off the end */
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"why\":\"a\tb\"}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"why\":\"a\\\x01b\"}",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"why\":\"ab\\",
    "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000,\"why\":\"ab\\\"}",
    "\xEF\xBB{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}",
    "\xEF\xBB\xBF\xEF\xBB\xBF{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}"};
  ++cases;
  for (i = 0; i < sizeof good / sizeof *good; ++i) {
    CHECK(parse(good[i], now, to));
    CHECK(strcmp(to, "0.13.1415") == 0);
  }
  for (i = 0; i < sizeof bad / sizeof *bad; ++i) {
    ++cases;
    CHECK(!parse(bad[i], now, to));
    CHECK(to[0] == 'x'); /* nothing written when it is no marker */
  }
  /* An embedded NUL inside an otherwise valid body: the byte count is what is read. */
  ++cases;
  {
    static const char nul[] = "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}\0";
    CHECK(yg__start_marker_parse(nul, sizeof nul - 2, now, to));
    CHECK(!yg__start_marker_parse(nul, sizeof nul - 1, now, to));
    CHECK(!yg__start_marker_parse(NULL, 0, now, to));
  }

  /* Time: at most 5 minutes old and at most 60 s ahead, both bounds inclusive. */
  ++cases;
  {
    static const struct { double offset; int valid; } times[] = {
      {0, 1}, {-1000, 1}, {-300000, 1}, {-300001, 0}, {-360000, 0} /* 6 min old */,
      {60000, 1}, {60001, 0}, {120000, 0} /* 2 min ahead */, {-86400000.0, 0}};
    for (i = 0; i < sizeof times / sizeof *times; ++i) {
      snprintf(body, sizeof body, "{\"v\":1,\"to\":\"0.13.1415\",\"at\":%.0f}", now + times[i].offset);
      CHECK(parse(body, now, to) == times[i].valid);
    }
    /* at 0, and the largest 15-digit at (year 33658), at those same clocks */
    CHECK(parse("{\"v\":1,\"to\":\"1\",\"at\":0}", 300000, to) && strcmp(to, "1") == 0);
    CHECK(!parse("{\"v\":1,\"to\":\"1\",\"at\":0}", 300001, to));
    CHECK(parse("{\"v\":1,\"to\":\"1\",\"at\":999999999999999}", 999999999999999.0, to));
    CHECK(!parse("{\"v\":1,\"to\":\"1\",\"at\":999999999999999}", 999999999999999.0 - 60001, to));
  }

  /* "to": 32 characters is the longest; dots between digits. */
  ++cases;
  CHECK(parse("{\"v\":1,\"to\":\"12345678901234567890123456789012\",\"at\":1763106830000}", now, to));
  CHECK(strcmp(to, "12345678901234567890123456789012") == 0);
  CHECK(parse("{\"v\":1,\"to\":\"1.2.3.4.5\",\"at\":1763106830000}", now, to) && strcmp(to, "1.2.3.4.5") == 0);
  CHECK(parse("{\"v\":1,\"to\":\"7\",\"at\":1763106830000}", now, to) && strcmp(to, "7") == 0);
  CHECK(yg__start_marker_version_ok("0.13.1415", 9) && !yg__start_marker_version_ok("0.13.1415", 0));
  CHECK(!yg__start_marker_version_ok("0.13.1415", 5)); /* "0.13." */

  /* Size: a valid body padded with spaces to 1023 bytes is taken, to 1024 it is refused. */
  ++cases;
  strcpy(body, "{\"v\":1,\"to\":\"0.13.1415\",\"at\":1763106830000}");
  for (i = strlen(body); i < 1023; ++i) body[i] = ' ';
  body[1023] = 0;
  CHECK(yg__start_marker_parse(body, 1023, now, to));
  body[1023] = ' ';
  body[1024] = 0;
  CHECK(!yg__start_marker_parse(body, 1024, now, to));
  CHECK(!yg__start_marker_parse(body, 1099, now, to));

  /* The paths: <FOLDERID_RoamingAppData>\<profile>\updating.json; production reads two folders
     (yougame-desktop first), staging two (the new name first). */
  ++cases;
  CHECK(wide_is(yg__start_profiles[0][0], L"yougame-desktop") && wide_is(yg__start_profiles[0][1], L"YouGame"));
  CHECK(wide_is(yg__start_profiles[1][0], L"YouGame Staging") &&
        wide_is(yg__start_profiles[1][1], L"YouGame Staging (agent build)"));
  CHECK(yg__start_marker_path(L"C:\\Users\\p\\AppData\\Roaming", yg__start_profiles[1][0], path, 96));
  CHECK(wide_is(path, L"C:\\Users\\p\\AppData\\Roaming\\YouGame Staging\\updating.json"));
  CHECK(yg__start_marker_path(L"C:\\Users\\p\\AppData\\Roaming", yg__start_profiles[1][1], path, 96));
  CHECK(wide_is(path, L"C:\\Users\\p\\AppData\\Roaming\\YouGame Staging (agent build)\\updating.json"));
  CHECK(yg__start_marker_path(L"C:\\Users\\p\\AppData\\Roaming\\", yg__start_profiles[0][0], path, 96));
  CHECK(wide_is(path, L"C:\\Users\\p\\AppData\\Roaming\\yougame-desktop\\updating.json"));
  CHECK(yg__start_marker_path(L"C:\\Users\\p\\AppData\\Roaming", yg__start_profiles[0][1], path, 96));
  CHECK(wide_is(path, L"C:\\Users\\p\\AppData\\Roaming\\YouGame\\updating.json"));
  CHECK(!yg__start_marker_path(L"C:\\x", L"", path, 96));
  CHECK(yg__start_marker_path(L"C:\\", L"YouGame", path, 96) && wide_is(path, L"C:\\YouGame\\updating.json"));
  CHECK(!yg__start_marker_path(L"", L"YouGame", path, 96) && !yg__start_marker_path(L"\\\\", L"YouGame", path, 96));
  CHECK(!yg__start_marker_path(NULL, L"YouGame", path, 96) && !yg__start_marker_path(L"C:\\x", L"YouGame", path, 0));
  /* "C:\x\YouGame\updating.json" is 26 characters: cap 27 fits, 26 does not. */
  CHECK(yg__start_marker_path(L"C:\\x", L"YouGame", path, 27) && !yg__start_marker_path(L"C:\\x", L"YouGame", path, 26));
  CHECK(!yg__start_marker_path(L"C:\\x", L"YouGame", path, 4) && !yg__start_marker_path(L"C:\\x", L"YouGame", path, 5));

  /* Only a fixed local drive is opened; anything remote or unknown is no marker, decided
     from the path and GetDriveTypeW's answer before any open. */
  ++cases;
  {
    static const wchar_t *const paths[] = {
      L"C:\\Users\\p\\AppData\\Roaming\\yougame-desktop\\updating.json", L"d:\\r\\updating.json",
      L"\\\\server\\share\\p\\YouGame\\updating.json", L"\\\\?\\C:\\Users\\updating.json",
      L"\\\\.\\C:\\updating.json", L"C:updating.json", L"C:/x/updating.json", L"1:\\updating.json",
      L"\\x\\updating.json", L"", L"C"};
    unsigned type;
    for (i = 0; i < sizeof paths / sizeof *paths; ++i)
      for (type = 0; type <= 7; ++type) /* DRIVE_UNKNOWN 0, NO_ROOT_DIR 1, REMOVABLE 2, FIXED 3, REMOTE 4, CDROM 5, RAMDISK 6 */
        CHECK(yg__start_marker_local(paths[i], type) == (i < 2 && type == 3));
    CHECK(!yg__start_marker_local(NULL, 3));
  }

  /* The opened file: on disk, no folder/device/reparse attribute, size under 1 KiB. */
  ++cases;
  CHECK(yg__start_marker_file_ok(1, 0, 0, 0) && yg__start_marker_file_ok(1, 0, 0, 1023));
  CHECK(yg__start_marker_file_ok(1, 0x20UL /* ARCHIVE */ | 0x1UL /* READONLY */ | 0x2UL | 0x80UL, 0, 50));
  CHECK(!yg__start_marker_file_ok(1, 0, 0, 1024) && !yg__start_marker_file_ok(1, 0, 0, 0xFFFFFFFFUL));
  CHECK(!yg__start_marker_file_ok(1, 0, 1, 0) && !yg__start_marker_file_ok(1, 0, 0xFFFFFFFFUL, 10));
  CHECK(!yg__start_marker_file_ok(0, 0, 0, 10)); /* a pipe or a character device */
  CHECK(!yg__start_marker_file_ok(1, 0x10UL, 0, 10) && !yg__start_marker_file_ok(1, 0x40UL, 0, 10));
  CHECK(!yg__start_marker_file_ok(1, 0x400UL, 0, 10) && !yg__start_marker_file_ok(1, 0x420UL, 0, 10));

  /* The clock: FILETIME halves to epoch ms, exact at the epoch and refused one tick before it. */
  ++cases;
  {
    double ms = -1;
    CHECK(yg__start_filetime_ms(0x019DB1DEUL, 0xD53E8000UL, &ms) && ms == 0);
    ms = -1;
    CHECK(!yg__start_filetime_ms(0x019DB1DEUL, 0xD53E7FFFUL, &ms) && ms == -1); /* 1969, last tick */
    CHECK(!yg__start_filetime_ms(0x019DB1DDUL, 0xFFFFFFFFUL, &ms) && !yg__start_filetime_ms(0, 0, &ms));
    CHECK(yg__start_filetime_ms(0x019DB1DEUL, 0xD53E8001UL, &ms) && ms == 0.0001); /* one tick on */
    CHECK(yg__start_filetime_ms(0x019DB1DEUL, 0xD53EA710UL, &ms) && ms == 1);      /* 10000 ticks */
    /* the low half borrowing: 0x019DB1DF 00000000 is 2^32 - 0xD53E8000 ticks after the epoch */
    CHECK(yg__start_filetime_ms(0x019DB1DFUL, 0, &ms) && ms == 717324288.0 / 10000.0);
    /* the contract's example, 1763106830000 ms, is FILETIME 134075804300000000 */
    CHECK(yg__start_filetime_ms(31216955UL, 3494296320UL, &ms) && ms == 1763106830000.0);
    CHECK(yg__start_filetime_ms(0xFFFFFFFFUL, 0xFFFFFFFFUL, &ms) && ms > 1.7e15); /* year 60056 */
  }

  /* Leftover markers: the installed version already reaches "to", number by number. */
  ++cases;
  {
    static const unsigned have[3] = {0, 13, 1415}, top[3] = {65535, 65535, 65535}, zero[3] = {0, 0, 0};
    static const struct { const char *to; int reached; } tos[] = {
      {"0.13.1415", 1}, {"0.13.1414", 1}, {"0.13.1416", 0}, {"0.13.999", 1}, {"0.13.10000", 0},
      {"0.12.99999", 1}, {"0.14", 0}, {"0.14.0", 0}, {"0.13", 1}, {"0", 1}, {"1", 0}, {"0.0.0.0.0", 1},
      {"0.13.1415.0", 1}, {"0.13.1415.1", 0}, {"0.13.01415", 1}, {"00.013.0000000001415", 1},
      {"0.13.000000001416", 0}, {"0.13.1234567890", 0}, {"0.13.0000000000000000001415", 1},
      {"0.13.999999999", 0}, {"0.13.4294967296", 0}, {"0.13.4294968711", 0}};
    for (i = 0; i < sizeof tos / sizeof *tos; ++i) CHECK(yg__start_version_reached(have, tos[i].to) == tos[i].reached);
    CHECK(yg__start_version_reached(top, "65535.65535.65535") && !yg__start_version_reached(top, "65535.65535.65536"));
    CHECK(!yg__start_version_reached(top, "65535.65535.65535.1") && !yg__start_version_reached(top, "65536"));
    CHECK(yg__start_version_reached(zero, "0") && yg__start_version_reached(zero, "0.0.0"));
    CHECK(!yg__start_version_reached(zero, "0.0.1") && !yg__start_version_reached(zero, "12345678901234567890123456789012"));
  }

  /* update_to: copied only when given, NUL-terminated and cut to fit. */
  ++cases;
  {
    static const struct { size_t cap; const char *want; } caps[] = {
      {1, ""}, {2, "0"}, {5, "0.13"}, {9, "0.13.141"}, {10, "0.13.1415"}, {64, "0.13.1415"}};
    yg_start_options u;
    char buf[64];
    memset(&u, 0, sizeof u);
    u.game = "start-test";
    u.update_to_magic = 0; /* caller built against the older header */
    yg__start_test_windows = 1;
    want_staging = running = 0;
    installed = marker = 1;
    for (i = 0; i < sizeof caps / sizeof *caps; ++i) {
      memset(buf, 'z', sizeof buf);
      u.update_to = buf;
      u.update_to_cap = caps[i].cap;
      reset();
      CHECK(yg_start(&u) == YG_START_UPDATING);
      CHECK(strcmp(buf, caps[i].want) == 0 && (caps[i].cap == 64 || buf[caps[i].cap] == 'z'));
    }
    memset(buf, 'z', sizeof buf);
    u.update_to_cap = 0; /* a buffer with no size: untouched */
    reset();
    CHECK(yg_start(&u) == YG_START_UPDATING && buf[0] == 'z');
    u.update_to = NULL; /* no buffer, any size */
    u.update_to_cap = 64;
    reset();
    CHECK(yg_start(&u) == YG_START_UPDATING);
    /* Without the magic, nothing is written before a real YG_START_UPDATING: an unzeroed struct's
       garbage pointer is never touched on other results (a bad slug, the app running). */
    {
      yg_start_options g;
      memset(&g, 0x5a, sizeof g);
      g.game = "bad/slug";
      g.update_to = (char *)(size_t)1; /* would fault if written */
      g.update_to_cap = (size_t)-1;
      g.update_to_magic = 0x5a5a5a5au;
      reset();
      CHECK(yg_start(&g) == YG_START_UNAVAILABLE);
      memset(buf, 'z', sizeof buf);
      u.update_to = buf;
      u.update_to_cap = sizeof buf;
      u.update_to_magic = 0;
      marker = 0;
      running = 1;
      reset();
      CHECK(yg_start(&u) != YG_START_UPDATING && buf[0] == 'z');
      u.update_to_magic = YG_START_UPDATE_TO_MAGIC;
      reset();
      CHECK(yg_start(&u) != YG_START_UPDATING && buf[0] == 0);
      running = 0;
      marker = 1;
    }
    /* On YG_START_UPDATING the magic is optional; every value copies a supplied valid buffer. */
    {
      static const unsigned magics[] = {YG_START_UPDATE_TO_MAGIC, 0, 1, YG_START_UPDATE_TO_MAGIC + 1, YG_START_UPDATE_TO_MAGIC - 1,
                                        0x7a7a7a7au, 0xFFFFFFFFu};
      size_t m;
      for (m = 0; m < sizeof magics / sizeof *magics; ++m) {
        memset(buf, 'z', sizeof buf);
        u.update_to = buf;
        u.update_to_cap = sizeof buf;
        u.update_to_magic = magics[m];
        reset();
        CHECK(yg_start(&u) == YG_START_UPDATING && strcmp(buf, marker_to) == 0 && buf[63] == 'z');
      }
      u.game = "bad/slug";
      memset(buf, 'z', sizeof buf);
      u.update_to_magic = YG_START_UPDATE_TO_MAGIC; /* with the magic: cleared even on a bad slug */
      reset();
      CHECK(yg_start(&u) == YG_START_UNAVAILABLE && buf[0] == 0);
      u.update_to_magic = 0; /* without it: untouched */
      memset(buf, 'z', sizeof buf);
      reset();
      CHECK(yg_start(&u) == YG_START_UNAVAILABLE && buf[0] == 'z');
      CHECK(YG_START_UPDATE_TO_MAGIC == 0x59475531u);
    }
    marker = 0;
  }
}

typedef struct mac_child {
  unsigned ready, polls, stops, cost;
  int answer;
} mac_child;

static int mac_poll(void *opaque) {
  mac_child *child = (mac_child *)opaque;
  ++child->polls;
  fake_ms += child->cost;
  return child->polls >= child->ready ? child->answer : 0;
}

static void mac_stop(void *opaque) {
  mac_child *child = (mac_child *)opaque;
  ++child->stops; /* real adapter sends SIGKILL and reaps, never invoked by these tests */
}

/* A fake filesystem for the shared traversal: no real files, lstat or readlink. */
static int mac_links, mac_link_calls;
static const char *mac_link_refused;
static int mac_link_target(const char *path, char *target, size_t cap) {
  int index;
  ++mac_link_calls;
  if (mac_link_refused && !strcmp(path, mac_link_refused)) return -1;
  if (!strcmp(path, "/Applications/Alias.app")) {
    snprintf(target, cap, "/links/parent/App.app");
    return 1;
  }
  if (!strcmp(path, "/links/parent")) {
    snprintf(target, cap, "target");
    return 1;
  }
  if (!strcmp(path, "/links/target")) {
    snprintf(target, cap, "/Applications/Real");
    return 1;
  }
  if (sscanf(path, "/chain/%d", &index) == 1 && !strchr(path + 7, '/') && index < mac_links) {
    snprintf(target, cap, "/chain/%d", index + 1);
    return 1;
  }
  return 0;
}

static void mac_adapter_tests(void) {
  unsigned f, i;
  char requirement[512], path[] = "/Applications/Example App.app", *argv[8];
  const char *base = "=anchor apple generic and certificate 1[field.1.2.840.113635.100.6.2.6] exists "
    "and certificate leaf[field.1.2.840.113635.100.6.1.13] exists "
    "and certificate leaf[subject.OU] = \"4894SAXKGG\" and identifier ";
  for (f = 0; f < 2; ++f) {
    char expected[512];
    ++cases;
    snprintf(expected, sizeof expected, "%s%s", base,
      f ? "co.yougame.desktop.staging" : "co.yougame.desktop");
    CHECK(yg__start_mac_requirement((int)f, requirement, sizeof requirement));
    CHECK(!strcmp(requirement, expected) && requirement[0] == '='); /* text, not a file path, for codesign -R */
    CHECK(!yg__start_mac_requirement((int)f, requirement, strlen(expected)));
    CHECK(yg__start_mac_requirement((int)f, requirement, strlen(expected) + 1));
    yg__start_mac_verify_argv(path, requirement, argv);
    CHECK(!strcmp(argv[0], "/usr/bin/codesign"));
    CHECK(!strcmp(argv[1], "--verify") && !strcmp(argv[2], "--strict"));
    CHECK(!strcmp(argv[3], "--all-architectures") && !strcmp(argv[4], "-R"));
    CHECK(argv[5] == requirement && argv[6] == path && argv[7] == NULL);
    yg__start_mac_open_argv(path, argv);
    CHECK(!strcmp(argv[0], "/usr/bin/open"));
    CHECK(!strcmp(argv[1], "-g") && !strcmp(argv[2], "-j") && !strcmp(argv[3], "-a"));
    CHECK(argv[4] == path && !strcmp(argv[5], "--args"));
    CHECK(!strcmp(argv[6], "--yougame-tray") && argv[7] == NULL);
  }
  {
    const char *candidates[] = {
      "/Volumes/Example/Example.app", "/tmp/release/mac/Example.app",
      "/Users/example/Applications/Example.app", "/Applications/Example.app",
      "/Applications/Other.app"
    };
    int best = 0, selected = -1;
    for (i = 0; i < sizeof candidates / sizeof *candidates; ++i) {
      int rank = yg__start_mac_prefer(candidates[i], "/Users/example", best);
      ++cases;
      CHECK(rank == (i == 2 ? 1 : i == 3 ? 2 : 0));
      if (rank) { best = rank; selected = (int)i; }
    }
    CHECK(selected == 3 && best == 2);
    CHECK(!yg__start_mac_prefer(candidates[0], "/Users/example", 0));
    CHECK(yg__start_mac_prefer(candidates[2], "/Users/example/", 0) == 1);
    CHECK(yg__start_mac_prefer(candidates[3], NULL, 0) == 2);
    CHECK(!yg__start_mac_prefer(candidates[2], NULL, 0));
  }
  {
    const char *bad[] = {
      NULL, "", "Applications/Example.app", "/ApplicationsFake/Example.app",
      "/Users/example/ApplicationsFake/Example.app", "/Users/another/Applications/Example.app",
      "/Applications/Example.app/Contents/Helper.app", "/Applications/Example.app/",
      "/Applications/Example", "/Applications/../Example.app",
      "/Applications/./Example.app", "/Applications//Example.app",
      "/Applications/WorkTrees/Example.app", "/Applications/.claude/Example.app",
      "/Applications/release/MAC-arm64/Example.app", "/Applications/release/mac/Example.app",
      "/Applications/release-staging/Example.app", "/Applications/desktop/release/Example.app",
      "/Applications/AppTranslocation/Example.app", "/Applications/Volumes/Example.app",
      "/Applications/win-unpacked/Example.app", "/Applications/linux-arm64-unpacked/Example.app"
    };
    for (i = 0; i < sizeof bad / sizeof *bad; ++i) {
      ++cases;
      CHECK(!yg__start_mac_candidate(bad[i], "/Users/example"));
    }
    ++cases;
    CHECK(yg__start_mac_candidate("/Applications/Games/Example.APP", NULL) == 2);
    CHECK(yg__start_mac_candidate("/Applications/release/macaw/Example.app", NULL) == 2);
    CHECK(yg__start_mac_owner_ok(0, 501));
    CHECK(yg__start_mac_owner_ok(501, 501));
    CHECK(!yg__start_mac_owner_ok(502, 501));
    for (i = 0; i < 4; ++i) {
      ++cases;
      CHECK(yg__start_mac_bundle_ok(0, 501, 0755u | (i & 1 ? 0020u : 0) |
                                    (i & 2 ? 0002u : 0), 1) == (i == 0));
    }
    CHECK(yg__start_mac_bundle_ok(501, 501, 0700, 1));
    CHECK(!yg__start_mac_bundle_ok(502, 501, 0755, 1));
    CHECK(!yg__start_mac_bundle_ok(501, 501, 0755, 0));
  }
  {
    char *source[] = {
      (char *)"PATH=/test", (char *)"YOUGAME_TEST_LABEL=fake", (char *)"YOUGAME_START_QUIET=1",
      (char *)"YOUGAME_=", (char *)"ELECTRON_RUN_AS_NODE=1", (char *)"ELECTRON_=",
      (char *)"NODE_OPTIONS=--fake", (char *)"NODE_OPTIONS", (char *)"HOME=/test",
      (char *)"LD_PRELOAD=fake", (char *)"NODE_OPTIONS_EXTRA=keep", (char *)"YOUGAME=keep",
      (char *)"ELECTRON=keep", (char *)"OTHER=YOUGAME_TEST_LABEL=fake", NULL
    };
    char **filtered = yg__start_mac_environment(source);
    const unsigned kept[] = {0, 8, 9, 10, 11, 12, 13};
    ++cases;
    CHECK(filtered != NULL);
    for (i = 0; i < sizeof kept / sizeof *kept; ++i) CHECK(filtered[i] == source[kept[i]]);
    CHECK(filtered[sizeof kept / sizeof *kept] == NULL);
    CHECK(source[1] != NULL); /* original array is untouched */
    free(filtered);
    source[0] = NULL;
    filtered = yg__start_mac_environment(source);
    CHECK(filtered != NULL && filtered[0] == NULL);
    free(filtered);
  }
  {
    const char *refused[] = {"/Applications", "/Applications/Alias.app", "/links/parent",
                            "/links/target", "/Applications/Real/App.app"};
    char too_long[PATH_MAX + 1];
    mac_link_refused = NULL;
    CHECK(yg__start_mac_links_ok("/Applications/Alias.app", mac_link_target));
    for (i = 0; i < sizeof refused / sizeof refused[0]; ++i) {
      mac_link_refused = refused[i]; /* ownership refusal or lstat/readlink failure at each step */
      CHECK(!yg__start_mac_links_ok("/Applications/Alias.app", mac_link_target));
    }
    mac_link_refused = NULL;
    for (i = 0; i <= 41; ++i) {
      mac_links = (int)i;
      mac_link_calls = 0;
      CHECK(yg__start_mac_links_ok("/chain/0/App.app", mac_link_target) == (i <= 40));
      CHECK(mac_link_calls < 130); /* loops stop at the link cap */
    }
    CHECK(!yg__start_mac_links_ok("relative.app", mac_link_target));
    memset(too_long, 'x', sizeof too_long - 1);
    too_long[0] = '/'; too_long[sizeof too_long - 1] = 0;
    CHECK(!yg__start_mac_links_ok(too_long, mac_link_target));
  }
  CHECK(YG__START_CODESIGN_MS == 8000u && YG__START_OPEN_MS == 5000u);
  for (f = 0; f < 2; ++f) {
    unsigned deadline = f ? YG__START_OPEN_MS : YG__START_CODESIGN_MS;
    for (i = 0; i < 9; ++i) {
      mac_child child;
      unsigned ticks = deadline / 50;
      int result;
      ++cases;
      memset(&child, 0, sizeof child);
      child.ready = i == 2 ? 3 : i == 3 ? ticks : i >= 4 ? ticks + 1 : 1;
      child.answer = i == 1 ? -1 : 1;
      child.cost = i == 8 ? deadline : 0;
      fake_ms = i == 6 ? 0xFFFFFF00UL : 0;
      frozen_clock = i == 7;
      reset();
      result = yg__start_mac_wait(deadline, mac_poll, mac_stop, &child);
      CHECK(result == (i == 1 ? 0 : i >= 4 ? -1 : 1));
      CHECK(child.stops == (unsigned)(i >= 4));
      CHECK(child.polls == (i == 8 ? 1 : i >= 4 ? ticks : child.ready));
      CHECK(slept == (i == 8 ? 0 : i >= 4 ? deadline : (child.ready - 1) * 50));
      CHECK(last_sleep_ok);
      frozen_clock = 0;
    }
  }
}

/* Mac takes the same find/identity/version/signature/launch sequence, but never reads a Windows
   update marker, even when one is present before launch and at every poll. The Linux path is tested separately. */
static void macos_tests(void) {
  unsigned flavour, tray, mask;
  yg_start_options o;
  yg__start_test_windows = 0;
  yg__start_test_macos = 1;
  steam_env[1] = "480"; /* Steam markers never matter off Linux */
  marker = marker_later = 1;
  marker_cost = 0;
  picks_get = download = 0;
  for (flavour = 0; flavour < 2; ++flavour)
    for (tray = 0; tray < TRAYS; ++tray)
      for (mask = 0; mask < 512 * 3; ++mask) {
        int tried, found, fresh, launch, started, quiet, offers, text, ask = (int)(mask / 512);
        yg_start_result expected;
        ++cases;
        memset(&o, 0, sizeof o);
        o.game = "start-test";
        o.staging = want_staging = (int)flavour;
        o.tray_from = trays[tray].tray_from;
        memcpy(have_version, trays[tray].have, sizeof have_version);
        program_now = &genuine[flavour];
        running = 0;
        installed = 1;
        version_reads = !!(mask & 1);
        signed_ok = !!(mask & 2);
        launches = !!(mask & 4);
        after = !!(mask & 8);
        o.open_wait_ms = (mask & 16) ? 1200 : 0;
        o.no_open = !!(mask & 32);
        o.quiet = !!(mask & 64);
        quiet_env = !!(mask & 128);
        finds = !!(mask & 256);
        o.ask = ask;
        quiet = o.quiet || quiet_env;
        tried = !quiet && !o.no_open && trays[tray].valid;
        found = tried && finds;
        fresh = found && version_reads && trays[tray].new_enough;
        launch = fresh && signed_ok;
        started = launch && launches;
        offers = !quiet && ask != YG_START_ASK_LATER && !(started && (!o.open_wait_ms || after));
        text = !found ? YG__START_TEXT_NOT_RUNNING : !fresh ? YG__START_TEXT_UPDATE :
          !signed_ok ? YG__START_TEXT_NOT_RUNNING : YG__START_TEXT_DIDNT_OPEN;
        expected = quiet ? YG_START_INSTALLED : offers ? YG_START_DECLINED :
          (started && (!o.open_wait_ms || after)) ? YG_START_OPENED : YG_START_INSTALLED;
        reset();
        CHECK(yg_start(&o) == expected);
        CHECK(find_calls == tried && close_calls == found && open_finds == 0);
        CHECK(version_calls == found && signed_calls == fresh && launch_calls == launch);
        CHECK(marker_calls == 0 && installed_version_calls == 0);
        CHECK(offer_calls == offers && download_calls == 0);
        if (offers) CHECK(offer_text == text && offer_on_use == (ask == YG_START_ASK_ON_USE));
        CHECK(sleeps == (started && o.open_wait_ms ? (after ? 1 : 3) : 0));
        CHECK(slept == (started && o.open_wait_ms ? (after ? 500u : 1200u) : 0u) && last_sleep_ok);
        CHECK(running_calls == 1 + sleeps && steam_calls == 0 && raised_calls == 0);
      }
  /* Feed each helper deadline into the real decision flow. A timed-out signature check must
     never reach launch. An open timeout counts as started only if the channel now answers. */
  for (flavour = 0; flavour < 2; ++flavour)
    for (mask = 0; mask < 4; ++mask) {
      mac_child child;
      int result;
      ++cases;
      memset(&child, 0, sizeof child);
      fake_ms = 0;
      reset();
      result = yg__start_mac_wait(mask & 1 ? YG__START_OPEN_MS : YG__START_CODESIGN_MS,
                                 mac_poll, mac_stop, &child);
      CHECK(result == -1 && child.stops == 1);
      memset(&o, 0, sizeof o);
      o.game = "start-test";
      o.staging = want_staging = (int)flavour;
      o.tray_from = "0.13.1407";
      have_version[0] = 0; have_version[1] = 13; have_version[2] = 1407;
      program_now = &genuine[flavour];
      running = quiet_env = picks_get = 0;
      after = !!(mask & 2);
      installed = finds = version_reads = 1;
      signed_ok = mask & 1 ? 1 : result;
      launches = mask & 1 ? result : 1;
      reset();
      CHECK(yg_start(&o) == (mask == 3 ? YG_START_OPENED : YG_START_DECLINED));
      CHECK(signed_calls == 1 && launch_calls == (int)(mask & 1) && close_calls == 1);
      /* open timed out: up to three looks, 250 ms apart, stopping at the first that sees it */
      CHECK(running_calls == (mask & 1 ? (mask & 2 ? 2 : 4) : 1));
      CHECK(offer_calls == (mask != 3));
      if (offer_calls) CHECK(offer_text == YG__START_TEXT_DIDNT_OPEN);
      CHECK(download_calls == 0 && marker_calls == 0);
      CHECK(mask == 1 ? sleeps == 2 && slept == 500 : sleeps == 0);
    }
  yg__start_test_macos = 0;
  steam_env[0] = steam_env[1] = NULL;
  raised = 0;
}

/* The Linux tray start's pure checks: the desktop entry the app writes, the Exec it may hold, the
   AppImage path rules, the argv and environment it is started with, and the file owner/mode and
   magic rules. No file is read and nothing is started. */
static char linux_text[8192];
/* The entry exactly as desktop/src/linux-desktop.ts desktopEntry writes it (Icon optional). */
static const char *linux_entry(int staging, const char *exec, const char *version, int icon) {
  snprintf(linux_text, sizeof linux_text,
    "[Desktop Entry]\nType=Application\nName=YouGame\n"
    "Comment=Play games from YouGame, Brawl and Project+ in YG Dolphin included\n"
    "Exec=%s\n%sTerminal=false\nCategories=Game;\nMimeType=x-scheme-handler/%s;\n%s%s%s",
    exec, icon ? "Icon=/home/p/.config/yougame-desktop/yougame.png\n" : "",
    staging ? "yougame-staging" : "yougame", version ? "X-YouGame-Version=" : "", version ? version : "",
    version ? "\n" : "");
  return linux_text;
}
static int linux_read(const char *text, int staging, yg__start_linux_entry *e) {
  yg__start_linux_entry_read(text, strlen(text), staging, e);
  return e->named;
}

static void linux_adapter_tests(void) {
  static const char *good_paths[] = {
    "/home/p/Applications/YouGame-0.13.1500-linux-x86_64.AppImage",
    "/home/p/Downloads/YouGame Staging-0.13.1500-linux-x86_64.AppImage", /* a space: quoted */
    "/home/p/yougame.appimage", "/x.AppImage", "/opt/YOUGAME.APPIMAGE",
    "/home/p/Desktop/Release/YouGame.AppImage", /* the repo's desktop/release only, as spelled */
    "/home/p/linux-unpacked-x/YouGame.AppImage", /* not the --dir pattern */
    "/home/p/winx-unpacked/YouGame.AppImage", "/home/p/release/YouGame.AppImage",
    "/home/p/.claude2/YouGame.AppImage", "/home/p/a.b/YouGame.AppImage", "/home/p/...x/Y.AppImage"};
  static const char *bad_paths[] = {
    "", "YouGame.AppImage", "./YouGame.AppImage", "~/YouGame.AppImage", "home/p/YouGame.AppImage",
    "/home/p/.AppImage", "/home/p/YouGame", "/home/p/YouGame.AppImage.sh", "/home/p/YouGame.sh",
    "/usr/bin/yougame", "/home/p/YouGame.AppImag", "/home/p/YouGame.AppImage/",
    "//home/p/YouGame.AppImage", "/home//p/YouGame.AppImage", "/home/./p/YouGame.AppImage",
    "/home/p/../p/YouGame.AppImage", "/home/p/./YouGame.AppImage", "/home/p/../YouGame.AppImage",
    "/home/p/$HOME.AppImage", "/home/p/`id`.AppImage", "/home/p/a\\\\b.AppImage", "/home/p/a\"b.AppImage",
    "/home/p/100%.AppImage", "/home/p/a\tb.AppImage", "/home/p/a\nb.AppImage", "/home/p/a\x7f.AppImage",
    "/home/p/MyWorktrees/x/YouGame.AppImage", "/home/p/agent-worktrees/YouGame.AppImage",
    "/home/p/my-WORKTREE/YouGame.AppImage", "/home/p/YouGame/desktop/release/YouGame.AppImage",
    "/home/p/release/mac/YouGame.AppImage", "/home/p/RELEASE/Mac-Arm64/YouGame.AppImage",
    "/home/p/release/linux-unpacked/YouGame.AppImage", "/home/p/release/Linux-X64-unpacked/YouGame.AppImage",
    "/home/p/win-arm64-unpacked/YouGame.AppImage", "/home/p/release-staging/YouGame.AppImage",
    "/home/p/.claude/YouGame.AppImage", "/home/p/.Claude/YouGame.AppImage",
    "/home/p/worktrees/YouGame.AppImage"};
  static const struct { const char *exec, *path; int x11; } good_execs[] = {
    {"\"/home/p/Applications/YouGame-0.13.1500-linux-x86_64.AppImage\" \"--ozone-platform=x11\" %U",
     "/home/p/Applications/YouGame-0.13.1500-linux-x86_64.AppImage", 1},
    {"\"/home/p/Downloads/YouGame Staging.AppImage\" \"--ozone-platform=x11\" %U",
     "/home/p/Downloads/YouGame Staging.AppImage", 1},
    {"\"/home/p/YouGame.AppImage\" %U", "/home/p/YouGame.AppImage", 0}}; /* before 10-22 */
  static const char *bad_execs[] = {
    "/home/p/YouGame.AppImage %U",                                   /* unquoted */
    "\"/home/p/YouGame.AppImage\"",                                  /* no %U */
    "\"/home/p/YouGame.AppImage\" %u", "\"/home/p/YouGame.AppImage\" %F",
    "\"/home/p/YouGame.AppImage\"  %U", "\"/home/p/YouGame.AppImage\" %U ",
    "\"/home/p/YouGame.AppImage\"\t%U", " \"/home/p/YouGame.AppImage\" %U",
    "\"/home/p/YouGame.AppImage\" %U --evil",
    "\"/home/p/YouGame.AppImage\" \"--no-sandbox\" %U",
    "\"/home/p/YouGame.AppImage\" --ozone-platform=x11 %U",           /* the switch unquoted */
    "\"/home/p/YouGame.AppImage\" \"--ozone-platform=x11\" \"--ozone-platform=x11\" %U",
    "\"/home/p/YouGame.AppImage\" \"--ozone-platform=wayland\" %U",
    "\"/bin/sh\" \"-c\" \"/home/p/YouGame.AppImage\" %U",              /* a shell wrapper */
    "sh -c '/home/p/YouGame.AppImage %U'", "\"/bin/sh\" %U", "\"/usr/bin/env\" \"/home/p/YouGame.AppImage\" %U",
    "env FOO=1 \"/home/p/YouGame.AppImage\" %U", "\"/home/p/run.sh\" %U",
    "\"/home/p/a\\\\\\\\b.AppImage\" %U",                             /* an escaped backslash */
    "\"/home/p/a\\\\\\\"b.AppImage\" %U",                             /* an escaped quote */
    "\"/home/p/100%%.AppImage\" %U", "\"/home/p/$X.AppImage\" %U", "\"YouGame.AppImage\" %U",
    "\"/home/p/worktrees/YouGame.AppImage\" %U", "\"/home/p/YouGame.AppImage %U", "\"\" %U", "", "\"",
    "'/home/p/YouGame.AppImage' %U"};
  static const char *drop[] = {
    "YOUGAME_X11_RELAUNCH=1", "YOUGAME_TEST_LABEL=x", "YOUGAME_=", "ELECTRON_RUN_AS_NODE=1",
    "ELECTRON_ENABLE_LOGGING=1", "NODE_OPTIONS=--require /x.js", "NODE_OPTIONS", "NODE_EXTRA_CA_CERTS=/x.pem",
    "LD_PRELOAD=/home/p/.steam/gameoverlayrenderer.so", "LD_LIBRARY_PATH=/steam-runtime/lib",
    "SteamAppId=480", "SteamGameId=480", "SteamClientLaunch=1", "SteamOverlayGameId=480",
    "APPIMAGE=/home/p/Game.AppImage", "APPDIR=/tmp/.mount_Game", "ARGV0=Game", "OWD=/home/p", "OWD=",
    "LD_AUDIT=/x.so", "LD_BIND_NOW=1", "LD_=", "LD_PRELOADX=1", "STEAM_RUNTIME=/s", "STEAM_RUNTIME_LIBRARY_PATH=/s",
    "PRESSURE_VESSEL_RUNTIME=x", "ENABLE_VK_LAYER_VALVE_steam_overlay_1=1",
    "SDL_GAMECONTROLLER_IGNORE_DEVICES=0x28de/0x1142", "SDL_GAMECONTROLLERCONFIG=x", "SDL_JOYSTICK_HIDAPI=0",
    "DESKTOP_STARTUP_ID=x", "DESKTOP_STARTUP_ID", "XDG_ACTIVATION_TOKEN=x", "APPIMAGELAUNCHER_DISABLE=0",
    "TARGET_APPIMAGE=/home/p/Game.AppImage", "TARGET_APPIMAGE="};
  static const char *keep[] = {
    "DISPLAY=:0", "WAYLAND_DISPLAY=wayland-0", "XDG_RUNTIME_DIR=/run/user/1000", "HOME=/home/p",
    "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus", "XDG_CURRENT_DESKTOP=gamescope",
    "GAMESCOPE_WAYLAND_DISPLAY=gamescope-0", "PATH=/usr/bin", "LANG=C.UTF-8", "yougame_x=1",
    "Yougame_X=1", "ELECTRON=1", "NODE_OPTIONSX=1", "LD=1", "LDX=1", "XLD_PRELOAD=1", "ld_preload=1", "steamappid=1",
    "STEAM_COMPAT_DATA_PATH=/c", "SDL_VIDEODRIVER=x11", "SDL_GAMECONTROLLE=1", "ENABLE_VK=1", "steam_runtime=1",
    "DESKTOP_STARTUP_IDX=1", "XDG_ACTIVATION_TOKENS=1", "XDG_SESSION_TYPE=wayland",
    "SteamAppIdX=1", "APPIMAGEX=1", "OWDX=1", "XOWD=1", "TARGET_APPIMAGEX=1", "XTARGET_APPIMAGE=1", "=", ""};
  yg__start_linux_entry e;
  char path[YG__START_LINUX_PATH_CAP], longpath[YG__START_LINUX_PATH_CAP + 16], exec[YG__START_LINUX_PATH_CAP + 64];
  char *argv[4];
  unsigned char head[16];
  size_t i, k;
  int f, x11;

  ++cases;
  for (i = 0; i < sizeof good_paths / sizeof *good_paths; ++i) CHECK(yg__start_linux_path_ok(good_paths[i]));
  for (i = 0; i < sizeof bad_paths / sizeof *bad_paths; ++i) {
    if (!yg__start_linux_path_ok(bad_paths[i])) { ++checks; continue; }
    fprintf(stderr, "accepted bad path %s\n", bad_paths[i]);
    CHECK(0);
  }
  CHECK(!yg__start_linux_path_ok(NULL));
  /* the cap: 1023 characters fit, 1024 do not */
  memset(longpath, 'a', sizeof longpath);
  longpath[0] = '/';
  memcpy(longpath + YG__START_LINUX_PATH_CAP - 1 - 9, ".AppImage", 10);
  CHECK(strlen(longpath) == YG__START_LINUX_PATH_CAP - 1 && yg__start_linux_path_ok(longpath));
  memset(longpath, 'a', sizeof longpath);
  longpath[0] = '/';
  memcpy(longpath + YG__START_LINUX_PATH_CAP - 9, ".AppImage", 10);
  CHECK(strlen(longpath) == YG__START_LINUX_PATH_CAP && !yg__start_linux_path_ok(longpath));
  /* electron-builder's --dir folders, as os-handlers.ts devPathReason's pattern */
  CHECK(yg__start_build_folder("linux-unpacked", 14, 0) && yg__start_build_folder("win-unpacked", 12, 0));
  CHECK(yg__start_build_folder("linux-arm64-unpacked", 20, 0) && yg__start_build_folder("WIN-ia32-x-unpacked", 19, 0));
  CHECK(!yg__start_build_folder("linux--unpacked", 15, 0) && !yg__start_build_folder("linux-unpacked2", 15, 0));
  CHECK(!yg__start_build_folder("mac-unpacked", 12, 0) && !yg__start_build_folder("linux-x_y-unpacked", 18, 0));
  CHECK(!yg__start_build_folder("linux", 5, 0) && !yg__start_build_folder("win-", 4, 0));

  ++cases;
  for (i = 0; i < sizeof good_execs / sizeof *good_execs; ++i) {
    x11 = -1;
    CHECK(yg__start_linux_exec_parse(good_execs[i].exec, path, sizeof path, &x11));
    CHECK(!strcmp(path, good_execs[i].path) && x11 == good_execs[i].x11);
  }
  for (i = 0; i < sizeof bad_execs / sizeof *bad_execs; ++i) {
    x11 = -1;
    if (!yg__start_linux_exec_parse(bad_execs[i], path, sizeof path, &x11) && x11 == -1) { ++checks; continue; }
    fprintf(stderr, "accepted bad Exec %s\n", bad_execs[i]);
    CHECK(0);
  }
  /* the longest path the entry can hold, quoted */
  memset(longpath, 'a', sizeof longpath);
  longpath[0] = '/';
  memcpy(longpath + YG__START_LINUX_PATH_CAP - 1 - 9, ".AppImage", 10);
  snprintf(exec, sizeof exec, "\"%s\" %%U", longpath);
  CHECK(yg__start_linux_exec_parse(exec, path, sizeof path, &x11) && !strcmp(path, longpath));
  CHECK(!yg__start_linux_exec_parse(exec, path, strlen(longpath), &x11));

  /* The entry the app writes, for each flavour, with and without its icon and the X11 switch. */
  ++cases;
  for (f = 0; f < 2; ++f) {
    const char *own = good_execs[0].exec;
    CHECK(linux_read(linux_entry(f, own, "0.13.1500", 1), f, &e));
    CHECK(e.versioned && e.version[0] == 0 && e.version[1] == 13 && e.version[2] == 1500 && e.x11 == 1);
    CHECK(!strcmp(e.path, good_execs[0].path));
    CHECK(linux_read(linux_entry(f, good_execs[2].exec, "1.2.3", 0), f, &e) && e.x11 == 0 && e.versioned);
    /* the other flavour's entry */
    CHECK(!linux_read(linux_entry(!f, own, "0.13.1500", 1), f, &e) && !e.path[0]);
    /* no version, or not three numbers: the app's entry, version unreadable */
    CHECK(linux_read(linux_entry(f, own, NULL, 1), f, &e) && !e.versioned);
    CHECK(linux_read(linux_entry(f, own, "0.13", 1), f, &e) && !e.versioned);
    CHECK(linux_read(linux_entry(f, own, "0.13.1500-beta", 1), f, &e) && !e.versioned);
    CHECK(linux_read(linux_entry(f, own, "0.13.65536", 1), f, &e) && !e.versioned);
    /* a refused Exec refuses the entry */
    for (i = 0; i < sizeof bad_execs / sizeof *bad_execs; ++i)
      CHECK(!linux_read(linux_entry(f, bad_execs[i], "0.13.1500", 1), f, &e) && !e.path[0]);
  }
  {
    static const char *const bad_entries[] = {
      /* missing or wrong keys */
      "[Desktop Entry]\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\nMimeType=x-scheme-handler/yougame;\n",
      "[Desktop Entry]\nType=Link\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\nMimeType=x-scheme-handler/yougame;\n",
      "[Desktop Entry]\nType=Application\nName=Other\nExec=\"/h/Y.AppImage\" %U\nMimeType=x-scheme-handler/yougame;\n",
      "[Desktop Entry]\nType=Application\nName=YouGame\nMimeType=x-scheme-handler/yougame;\n",
      "[Desktop Entry]\nType=Application\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\n",
      "[Desktop Entry]\nType=Application\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\n"
        "MimeType=x-scheme-handler/yougame;x-scheme-handler/other;\n",
      "[Desktop Entry]\nType=Application\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\nMimeType=x-scheme-handler/yougame\n",
      /* a key twice (a second Exec could be read by a desktop instead of the first) */
      "[Desktop Entry]\nType=Application\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\nExec=\"/h/Y.AppImage\" %U\n"
        "MimeType=x-scheme-handler/yougame;\n",
      "[Desktop Entry]\nType=Application\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\nExec=/bin/sh\n"
        "MimeType=x-scheme-handler/yougame;\n",
      "[Desktop Entry]\nType=Application\nType=Application\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\n"
        "MimeType=x-scheme-handler/yougame;\n",
      /* keys outside [Desktop Entry]: before any group, or only in a later group */
      "Type=Application\n[Desktop Entry]\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\nMimeType=x-scheme-handler/yougame;\n",
      "[Desktop Entry]\nType=Application\nName=YouGame\nMimeType=x-scheme-handler/yougame;\n"
        "[Desktop Action x]\nExec=\"/h/Y.AppImage\" %U\n",
      "[Other]\n[Desktop Entry]\nType=Application\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\n"
        "MimeType=x-scheme-handler/yougame;\n",
      "[Desktop Entry] \nType=Application\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\nMimeType=x-scheme-handler/yougame;\n",
      /* line endings and spacing the app never writes */
      "[Desktop Entry]\r\nType=Application\r\nName=YouGame\r\nExec=\"/h/Y.AppImage\" %U\r\n"
        "MimeType=x-scheme-handler/yougame;\r\n",
      "[Desktop Entry]\nType = Application\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\nMimeType=x-scheme-handler/yougame;\n",
      "[Desktop Entry]\nType=Application\nName=YouGame\nExec= \"/h/Y.AppImage\" %U\nMimeType=x-scheme-handler/yougame;\n",
      "", "\n\n", "[Desktop Entry]\n"};
    static const char *const good_entries[] = {
      /* comments and blank lines before the group; a later group's keys are not read */
      "# written by YouGame\n\n[Desktop Entry]\nType=Application\nName=YouGame\nExec=\"/h/Y.AppImage\" %U\n"
        "MimeType=x-scheme-handler/yougame;\n[Desktop Action x]\nExec=/bin/sh\nType=Link\n",
      /* localized and unknown keys are skipped; no newline at the end */
      "[Desktop Entry]\nName[fr]=Autre\nType=Application\nTryExec=/bin/sh\nName=YouGame\nX-Other=1\n"
        "Exec=\"/h/Y.AppImage\" %U\nMimeType=x-scheme-handler/yougame;"};
    ++cases;
    for (i = 0; i < sizeof bad_entries / sizeof *bad_entries; ++i) {
      if (!linux_read(bad_entries[i], 0, &e) && !e.path[0] && !e.versioned) { ++checks; continue; }
      fprintf(stderr, "accepted bad entry %u\n", (unsigned)i);
      CHECK(0);
    }
    for (i = 0; i < sizeof good_entries / sizeof *good_entries; ++i)
      CHECK(linux_read(good_entries[i], 0, &e) && !strcmp(e.path, "/h/Y.AppImage") && !e.x11);
    /* a NUL byte inside the text, and a text over 4 KiB, are refused */
    yg__start_linux_entry_read(good_entries[0], strlen(good_entries[0]) + 1, 0, &e);
    CHECK(!e.named);
    memset(linux_text, '#', sizeof linux_text);
    memcpy(linux_text, good_entries[0], strlen(good_entries[0]));
    linux_text[YG__START_LINUX_ENTRY_CAP] = 0;
    yg__start_linux_entry_read(linux_text, YG__START_LINUX_ENTRY_CAP, 0, &e);
    CHECK(e.named); /* exactly 4096 bytes: read (the rest is a comment line) */
    linux_text[YG__START_LINUX_ENTRY_CAP + 1] = 0;
    linux_text[YG__START_LINUX_ENTRY_CAP] = '#';
    yg__start_linux_entry_read(linux_text, YG__START_LINUX_ENTRY_CAP + 1, 0, &e);
    CHECK(!e.named);
  }

  /* argv: the AppImage itself, the entry's X11 switch when it had one, the tray link; nothing else. */
  ++cases;
  strcpy(path, good_execs[0].path);
  yg__start_linux_launch_argv(path, 1, 0, argv);
  CHECK(argv[0] == path && !strcmp(argv[1], "--ozone-platform=x11") && !strcmp(argv[2], "yougame://tray") && !argv[3]);
  yg__start_linux_launch_argv(path, 0, 1, argv);
  CHECK(argv[0] == path && !strcmp(argv[1], "yougame-staging://tray") && !argv[2]);

  ++cases;
  for (i = 0; i < sizeof drop / sizeof *drop; ++i) {
    if (yg__start_linux_env_drop(drop[i], NULL)) { ++checks; continue; }
    fprintf(stderr, "kept %s\n", drop[i]);
    CHECK(0);
  }
  for (i = 0; i < sizeof keep / sizeof *keep; ++i) {
    if (!yg__start_linux_env_drop(keep[i], NULL)) { ++checks; continue; }
    fprintf(stderr, "dropped %s\n", keep[i]);
    CHECK(0);
  }
  CHECK(!yg__start_linux_env_drop(NULL, NULL));
  CHECK(!yg__start_linux_env_drop(NULL, "/tmp/.mount_GameAb12"));

  /* An AppImage game's mount: a variable that is not a path list goes whole when a ':'-part of its
     value is APPDIR or inside it; path lists are never dropped here (child_env filters them part by
     part); names alone never count; an APPDIR that is empty, "/" or relative drops nothing more. */
  ++cases;
  {
    static const char *const into[] = {"GDK_PIXBUF_MODULE_FILE=/tmp/.mount_GameAb12/usr/lib/loaders.cache",
      "GIO_MODULE_DIR=/tmp/.mount_GameAb12/usr/lib/gio", "GSETTINGS_SCHEMA_DIR=/tmp/.mount_GameAb12/usr/share/s",
      "PYTHONHOME=/tmp/.mount_GameAb12/usr", "X=/tmp/.mount_GameAb12", "Y=/opt/a:/tmp/.mount_GameAb12/b",
      "Z=/tmp/.mount_GameAb12/"};
    static const char *const outside[] = {"PATH=/tmp/.mount_GameAb12/usr/bin:/usr/bin",
      "XDG_DATA_DIRS=/usr/share:/tmp/.mount_GameAb12/usr/share", "GTK_PATH=/tmp/.mount_GameAb12/usr/lib/gtk-3.0",
      "QT_PLUGIN_PATH=/tmp/.mount_GameAb12/usr/plugins", "PERL5LIB=/tmp/.mount_GameAb12/perl",
      "GST_PLUGIN_SYSTEM_PATH_1_0=/tmp/.mount_GameAb12/gst", "GIO_EXTRA_MODULES=/tmp/.mount_GameAb12/gio",
      "HOME=/home/p", "DISPLAY=:0", "TMP_mount_GameAb12=1", "/tmp/.mount_GameAb12=x",
      "OLD=/tmp/.mount_GameAb1", "NEW=/tmp/.mount_GameAb123", "IN=x/tmp/.mount_GameAb12", "Y="};
    static const char *const no_mount[] = {"", "/", "//", "tmp", NULL};
    const char *mount = "/tmp/.mount_GameAb12";
    for (i = 0; i < sizeof into / sizeof *into; ++i) {
      CHECK(yg__start_linux_env_drop(into[i], mount));
      CHECK(yg__start_linux_env_drop(into[i], "/tmp/.mount_GameAb12/"));
      CHECK(!yg__start_linux_env_drop(into[i], NULL));
      CHECK(!yg__start_linux_env_drop(into[i], "/opt/other"));
      for (k = 0; k < sizeof no_mount / sizeof *no_mount; ++k)
        CHECK(!yg__start_linux_env_drop(into[i], no_mount[k]));
    }
    for (i = 0; i < sizeof outside / sizeof *outside; ++i) CHECK(!yg__start_linux_env_drop(outside[i], mount));
  }

  /* Path lists by name: PATH and names ending in PATH, _DIRS or _PATH_1_0, PERLLIB, PERL5LIB and
     GIO_EXTRA_MODULES; nothing else. */
  ++cases;
  {
    static const char *const lists[] = {"PATH", "XDG_DATA_DIRS", "XDG_CONFIG_DIRS", "GTK_PATH",
      "QT_PLUGIN_PATH", "PYTHONPATH", "GST_PLUGIN_SYSTEM_PATH", "GST_PLUGIN_SYSTEM_PATH_1_0",
      "GST_PLUGIN_PATH_1_0", "PERLLIB", "PERL5LIB", "GIO_EXTRA_MODULES", "MANPATH", "LIBRARY_PATH"};
    static const char *const singles[] = {"GDK_PIXBUF_MODULE_FILE", "GIO_MODULE_DIR", "GSETTINGS_SCHEMA_DIR",
      "PYTHONHOME", "HOME", "PAT", "PATHX", "PERL5LIBX", "XDG_DATA_DIR", "_DIR", "", "PERL"};
    for (i = 0; i < sizeof lists / sizeof *lists; ++i) CHECK(yg__start_linux_env_list(lists[i], strlen(lists[i])));
    for (i = 0; i < sizeof singles / sizeof *singles; ++i)
      CHECK(!yg__start_linux_env_list(singles[i], strlen(singles[i])));
    CHECK(!yg__start_linux_env_list("PATHS=x", 5) && yg__start_linux_env_list("PATH=x", 4));
  }

  /* APPDIR itself or below it ("dir" or "dir/..."), never a lookalike or a relative/root APPDIR. */
  ++cases;
  {
    CHECK(yg__start_linux_in_appdir("/tmp/gameapp", 12, "/tmp/gameapp"));
    CHECK(yg__start_linux_in_appdir("/tmp/gameapp/usr/bin", 20, "/tmp/gameapp"));
    CHECK(yg__start_linux_in_appdir("/tmp/gameapp/", 13, "/tmp/gameapp"));
    CHECK(yg__start_linux_in_appdir("/tmp/gameapp/usr", 16, "/tmp/gameapp/"));
    CHECK(yg__start_linux_in_appdir("/tmp/gameapp:/usr/bin", 12, "/tmp/gameapp")); /* only n bytes count */
    CHECK(!yg__start_linux_in_appdir("/tmp/gameapp2", 13, "/tmp/gameapp"));
    CHECK(!yg__start_linux_in_appdir("/tmp/gameapp2/bin", 17, "/tmp/gameapp"));
    CHECK(!yg__start_linux_in_appdir("/tmp/game", 9, "/tmp/gameapp"));
    CHECK(!yg__start_linux_in_appdir("/tmp/gameapp", 11, "/tmp/gameapp"));
    CHECK(!yg__start_linux_in_appdir("", 0, "/tmp/gameapp"));
    CHECK(!yg__start_linux_in_appdir("x/tmp/gameapp", 13, "/tmp/gameapp"));
    CHECK(!yg__start_linux_in_appdir("/usr/bin", 8, "/"));
    CHECK(!yg__start_linux_in_appdir("/usr/bin", 8, "//"));
    CHECK(!yg__start_linux_in_appdir("/", 1, "//") && !yg__start_linux_in_appdir("//x", 3, "//"));
    CHECK(!yg__start_linux_in_appdir("tmp/x", 5, "tmp"));
    CHECK(!yg__start_linux_in_appdir("/tmp/x", 6, ""));
    CHECK(!yg__start_linux_in_appdir("/tmp/x", 6, NULL));
  }

  /* The child's whole environment: the drops above, path lists filtered part by part (gone when
     nothing is left), PATH defaulted when missing or empty, the launch tokens gone, and AppImageLauncher
     kept away (a game's own value replaced by ours). */
  ++cases;
  {
    char *src[] = {(char *)"HOME=/home/p", (char *)"APPDIR=/tmp/.mount_GameAb12",
      (char *)"PATH=/tmp/.mount_GameAb12/usr/bin:/usr/bin", (char *)"DISPLAY=:0",
      (char *)"DESKTOP_STARTUP_ID=game-1234_TIME5", (char *)"XDG_ACTIVATION_TOKEN=abc",
      (char *)"APPIMAGELAUNCHER_DISABLE=0", (char *)"XDG_DATA_DIRS=/tmp/.mount_GameAb12/usr/share:/usr/share",
      (char *)"LD_PRELOAD=/x.so", (char *)"APPDIR=/second", (char *)"OTHER=/second/x",
      (char *)"GTK_PATH=/tmp/.mount_GameAb12/usr/lib/gtk-3.0", (char *)"GIO_MODULE_DIR=/tmp/.mount_GameAb12/gio",
      NULL};
    static const char *const want[] = {"HOME=/home/p", "PATH=/usr/bin", "DISPLAY=:0", "XDG_DATA_DIRS=/usr/share",
      "OTHER=/second/x", "APPIMAGELAUNCHER_DISABLE=1"};
    char **out = yg__start_linux_child_env(src);
    CHECK(out != NULL);
    if (out) {
      for (i = 0; i < sizeof want / sizeof *want; ++i) CHECK(out[i] && !strcmp(out[i], want[i]));
      CHECK(out[sizeof want / sizeof *want] == NULL);
      free(out);
    }
  }
  /* Seam cases: one list at a time, APPDIR=/tmp/gameapp. */
  ++cases;
  {
    static const struct { const char *in, *want; } lists[] = {
      /* a mixed PATH keeps the rest */
      {"PATH=/tmp/gameapp/usr/bin:/usr/bin:/bin", "PATH=/usr/bin:/bin"},
      /* a PATH entirely inside APPDIR becomes the default */
      {"PATH=/tmp/gameapp/usr/bin:/tmp/gameapp/bin", YG__START_DEFAULT_PATH},
      {"PATH=/tmp/gameapp", YG__START_DEFAULT_PATH},
      {"PATH=", YG__START_DEFAULT_PATH},
      /* an APPDIR lookalike stays */
      {"PATH=/tmp/gameapp2/bin:/tmp/gameapp/bin:/usr/bin", "PATH=/tmp/gameapp2/bin:/usr/bin"},
      {"PATH=/usr/bin:/bin", "PATH=/usr/bin:/bin"},
      /* empty parts (the current folder) go too once a part is taken out, else stay */
      {"PATH=/usr/bin::/tmp/gameapp/x:", "PATH=/usr/bin"},
      {"PATH=:/tmp/gameapp/bin:", YG__START_DEFAULT_PATH},
      {"PATH=/tmp/gameapp/bin::", YG__START_DEFAULT_PATH},
      {"PATH=/usr/bin::/bin:", "PATH=/usr/bin::/bin:"},
      {"XDG_DATA_DIRS=:/usr/share::/tmp/gameapp/s", "XDG_DATA_DIRS=/usr/share"},
      /* XDG_DATA_DIRS the same way */
      {"XDG_DATA_DIRS=/usr/local/share:/tmp/gameapp/usr/share:/usr/share", "XDG_DATA_DIRS=/usr/local/share:/usr/share"},
      {"XDG_DATA_DIRS=/tmp/gameapp2/share:/tmp/gameapp/share", "XDG_DATA_DIRS=/tmp/gameapp2/share"},
      {"XDG_CONFIG_DIRS=/tmp/gameapp/etc/xdg:/etc/xdg", "XDG_CONFIG_DIRS=/etc/xdg"},
      {"PYTHONPATH=/tmp/gameapp/lib:/opt/py", "PYTHONPATH=/opt/py"},
      {"PERL5LIB=/tmp/gameapp/perl:/usr/share/perl5", "PERL5LIB=/usr/share/perl5"},
      {"GST_PLUGIN_SYSTEM_PATH_1_0=/usr/lib/gst:/tmp/gameapp/gst", "GST_PLUGIN_SYSTEM_PATH_1_0=/usr/lib/gst"},
      /* single values inside APPDIR go whole, even list-shaped ones; outside stay */
      {"VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/a.json:/tmp/gameapp/icd.json", NULL},
      {"GDK_PIXBUF_MODULE_FILE=/tmp/gameapp/loaders.cache", NULL},
      {"GSETTINGS_SCHEMA_DIR=/tmp/gameapp/share/glib-2.0/schemas", NULL},
      {"GIO_MODULE_DIR=/tmp/gameapp2/gio", "GIO_MODULE_DIR=/tmp/gameapp2/gio"}};
    static const char *const gone[] = {"XDG_DATA_DIRS=/tmp/gameapp/share", "GTK_PATH=/tmp/gameapp/gtk:/tmp/gameapp",
      "QT_PLUGIN_PATH=/tmp/gameapp/plugins", "PERLLIB=/tmp/gameapp/p"};
    for (i = 0; i < sizeof lists / sizeof *lists; ++i) {
      int is_path = !strncmp(lists[i].in, "PATH=", 5);
      char *src[] = {(char *)"APPDIR=/tmp/gameapp", (char *)lists[i].in, (char *)"PATH=/x", NULL};
      char **out;
      if (is_path) src[2] = NULL;
      out = yg__start_linux_child_env(src);
      CHECK(out != NULL);
      if (!out) continue;
      if (lists[i].want && strcmp(lists[i].want, YG__START_DEFAULT_PATH)) {
        CHECK(out[0] && !strcmp(out[0], lists[i].want));
        k = 1;
      } else {
        k = 0;
      }
      if (!is_path) { CHECK(out[k] && !strcmp(out[k], "PATH=/x")); ++k; }
      else if (!lists[i].want || !strcmp(lists[i].want, YG__START_DEFAULT_PATH)) {
        CHECK(out[k] && !strcmp(out[k], YG__START_DEFAULT_PATH)); ++k;
      }
      CHECK(out[k] && !strcmp(out[k], "APPIMAGELAUNCHER_DISABLE=1") && out[k + 1] == NULL);
      free(out);
    }
    for (i = 0; i < sizeof gone / sizeof *gone; ++i) {
      char *src[] = {(char *)"APPDIR=/tmp/gameapp/", (char *)gone[i], (char *)"PATH=/usr/bin", NULL};
      char **out = yg__start_linux_child_env(src);
      CHECK(out && !strcmp(out[0], "PATH=/usr/bin") && !strcmp(out[1], "APPIMAGELAUNCHER_DISABLE=1") && !out[2]);
      free(out);
    }
  }
  /* Two PATHs: the first, all inside the mount, goes; the second is kept and no default is added.
     An APPDIR holding ':' never matches (parts are split there). */
  ++cases;
  {
    char *two[] = {(char *)"APPDIR=/tmp/gameapp", (char *)"PATH=/tmp/gameapp/bin", (char *)"PATH=/usr/bin", NULL};
    char *colon[] = {(char *)"APPDIR=/tmp/a:b", (char *)"PATH=/tmp/a:b/bin:/usr/bin", NULL};
    char **out = yg__start_linux_child_env(two);
    CHECK(out && !strcmp(out[0], "PATH=/usr/bin") && !strcmp(out[1], "APPIMAGELAUNCHER_DISABLE=1") && !out[2]);
    free(out);
    out = yg__start_linux_child_env(colon);
    CHECK(out && out[0] == colon[1] && !strcmp(out[1], "APPIMAGELAUNCHER_DISABLE=1") && !out[2]);
    free(out);
  }
  /* No APPDIR: lists stay as they are; PATH still defaulted when missing or empty. */
  ++cases;
  {
    char *keep[] = {(char *)"PATH=/tmp/gameapp/bin:/usr/bin", (char *)"XDG_DATA_DIRS=/tmp/gameapp/share", NULL};
    char *none[] = {NULL};
    char *empty[] = {(char *)"PATH=", (char *)"HOME=/h", NULL};
    char **out = yg__start_linux_child_env(keep);
    CHECK(out && out[0] == keep[0] && out[1] == keep[1] && !strcmp(out[2], "APPIMAGELAUNCHER_DISABLE=1") && !out[3]);
    free(out);
    out = yg__start_linux_child_env(none);
    CHECK(out && !strcmp(out[0], YG__START_DEFAULT_PATH) && !strcmp(out[1], "APPIMAGELAUNCHER_DISABLE=1") && !out[2]);
    free(out);
    out = yg__start_linux_child_env(empty);
    CHECK(out && !strcmp(out[0], "HOME=/h") && !strcmp(out[1], YG__START_DEFAULT_PATH) &&
          !strcmp(out[2], "APPIMAGELAUNCHER_DISABLE=1") && !out[3]);
    free(out);
  }

  /* Owner and mode: this user or root, never writable by others; group-writable only for the
     user's own primary group (uid 1000, gid 1000 here). */
  ++cases;
  CHECK(yg__start_linux_mode_ok(1000, 1000, 0100755, 1000, 1000));
  CHECK(yg__start_linux_mode_ok(1000, 1000, 0100775, 1000, 1000)); /* Ubuntu's umask 002 */
  CHECK(yg__start_linux_mode_ok(0, 0, 0100755, 1000, 1000));
  CHECK(yg__start_linux_mode_ok(1000, 50, 040700, 1000, 1000));
  CHECK(!yg__start_linux_mode_ok(1001, 1000, 0100755, 1000, 1000)); /* another user's */
  CHECK(!yg__start_linux_mode_ok(1000, 1000, 0100777, 1000, 1000)); /* anyone may write */
  CHECK(!yg__start_linux_mode_ok(1000, 1000, 0100757, 1000, 1000));
  CHECK(!yg__start_linux_mode_ok(1000, 100, 0100775, 1000, 1000));  /* a shared group may write */
  CHECK(!yg__start_linux_mode_ok(1000, 100, 0100775, 1000, 100));   /* primary, but shared (users) */
  CHECK(yg__start_linux_mode_ok(1000, 100, 0100755, 1000, 100));    /* ... fine when it cannot write */
  CHECK(!yg__start_linux_mode_ok(0, 0, 041777, 1000, 1000));        /* /tmp */
  CHECK(!yg__start_linux_mode_ok(0, 0, 0100775, 1000, 1000));       /* root's, group root writes */

  ++cases;
  memset(head, 0, sizeof head);
  memcpy(head, "\x7f" "ELF\x02\x01\x01\x00" "AI\x02", 11);
  CHECK(yg__start_appimage_magic(head, 16) && yg__start_appimage_magic(head, 11));
  CHECK(!yg__start_appimage_magic(head, 10));
  head[10] = 1; /* a type 1 AppImage */
  CHECK(!yg__start_appimage_magic(head, 16));
  head[10] = 2;
  head[9] = 'X';
  CHECK(!yg__start_appimage_magic(head, 16)); /* a plain ELF program */
  memcpy(head, "#!/bin/sh\nexec x", 16);
  CHECK(!yg__start_appimage_magic(head, 16)); /* a script */

  /* Steam's markers count when set and not blank (desktop/src/steam-input.ts trims the same way). */
  ++cases;
  CHECK(!yg__start_linux_steam_value(NULL));
  CHECK(!yg__start_linux_steam_value(""));
  CHECK(!yg__start_linux_steam_value(" "));
  CHECK(!yg__start_linux_steam_value(" \t\r\n\v\f"));
  CHECK(yg__start_linux_steam_value("0")); /* a non-Steam shortcut's SteamAppId */
  CHECK(yg__start_linux_steam_value(" 480 "));
  CHECK(yg__start_linux_steam_value("x"));
  CHECK(sizeof yg__start_steam_markers / sizeof *yg__start_steam_markers == 4);
  CHECK(!strcmp(yg__start_steam_markers[0], "SteamAppId") && !strcmp(yg__start_steam_markers[1], "SteamGameId"));
  CHECK(!strcmp(yg__start_steam_markers[2], "SteamClientLaunch") && !strcmp(yg__start_steam_markers[3], "SteamOverlayGameId"));
}

/* Linux takes the same find/identity/version/check/launch sequence as Mac (the file checks stand
   where the signature is), never reads a Windows update marker, and shows the same texts. */
static void linux_tests(void) {
  unsigned flavour, tray, mask;
  yg_start_options o;
  yg__start_test_windows = yg__start_test_macos = 0;
  yg__start_test_linux = 1;
  marker = marker_later = 1;
  marker_cost = 0;
  download = 0;
  for (flavour = 0; flavour < 2; ++flavour)
    for (tray = 0; tray < TRAYS; ++tray)
      for (mask = 0; mask < 8192 * 3; ++mask) {
        int ask = (int)(mask / 8192);
        int tried, found, named, fresh, launch, started, quiet, offers, text, steam;
        yg_start_result expected;
        ++cases;
        memset(&o, 0, sizeof o);
        o.game = "start-test";
        o.staging = want_staging = (int)flavour;
        o.tray_from = trays[tray].tray_from;
        memcpy(have_version, trays[tray].have, sizeof have_version);
        version_reads = !!(mask & 1);
        signed_ok = !!(mask & 2);
        launches = !!(mask & 4);
        after = !!(mask & 8);
        o.open_wait_ms = (mask & 16) ? 1200 : 0;
        o.no_open = !!(mask & 32);
        o.quiet = !!(mask & 64);
        quiet_env = !!(mask & 128);
        finds = !!(mask & 256);
        program_now = (mask & 512) ? &genuine[flavour] : &uninstaller[flavour];
        picks_get = !!(mask & 1024);
        o.ask = ask;
        steam = !!(mask & 2048);
        memset(steam_env, 0, sizeof steam_env);
        if (steam) steam_env[tray % 4] = tray < 4 ? "480" : " 0"; /* each marker; a shortcut's 0 */
        raised = !!(mask & 4096);
        running = 0;
        installed = 1;
        quiet = o.quiet || quiet_env;
        tried = !quiet && !o.no_open && !steam && !raised && trays[tray].valid;
        found = tried && finds;
        named = found && (mask & 512);
        fresh = named && version_reads && trays[tray].new_enough;
        launch = fresh && signed_ok;
        started = launch && launches;
        offers = !quiet && ask != YG_START_ASK_LATER && !(started && (!o.open_wait_ms || after));
        text = !named ? YG__START_TEXT_NOT_RUNNING : !fresh ? YG__START_TEXT_UPDATE :
          !signed_ok ? YG__START_TEXT_NOT_RUNNING : YG__START_TEXT_DIDNT_OPEN;
        expected = !offers ? (started && (!o.open_wait_ms || after) ? YG_START_OPENED : YG_START_INSTALLED) :
          picks_get ? YG_START_UNAVAILABLE : YG_START_DECLINED;
        reset();
        CHECK(yg_start(&o) == expected);
        CHECK(find_calls == tried && named_calls == found && close_calls == found && open_finds == 0);
        CHECK(version_calls == named && signed_calls == fresh && launch_calls == launch);
        CHECK(marker_calls == 0 && installed_version_calls == 0);
        /* Raised rights, or Steam started the game: never started here */
        CHECK(raised_calls == (!quiet && !o.no_open) && steam_calls == (!quiet && !o.no_open && !raised));
        CHECK(offer_calls == offers && download_calls == (offers && picks_get));
        if (offers) CHECK(offer_text == text && offer_on_use == (ask == YG_START_ASK_ON_USE));
        if (launch_calls) CHECK(program_now == &genuine[flavour] && trays[tray].new_enough && signed_calls);
        CHECK(sleeps == (started && o.open_wait_ms ? (after ? 1 : 3) : 0));
        CHECK(slept == (started && o.open_wait_ms ? (after ? 500u : 1200u) : 0u) && last_sleep_ok);
        CHECK(running_calls == 1 + sleeps);
      }
  /* The Linux tray floor raises a lower tray_from: an app older than the floor is never started (it would
     open its whole window over the game) and the window says it needs an update; at the floor it starts.
     Each flavour reads its own floor. */
  for (flavour = 0; flavour < 2; ++flavour) {
    unsigned at;
    for (at = 0; at < 2; ++at) {
      ++cases;
      memset(&o, 0, sizeof o);
      o.game = "start-test";
      o.staging = want_staging = (int)flavour;
      o.tray_from = "0.13.1407";
      test_linux_floor = flavour ? "0.0.0" : "0.13.2000";
      test_linux_floor_staging = flavour ? "0.13.2000" : "0.0.0";
      have_version[0] = 0, have_version[1] = 13, have_version[2] = at ? 2000 : 1999;
      version_reads = signed_ok = launches = finds = 1;
      after = picks_get = raised = quiet_env = 0;
      o.open_wait_ms = 0;
      o.ask = 0;
      memset(steam_env, 0, sizeof steam_env);
      program_now = &genuine[flavour];
      running = 0;
      installed = 1;
      reset();
      (void)yg_start(&o);
      CHECK(version_calls == 1 && launch_calls == at);
      if (!at) CHECK(offer_calls == 1 && offer_text == YG__START_TEXT_UPDATE);
    }
  }
  test_linux_floor = test_linux_floor_staging = "0.0.0";
  /* Not installed: never looked for, the small window offers YouGame. */
  ++cases;
  memset(&o, 0, sizeof o);
  o.game = "start-test";
  o.tray_from = "0.13.1407";
  want_staging = running = quiet_env = picks_get = 0;
  installed = 0;
  reset();
  CHECK(yg_start(&o) == YG_START_DECLINED && !find_calls && offer_text == YG__START_TEXT_MISSING);
  memset(steam_env, 0, sizeof steam_env);
  raised = 0;
  yg__start_test_linux = 0;
  marker = marker_later = 0;
}

/* Decision 5 ("once, then at the button"): Play offline pressed in the window at start is
   noted, and from then on that game starts quietly and asks at its YouGame button. Never noted or
   read for a game that needs YouGame (it asks every start), on use, or from the administrator window.
   Also: the fake player pressing the window's real buttons, and the game's name reaching the window. */
static void offline_tests(void) {
  yg_start_options o;
  memset(&o, 0, sizeof o);
  o.game = "start-test";
  o.tray_from = "0.13.1407";
  yg__start_test_windows = 1;
  yg__start_test_macos = 0;
  want_staging = running = after = installed = quiet_env = finds = version_reads = signed_ok = launches = 0;
  up_after_launch = raised = marker = marker_later = 0;
  have_version[0] = 0; have_version[1] = 13; have_version[2] = 1407;
  program_now = &genuine[0];
  press_main = 1;
  picks_get = 0;
  download = 1;
  /* At start, no YouGame: Play offline declines and is noted. */
  ++cases;
  reset();
  CHECK(yg_start(&o) == YG_START_DECLINED && offer_calls == 1 && offline_reads == 1 && offline_notes == 1);
  CHECK(offline_seen && strcmp(last_win.later_label, "Play offline") == 0);
  /* The next start: quiet, no window, the game hears what was found and asks at its button. */
  ++cases;
  reset();
  offline_seen = 1;
  CHECK(yg_start(&o) == YG_START_MISSING && !offer_calls && offline_reads == 1 && !offline_notes);
  ++cases;
  reset();
  offline_seen = 1;
  installed = 1;
  o.no_open = 1;
  CHECK(yg_start(&o) == YG_START_INSTALLED && !offer_calls && !find_calls && !download_calls);
  installed = 0;
  o.no_open = 0;
  /* ...and at the button (on use) the window still comes up, and is not noted again. */
  ++cases;
  reset();
  offline_seen = 1;
  o.ask = YG_START_ASK_ON_USE;
  CHECK(yg_start(&o) == YG_START_DECLINED && offer_calls == 1 && last_win.on_use);
  CHECK(!offline_reads && !offline_notes);
  /* Asked later: nothing read, nothing noted. */
  ++cases;
  reset();
  o.ask = YG_START_ASK_LATER;
  CHECK(yg_start(&o) == YG_START_MISSING && !offer_calls && !offline_reads && !offline_notes);
  o.ask = YG_START_ASK_AT_START;
  /* Quiet: never read. */
  ++cases;
  reset();
  o.quiet = 1;
  CHECK(yg_start(&o) == YG_START_MISSING && !offline_reads);
  o.quiet = 0;
  /* A game that needs YouGame: Quit, never noted, and a note from before changes nothing. */
  ++cases;
  reset();
  o.needs = 1;
  offline_seen = 1;
  CHECK(yg_start(&o) == YG_START_DECLINED && offer_calls == 1 && !offline_reads && !offline_notes);
  CHECK(strcmp(last_win.later_label, "Quit") == 0 && !last_win.facts);
  o.needs = 0;
  /* Get YouGame without a worker: the download page, not noted. */
  ++cases;
  reset();
  picks_get = 1;
  CHECK(yg_start(&o) == YG_START_OFFERED && download_calls == 1 && !offline_notes);
  CHECK(last_win.answer == YG__START_ANSWER_GET && strcmp(last_win.main_label, "Get YouGame") == 0);
  /* Installed, not running (Windows): the main button is Open YouGame, and pressing it starts it. */
  ++cases;
  reset();
  installed = finds = version_reads = signed_ok = launches = 1;
  o.no_open = 1; /* no start before the window */
  CHECK(yg_start(&o) == YG_START_OPENED && offer_text == YG__START_TEXT_NOT_RUNNING);
  CHECK(last_win.answer == YG__START_ANSWER_OPEN && strcmp(last_win.main_label, "Open YouGame") == 0);
  CHECK(launch_calls == 1 && !download_calls && !offline_notes);
  /* ...and if it won't start, the download page. */
  ++cases;
  reset();
  launches = 0;
  CHECK(yg_start(&o) == YG_START_OFFERED && launch_calls == 1 && download_calls == 1);
  launches = 1;
  /* macOS: no Open from the window; the main button is Get YouGame. */
  ++cases;
  yg__start_test_windows = 0;
  yg__start_test_macos = 1;
  reset();
  CHECK(yg_start(&o) == YG_START_OFFERED && !launch_calls && download_calls == 1);
  CHECK(last_win.answer == YG__START_ANSWER_GET && strstr(last_win.body, "Open it yourself"));
  yg__start_test_windows = 1;
  yg__start_test_macos = 0;
  /* As administrator: one button; it only declines, and is not noted. */
  ++cases;
  reset();
  raised = 1;
  CHECK(yg_start(&o) == YG_START_DECLINED && offer_text == YG__START_TEXT_RAISED);
  CHECK(!last_win.later_label && !launch_calls && !download_calls && !offline_notes && offline_reads == 1);
  raised = 0;
  o.no_open = 0;
  installed = finds = version_reads = signed_ok = launches = 0;
  /* The game's name reaches the window; an unusable one reads as "this game". */
  ++cases;
  reset();
  picks_get = 0;
  o.name = "Orb Duel";
  yg_start(&o);
  CHECK(strcmp(last_win.title, "Play Orb Duel online") == 0 && strcmp(last_win.body, "Online play needs the YouGame app.") == 0);
  ++cases;
  reset();
  o.name = "Orb%sDuel";
  yg_start(&o);
  CHECK(strcmp(last_win.title, "Play online with YouGame") == 0 && strcmp(last_win.body, "Online play needs the YouGame app.") == 0);
  /* Windows first installs use the same production words as macOS, including staging. */
  ++cases;
  reset();
  o.name = "Orb Duel";
  o.staging = want_staging = 1;
  CHECK(yg_start(&o) == YG_START_DECLINED && offer_text == YG__START_TEXT_MISSING);
  CHECK(strcmp(last_win.title, "Play Orb Duel online") == 0 && strcmp(last_win.body, "Online play needs the YouGame app.") == 0);
  CHECK(strcmp(last_win.main_label, "Get YouGame") == 0);
  ++cases;
  reset();
  o.needs = 1;
  CHECK(yg_start(&o) == YG_START_DECLINED);
  CHECK(strcmp(last_win.title, "Orb Duel needs YouGame") == 0 && strcmp(last_win.later_label, "Quit") == 0);
  o.needs = 0;
  ++cases;
  reset();
  raised = 1;
  yg_start(&o);
  CHECK(strcmp(last_win.main_label, "Get YouGame") == 0);
  raised = 0;
  ++cases;
  yg__start_test_windows = 0;
  yg__start_test_macos = 1;
  reset();
  yg_start(&o);
  CHECK(strcmp(last_win.main_label, "Get YouGame") == 0 && strcmp(last_win.body, "Online play needs the YouGame app.") == 0);
  yg__start_test_windows = 1;
  yg__start_test_macos = 0;
  ++cases;
  reset();
  o.staging = want_staging = 0;
  yg_start(&o);
  CHECK(strcmp(last_win.title, "Play Orb Duel online") == 0 && strcmp(last_win.body, "Online play needs the YouGame app.") == 0);
  CHECK(strcmp(last_win.main_label, "Get YouGame") == 0);
  /* Nothing shown (the window could not open, no dialog tool, the game closed meanwhile): declined
     as before, and never noted, so the next start still asks. */
  ++cases;
  o.name = NULL;
  press_main = 0;
  picks_get = YG__START_ANSWER_NONE;
  reset();
  CHECK(yg_start(&o) == YG_START_DECLINED && offer_calls == 1 && offline_reads == 1 && !offline_notes);
  CHECK(!download_calls && !launch_calls);
  picks_get = download = 0;
}

/* The seam starts no OS thread. It leaves the same worker state alive after the window returns,
   then drives its progress and completion while the caller's options and window are gone. */
static void background_tests(void) {
  yg_start_options o;
  int percent, i;
  memset(&o, 0, sizeof o);
  yg__start_test_get_launch = fake_get_launch;
  o.game = "start-test";
  o.tray_from = "99.0.0"; /* the post-install tray start accepts any checked version */
  yg__start_test_windows = 1;
  yg__start_test_macos = 0;
  running = after = installed = quiet_env = raised = finds = marker = marker_later = 0;
  up_after_launch = 0;
  press_main = picks_get = background_get = worker_launches = download = 1;
  version_reads = signed_ok = launches = 1;
  have_version[0] = have_version[1] = have_version[2] = 0;
  CHECK(YG_START_GETTING == 8 && YG_START_UPDATING == 7);
  CHECK(YG_START_GET_NONE == 0 && YG_START_GET_DOWNLOADING == 1 && YG_START_GET_INSTALLING == 2 &&
        YG_START_GET_READY == 3 && YG_START_GET_FAILED == 4);
  for (want_staging = 0; want_staging < 2; ++want_staging) {
    char slug[] = "start-test";
    char update_to[40] = "old";
    memset(&yg__start_g, 0, sizeof yg__start_g);
    worker_starts = 0;
    program_now = &genuine[want_staging];
    o.staging = want_staging;
    o.game = slug;
    o.ask = YG_START_ASK_AT_START;
    o.quiet = o.no_open = 0;
    o.update_to = update_to;
    o.update_to_cap = sizeof update_to;
    o.update_to_magic = YG_START_UPDATE_TO_MAGIC;
    ++cases;
    reset();
    percent = -1;
    CHECK(yg_start_get_progress(&percent) == YG_START_GET_NONE && percent == -1);
    CHECK(yg_start_get_progress(NULL) == YG_START_GET_NONE);
    CHECK(yg_start(&o) == YG_START_GETTING);
    CHECK(offer_calls == 1 && worker_starts == 1 && !download_calls && !launch_calls && !offline_notes && !sleeps);
    CHECK(strcmp(last_win.main_label, "Get YouGame") == 0);
    CHECK(yg__start_g.running && yg__start_g.staging == want_staging && strcmp(yg__start_g.game, slug) == 0);
    CHECK(yg_start_get_progress(&percent) == YG_START_GET_DOWNLOADING && percent == 0);
    slug[0] = 'x'; /* the worker owns the original slug */
    o.staging = !want_staging; /* the worker owns its flavour too */
    for (i = 0; i < 4; ++i) {
      ++cases;
      reset();
      o.ask = i == 0 ? YG_START_ASK_AT_START : i == 1 ? YG_START_ASK_LATER : YG_START_ASK_ON_USE;
      o.quiet = i == 3;
      running = after = 1; /* even a newly running app does not race the active worker */
      strcpy(update_to, "old");
      CHECK(yg_start(&o) == YG_START_GETTING && update_to[0] == 0);
      CHECK(!offer_calls && worker_starts == 1 && !download_calls && !launch_calls && !running_calls &&
            !installed_calls && !marker_calls && !offline_notes);
    }
    running = after = 0;
    ++cases;
    reset();
    for (i = 0; i <= 100; ++i) {
      YG__START_GET_SET(&yg__start_g.pct, i);
      CHECK(yg_start_get_progress(&percent) == YG_START_GET_DOWNLOADING && percent == i);
      CHECK(yg_start_get_progress(NULL) == YG_START_GET_DOWNLOADING);
    }
    yg__start_get_note(YG__START_GET_INSTALLING);
    percent = -1;
    CHECK(yg_start_get_progress(&percent) == YG_START_GET_INSTALLING && percent == -1);
    CHECK(yg_start_get_progress(NULL) == YG_START_GET_INSTALLING);
    CHECK(!running_calls && !installed_calls && !offer_calls && !sleeps);
    ++cases; /* successful install: checked tray start, no version threshold or second window */
    finds = 1;
    yg__start_get_finish(1);
    CHECK(yg_start_get_progress(&percent) == YG_START_GET_READY && percent == -1 && !yg__start_g.running);
    CHECK(find_calls == 1 && named_calls == 1 && version_calls == 1 && signed_calls == 1 && launch_calls == 1);
    CHECK(!offer_calls && !download_calls && !sleeps && open_finds == 0);
    finds = 0;

    ++cases; /* download or install failure opens the original game's page on the original site */
    reset();
    yg__start_g.running = 1;
    yg__start_get_finish(0);
    CHECK(yg_start_get_progress(&percent) == YG_START_GET_FAILED && percent == -1 && !yg__start_g.running);
    CHECK(download_calls == 1 && !running_calls && !find_calls && !offer_calls && !launch_calls);

    ++cases; /* installed elsewhere and already running: no tray launch */
    reset();
    running = after = 1;
    yg__start_g.running = 1;
    yg__start_get_finish(1);
    CHECK(yg_start_get_progress(NULL) == YG_START_GET_READY && !yg__start_g.running);
    CHECK(!find_calls && !launch_calls && !download_calls && !offer_calls);
    running = after = 0;

    /* Rejected identity, unreadable version, rejected signature, and failed start all use the page. */
    for (i = 0; i < 4; ++i) {
      ++cases;
      reset();
      finds = 1;
      program_now = i == 0 ? &uninstaller[want_staging] : &genuine[want_staging];
      version_reads = i != 1;
      signed_ok = i != 2;
      launches = i != 3;
      yg__start_g.running = 1;
      yg__start_get_finish(1);
      CHECK(yg_start_get_progress(NULL) == YG_START_GET_FAILED && !yg__start_g.running);
      CHECK(download_calls == 1 && !offer_calls && open_finds == 0);
      CHECK(launch_calls == (i == 3));
    }
    finds = 0;
    program_now = &genuine[want_staging];
    version_reads = signed_ok = launches = 1;
    ++cases; /* no usable app after install */
    reset();
    yg__start_g.running = 1;
    yg__start_get_finish(1);
    CHECK(yg_start_get_progress(NULL) == YG_START_GET_FAILED && download_calls == 1 && !yg__start_g.running);

    /* macOS and Linux always return NONE, even with leftover Windows seam state. */
    for (i = 0; i < 2; ++i) {
      ++cases;
      yg__start_test_windows = 0;
      yg__start_test_macos = i;
      percent = -1;
      CHECK(yg_start_get_progress(&percent) == YG_START_GET_NONE && percent == -1);
      CHECK(yg_start_get_progress(NULL) == YG_START_GET_NONE);
    }
    yg__start_test_windows = 1;
    yg__start_test_macos = 0;
    ++cases; /* thread creation failure uses the existing synchronous download-page fallback */
    memset(&yg__start_g, 0, sizeof yg__start_g);
    reset();
    worker_launches = 0;
    slug[0] = 's';
    o.staging = want_staging;
    o.ask = YG_START_ASK_AT_START;
    o.quiet = 0;
    CHECK(yg_start(&o) == YG_START_OFFERED && download_calls == 1 && !yg__start_g.running);
    CHECK(yg_start_get_progress(NULL) == YG_START_GET_NONE && worker_starts == 2);
    worker_launches = 1;
  }
  memset(&yg__start_g, 0, sizeof yg__start_g);
  background_get = 0;
}

/* The box and notices (yg_box_*, yg_notice_show): words, layout at 1x/1.5x/2x and at every window
   size, focus order, keys and controller, the answers, and the notice's timing. The seam draws
   nothing; what it checks is what the Windows windows draw from. */
static int box_px(float v, float s) { return (int)(v * s + .5f); }

/* What a fake text measure gives at scale s: a fixed line height per type, words 7 px a letter. */
static void box_measure(float s, const yg__box_words *w, yg__box_measure *m) {
  memset(m, 0, sizeof *m);
  m->heading_h = box_px(22.f, s);
  m->body_h = box_px(strlen(w->body) > 60 ? 40.f : 20.f, s);
  m->code_h = w->code[0] ? box_px(38.f, s) : 0;
  m->main_w = box_px(7.f * (float)strlen(w->main_label), s);
  m->back_w = box_px(76.f, s);
  m->key_w = box_px(55.f, s);
}

static int box_inside(const yg__box_rect *in, const yg__box_rect *out) {
  return in->l >= out->l && in->t >= out->t && in->r <= out->r && in->b <= out->b && in->r > in->l && in->b > in->t;
}

static void box_layout_tests(void) {
  static const float scales[3] = {1.f, 1.5f, 2.f};
  static const int clients[5] = {1280, 1904, 3840, 640, 300};
  static const int screens[3] = {YG_BOX_PLAY_ONLINE, YG_BOX_UPDATE, YG_BOX_SIGN_IN};
  size_t si, ci, ki;
  for (si = 0; si < 3; ++si)
    for (ki = 0; ki < 3; ++ki) {
      float s = scales[si];
      yg__box_words w;
      yg__box_measure m;
      yg__box_layout wide, L;
      CHECK(yg__box_compose(screens[ki], "Melee Unlocked", "AB-12", "https://yougame.co/link", &w));
      box_measure(s, &w, &m);
      yg__box_lay(s, 1280, &m, &wide);
      for (ci = 0; ci < 5; ++ci) {
        int cw = (int)(clients[ci] * s), item;
        yg__box_rect panel, ring;
        ++cases;
        yg__box_lay(s, cw, &m, &L);
        panel = yg__box_r(0, 0, L.w, L.h);
        CHECK(L.x == box_px(16.f, s) && L.y == box_px(16.f, s));
        CHECK(L.header == box_px(58.f, s) && L.radius == box_px(18.f, s));
        if (cw >= box_px(472.f, s)) CHECK(L.w == box_px(440.f, s));
        else CHECK(L.w == (cw - box_px(32.f, s) > box_px(200.f, s) ? cw - box_px(32.f, s) : box_px(200.f, s)));
        CHECK(L.column == L.w - 2 * box_px(16.f, s) && L.column == yg__box_column(s, cw));
        /* The header: the 28 px logo 16 px in, "YouGame" 8 px after it, the Back to game pill
           (190 x 44 at least) 10 px from the right edge, all centred in its 58 px. */
        CHECK(L.logo.l == box_px(16.f, s) && L.logo.r - L.logo.l == box_px(28.f, s));
        CHECK(L.logo.b - L.logo.t == box_px(28.f, s) && L.logo.t + L.logo.b - L.header <= 1);
        CHECK(L.brand.l == L.logo.r + box_px(8.f, s));
        CHECK(L.back.b - L.back.t == box_px(44.f, s) && L.back.r - L.back.l >= box_px(190.f, s));
        CHECK(L.back.r == L.w - box_px(10.f, s) && abs(L.back.t + L.back.b - L.header) <= 1);
        CHECK(box_inside(&L.back_icon, &L.back) && box_inside(&L.back_words, &L.back) && box_inside(&L.back_key, &L.back));
        CHECK(L.back_icon.r <= L.back_words.l && L.back_words.r <= L.back_key.l);
        CHECK(L.back_icon.r - L.back_icon.l == box_px(16.f, s));
        if (cw >= box_px(472.f, s)) CHECK(L.brand.r == L.back.l - box_px(8.f, s) && L.brand.r > L.brand.l);
        /* The words in order under the header, the 44 px main pill 18 px under them, 18 px below it:
           only as tall as its words. */
        CHECK(L.heading.t == L.header && L.heading.b - L.heading.t == m.heading_h);
        CHECK(L.body.t == L.heading.b + box_px(6.f, s) && L.body.b - L.body.t == m.body_h);
        if (ki == 2) CHECK(L.code.t == L.body.b + box_px(12.f, s) && L.main.t == L.code.b + box_px(18.f, s));
        else CHECK(L.code.b == 0 && L.main.t == L.body.b + box_px(18.f, s));
        CHECK(L.main.b - L.main.t == box_px(44.f, s) && L.main.l == box_px(16.f, s));
        CHECK(L.main.r - L.main.l == (m.main_w + 2 * box_px(18.f, s) < L.column ? m.main_w + 2 * box_px(18.f, s)
                                                                                 : L.column));
        CHECK(L.h == L.main.b + box_px(18.f, s));
        /* The focus ring: 2 px, 2 px clear, inside the panel around both items at every size, so it
           is drawn whatever the window (1904 x 993 included). */
        CHECK(L.ring == box_px(2.f, s) && L.gap == box_px(2.f, s));
        for (item = 0; item < YG__BOX_ITEMS; ++item) {
          const yg__box_rect *r = item ? &L.back : &L.main;
          ring = yg__box_ring(&L, item);
          CHECK(box_inside(&ring, &panel));
          CHECK(ring.l == r->l - L.ring - L.gap && ring.b == r->b + L.ring + L.gap);
        }
        /* A wider window never changes the box. */
        if (cw >= box_px(472.f, s)) CHECK(memcmp(&L, &wide, sizeof L) == 0);
        /* Hit test. */
        CHECK(yg__box_hit(&L, (L.main.l + L.main.r) / 2, (L.main.t + L.main.b) / 2) == YG__BOX_ITEM_MAIN);
        CHECK(yg__box_hit(&L, (L.back.l + L.back.r) / 2, (L.back.t + L.back.b) / 2) == YG__BOX_ITEM_BACK);
        CHECK(yg__box_hit(&L, 0, 0) == -1 && yg__box_hit(&L, L.main.r, L.main.t) == -1);
        CHECK(yg__box_hit(&L, (L.heading.l + L.heading.r) / 2, L.heading.t) == -1);
      }
    }
  /* At 1x the mock's own numbers. */
  {
    yg__box_words w;
    yg__box_measure m;
    yg__box_layout L;
    ++cases;
    CHECK(yg__box_compose(YG_BOX_PLAY_ONLINE, NULL, NULL, NULL, &w));
    box_measure(1.f, &w, &m);
    yg__box_lay(1.f, 1904, &m, &L);
    CHECK(L.x == 16 && L.y == 16 && L.w == 440 && L.header == 58 && L.radius == 18 && L.ring == 2);
    CHECK(L.back.r - L.back.l == 190 && L.back.b - L.back.t == 44 && L.back.r == 430 && L.back.t == 7);
    CHECK(L.main.b - L.main.t == 44 && L.logo.l == 16 && L.logo.t == 15 && L.brand.l == 52);
    yg__box_lay(2.f, 3808, &m, &L);
    CHECK(L.x == 32 && L.w == 880 && L.header == 116 && L.ring == 4 && L.back.r - L.back.l >= 380);
  }
}

static void box_type_tests(void) {
  float px, body_px, heading_px;
  int weight, body_w, heading_w, i;
  ++cases;
  yg__box_type(YG__BOX_T_BODY, &body_px, &body_w);
  yg__box_type(YG__BOX_T_HEADING, &heading_px, &heading_w);
  CHECK(body_px == 14.f && body_w == 400);
  /* The heading and "YouGame" ask for the font's real bold face (700), heavier than the body. */
  CHECK(heading_px == 16.f && heading_w == 700 && heading_w > body_w);
  yg__box_type(YG__BOX_T_BRAND, &px, &weight);
  CHECK(px == 20.f && weight == 700);
  yg__box_type(YG__BOX_T_NOTICE, &px, &weight);
  CHECK(px == 14.f && weight == 400);
  yg__box_type(YG__BOX_T_BUTTON, &px, &weight);
  CHECK(px == 14.f && weight == 600);
  for (i = -2; i < YG__BOX_TYPES + 2; ++i) {
    yg__box_type(i, &px, &weight);
    CHECK(px >= 13.f && px <= 28.f && weight >= 400 && weight <= 700);
    if (i < 0 || i >= YG__BOX_TYPES) CHECK(px == body_px && weight == body_w);
  }
}

static void box_word_tests(void) {
  static const char *const good_codes[5] = {"A", "AB-12", "abcd efgh", "0123456789ABCDEF", "x-y-z"};
  static const char *const bad_codes[8] = {"", " AB", "AB ", "0123456789ABCDEFG", "AB_12", "AB\n", "\xc3\xa9", "a\"b"};
  static const char *const good_links[6] = {
    "https://yougame.co", "https://yougame.co/", "https://yougame.co/link", "https://staging.yougame.co/link?x=1",
    "https://yougame.co?c=AB", "https://staging.yougame.co/a/b-c_d.e~f%20"};
  static const char *const bad_links[12] = {
    "http://yougame.co/link", "https://yougame.co.example.com/link", "https://example.com/yougame.co",
    "https://yougame.com/link", "https://evil.yougame.co/link", "https://yougame.co/a b", "https://yougame.co/<x>",
    "https://yougame.co/\"", "https://yougame.co/\xc3\xa9", "yougame.co/link", "", "https://yougame.co:443/x"};
  char long_link[160];
  yg__box_words w;
  size_t i;
  for (i = 0; i < 5; ++i) {
    ++cases;
    CHECK(yg__box_code_ok(good_codes[i]));
  }
  for (i = 0; i < 8; ++i) {
    ++cases;
    CHECK(!yg__box_code_ok(bad_codes[i]));
  }
  CHECK(!yg__box_code_ok(NULL) && !yg__box_link_ok(NULL));
  for (i = 0; i < 6; ++i) {
    ++cases;
    CHECK(yg__box_link_ok(good_links[i]));
  }
  for (i = 0; i < 12; ++i) {
    ++cases;
    CHECK(!yg__box_link_ok(bad_links[i]));
  }
  memset(long_link, 'a', sizeof long_link);
  memcpy(long_link, "https://yougame.co/", 19);
  long_link[120] = 0;
  CHECK(yg__box_link_ok(long_link));
  long_link[120] = 'a';
  long_link[121] = 0;
  CHECK(!yg__box_link_ok(long_link));
  /* The words: Play online and Update are the small window's own. */
  ++cases;
  CHECK(yg__box_compose(YG_BOX_PLAY_ONLINE, "Melee Unlocked", NULL, NULL, &w));
  CHECK(strcmp(w.heading, "Play Melee Unlocked online") == 0 && strcmp(w.main_label, "Get YouGame") == 0);
  CHECK(strcmp(w.body, "Online play needs the YouGame app.") == 0 && !w.code[0]);
  CHECK(yg__box_compose(YG_BOX_PLAY_ONLINE, NULL, NULL, NULL, &w));
  CHECK(strcmp(w.heading, "Play online with YouGame") == 0);
  CHECK(yg__box_compose(YG_BOX_PLAY_ONLINE, "bad\nname", NULL, NULL, &w));
  CHECK(strcmp(w.heading, "Play online with YouGame") == 0);
  CHECK(yg__box_compose(YG_BOX_UPDATE, "Melee Unlocked", NULL, NULL, &w));
  CHECK(strcmp(w.heading, "Update YouGame to play online") == 0 && strcmp(w.main_label, "Update YouGame") == 0);
  CHECK(strcmp(w.body, "Melee Unlocked needs a newer YouGame for online play.") == 0);
  CHECK(yg__box_compose(YG_BOX_SIGN_IN, "Melee Unlocked", "AB-12", "https://yougame.co/link/", &w));
  CHECK(strcmp(w.heading, "Sign in to YouGame") == 0 && strcmp(w.main_label, "Open in browser") == 0);
  CHECK(strcmp(w.body, "Go to yougame.co/link and enter this code.") == 0 && strcmp(w.code, "AB-12") == 0);
  CHECK(yg__box_compose(YG_BOX_SIGN_IN, NULL, "0123456789ABCDEF", long_link, &w) == 0);
  long_link[120] = 0;
  CHECK(yg__box_compose(YG_BOX_SIGN_IN, NULL, "0123456789ABCDEF", long_link, &w));
  CHECK(!yg__box_compose(YG_BOX_SIGN_IN, NULL, "AB-12", "https://example.com/link", &w));
  CHECK(!yg__box_compose(YG_BOX_SIGN_IN, NULL, "", "https://yougame.co/link", &w));
  CHECK(!yg__box_compose(3, NULL, NULL, NULL, &w) && !yg__box_compose(-1, NULL, NULL, NULL, &w));
}

static void box_input_tests(void) {
  yg__box_input in;
  static const int moves[4] = {YG__BOX_K_LEFT, YG__BOX_K_RIGHT, YG__BOX_K_UP, YG__BOX_K_DOWN};
  int i, repeat;
  ++cases;
  yg__box_input_reset(&in);
  CHECK(in.focus == YG__BOX_ITEM_MAIN); /* the main button is focused first */
  CHECK(yg__box_key(&in, YG__BOX_K_TAB, 0, 0) == YG__BOX_DO_MOVED && in.focus == YG__BOX_ITEM_BACK);
  CHECK(yg__box_key(&in, YG__BOX_K_TAB, 0, 1) == YG__BOX_DO_MOVED && in.focus == YG__BOX_ITEM_MAIN); /* wraps */
  for (i = 0; i < 4; ++i) {
    int was = in.focus;
    CHECK(yg__box_key(&in, moves[i], 0, 0) == YG__BOX_DO_MOVED && in.focus != was);
  }
  for (repeat = 0; repeat < 2; ++repeat) {
    int want_back = repeat ? YG__BOX_DO_NONE : YG__BOX_DO_BACK, want_press = repeat ? YG__BOX_DO_NONE : YG__BOX_DO_PRESS;
    ++cases;
    yg__box_input_reset(&in);
    CHECK(yg__box_key(&in, YG__BOX_K_ESC, 0, repeat) == want_back);    /* Esc: Back to game */
    CHECK(yg__box_key(&in, YG__BOX_K_ESC, 1, repeat) == want_back);
    CHECK(yg__box_key(&in, YG__BOX_K_TAB, 1, repeat) == want_back);    /* Shift+Tab, as the pill says */
    CHECK(yg__box_key(&in, YG__BOX_K_ENTER, 0, repeat) == want_press);
    CHECK(yg__box_key(&in, YG__BOX_K_SPACE, 0, repeat) == want_press);
    CHECK(in.focus == YG__BOX_ITEM_MAIN);
    CHECK(yg__box_key(&in, 0, 0, repeat) == YG__BOX_DO_NONE && yg__box_key(&in, 99, 1, repeat) == YG__BOX_DO_NONE);
  }
  /* The controller: nothing until every button was seen released (A that opened the box), and only
     while the game is in front. */
  ++cases;
  yg__box_input_reset(&in);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_A, 1) == YG__BOX_DO_NONE && !in.pad_armed);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_A, 1) == YG__BOX_DO_NONE && !in.pad_armed);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_A | YG__BOX_PAD_B, 1) == YG__BOX_DO_NONE);
  CHECK(yg__box_pad(&in, 0x0010u /* Start: not ours */, 1) == YG__BOX_DO_NONE && in.pad_armed);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_B, 1) == YG__BOX_DO_BACK);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_B, 1) == YG__BOX_DO_NONE); /* held */
  CHECK(yg__box_pad(&in, 0, 1) == YG__BOX_DO_NONE);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_A, 1) == YG__BOX_DO_PRESS && in.focus == YG__BOX_ITEM_MAIN);
  CHECK(yg__box_pad(&in, 0, 1) == YG__BOX_DO_NONE);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_DOWN, 1) == YG__BOX_DO_MOVED && in.focus == YG__BOX_ITEM_BACK);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_DOWN, 1) == YG__BOX_DO_NONE && in.focus == YG__BOX_ITEM_BACK);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_UP, 1) == YG__BOX_DO_MOVED && in.focus == YG__BOX_ITEM_MAIN);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_RIGHT, 1) == YG__BOX_DO_MOVED && in.focus == YG__BOX_ITEM_BACK);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_LEFT, 1) == YG__BOX_DO_MOVED && in.focus == YG__BOX_ITEM_MAIN);
  CHECK(yg__box_pad(&in, 0, 1) == YG__BOX_DO_NONE);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_B, 0) == YG__BOX_DO_NONE); /* another program in front */
  CHECK(yg__box_pad(&in, 0, 1) == YG__BOX_DO_NONE);
  CHECK(yg__box_pad(&in, YG__BOX_PAD_A | YG__BOX_PAD_B, 1) == YG__BOX_DO_BACK); /* B wins */
  /* The stick is the D-pad. */
  ++cases;
  CHECK(yg__box_stick(0, 0, 0) == 0 && yg__box_stick(0, 16000, -16000) == 0);
  CHECK(yg__box_stick(0, -20000, 0) == YG__BOX_PAD_LEFT && yg__box_stick(0, 20000, 0) == YG__BOX_PAD_RIGHT);
  CHECK(yg__box_stick(0, 0, 20000) == YG__BOX_PAD_UP && yg__box_stick(0, 0, -20000) == YG__BOX_PAD_DOWN);
  CHECK(yg__box_stick(YG__BOX_PAD_A, 0, 0) == YG__BOX_PAD_A);
}

static void box_reset(void) {
  memset(&yg__box_s, 0, sizeof yg__box_s);
  yg__box_answer_now = YG_BOX_NONE;
  yg__box_test_kicks = yg__box_test_fronts = yg__box_test_ui_failed = 0;
  memset(&yg__start_g, 0, sizeof yg__start_g);
  worker_starts = 0;
  expect_url = NULL;
  shell_hook = NULL;
  reset();
}

static yg_box_options box_opts(int screen, void *window) {
  yg_box_options o;
  memset(&o, 0, sizeof o);
  o.screen = screen;
  o.window = window;
  o.game = "start-test";
  o.staging = want_staging;
  o.name = "Melee Unlocked";
  o.code = "AB-12";
  o.link = want_staging ? "https://staging.yougame.co/link" : "https://yougame.co/link";
  return o;
}

static void box_answer_tests(void) {
  int game_window = 0, other_window = 0;
  yg_box_options o;
  yg__box_req r, r2;
  char big[300];
  yg__start_test_get_launch = fake_get_launch;
  yg__start_test_macos = 0;
  raised = installed = running = after = 0;
  up_after_launch = 0;
  /* macOS and Linux: not yet. */
  ++cases;
  box_reset();
  yg__start_test_windows = 0;
  yg__box_test_front = &game_window;
  o = box_opts(YG_BOX_PLAY_ONLINE, NULL);
  CHECK(yg_box_show(&o) == YG_BOX_UNAVAILABLE && yg_box_poll() == YG_BOX_UNAVAILABLE);
  CHECK(yg_notice_show(NULL, "Hello", NULL) == 0);
  yg_box_close();
  CHECK(!yg__box_test_kicks && !yg__box_test_fronts && !yg__box_s.want && !running_calls);
  yg__start_test_windows = 1;
  for (want_staging = 0; want_staging < 2; ++want_staging) {
    /* Bad options never show. */
    ++cases;
    box_reset();
    CHECK(yg_box_show(NULL) == YG_BOX_UNAVAILABLE);
    o = box_opts(3, NULL);
    CHECK(yg_box_show(&o) == YG_BOX_UNAVAILABLE);
    o = box_opts(-1, NULL);
    CHECK(yg_box_show(&o) == YG_BOX_UNAVAILABLE);
    o = box_opts(YG_BOX_PLAY_ONLINE, NULL);
    o.game = "Bad Slug";
    CHECK(yg_box_show(&o) == YG_BOX_UNAVAILABLE);
    o.game = NULL;
    CHECK(yg_box_show(&o) == YG_BOX_UNAVAILABLE);
    o = box_opts(YG_BOX_SIGN_IN, NULL);
    o.link = "https://example.com/link";
    CHECK(yg_box_show(&o) == YG_BOX_UNAVAILABLE);
    o = box_opts(YG_BOX_SIGN_IN, NULL);
    o.code = NULL;
    CHECK(yg_box_show(&o) == YG_BOX_UNAVAILABLE);
    yg__box_test_front = NULL; /* no window of this process to draw over */
    o = box_opts(YG_BOX_PLAY_ONLINE, NULL);
    CHECK(yg_box_show(&o) == YG_BOX_UNAVAILABLE);
    CHECK(yg_box_poll() == YG_BOX_NONE && !yg__box_s.want && !yg__box_test_kicks && !running_calls);
    CHECK(yg_notice_show(NULL, "Hello", NULL) == 0);
    yg__box_test_front = &game_window;

    /* Shown, then Back to game (Esc, B, the pill, Alt+F4). */
    ++cases;
    box_reset();
    CHECK(yg_box_poll() == YG_BOX_NONE);
    o = box_opts(YG_BOX_PLAY_ONLINE, NULL);
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    CHECK(yg__box_test_kicks == 1 && yg__box_test_fronts == 1 && yg__box_s.want && yg__box_s.seq == 1);
    CHECK(yg__box_s.window == &game_window && yg__box_s.staging == want_staging);
    CHECK(strcmp(yg__box_s.game, "start-test") == 0 && strcmp(yg__box_s.name, "Melee Unlocked") == 0);
    CHECK(!yg__box_s.code[0] && !yg__box_s.link[0]);
    CHECK(yg_box_poll() == YG_BOX_SHOWN && yg_box_poll() == YG_BOX_SHOWN);
    yg__box_take(&r);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_BACK) == YG_BOX_BACK);
    CHECK(!running_calls && !download_calls && !worker_starts);
    CHECK(yg_box_poll() == YG_BOX_BACK && yg_box_poll() == YG_BOX_NONE); /* once */
    yg_box_close(); /* nothing up: nothing to do */
    CHECK(yg__box_test_kicks == 1 && yg__box_s.seq == 1);

    /* Get YouGame: the app came up meanwhile; not installed (yg_start's Get worker); installed or
       run as administrator (the download page); the page would not open. */
    ++cases;
    box_reset();
    running = 1;
    o = box_opts(YG_BOX_PLAY_ONLINE, &other_window);
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN && yg__box_s.window == &other_window);
    yg__box_take(&r);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_RUNNING && yg_box_poll() == YG_BOX_RUNNING);
    CHECK(!worker_starts && !download_calls);
    running = 0;
    ++cases;
    box_reset();
    worker_launches = 1;
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&r);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_GETTING && yg_box_poll() == YG_BOX_GETTING);
    CHECK(worker_starts == 1 && !download_calls && yg__start_g.staging == want_staging);
    CHECK(strcmp(yg__start_g.game, "start-test") == 0);
    CHECK(yg_start_get_progress(NULL) == YG_START_GET_DOWNLOADING);
    ++cases;
    box_reset();
    worker_launches = 0; /* the worker would not start: the download page */
    download = 1;
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&r);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_OFFERED && worker_starts == 1 && download_calls == 1);
    CHECK(yg_box_poll() == YG_BOX_OFFERED);
    for (installed = 0; installed < 2; ++installed) {
      raised = !installed;
      ++cases;
      box_reset();
      worker_launches = 1;
      CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
      yg__box_take(&r);
      CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_OFFERED && !worker_starts && download_calls == 1);
      CHECK(yg_box_poll() == YG_BOX_OFFERED);
    }
    raised = installed = 0;
    ++cases;
    box_reset();
    installed = 1;
    download = 0;
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&r);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_UNAVAILABLE && yg_box_poll() == YG_BOX_UNAVAILABLE);
    installed = 0;
    download = 1;
    /* Installed, not running, on a system with a tray start: Play online starts the checked app in the
       tray (no install, no page); an app too old for a tray start still gets the download page. */
    {
      int was_windows = yg__start_test_windows, was_macos = yg__start_test_macos;
      unsigned was_version[3];
      const program *was_program = program_now;
      memcpy(was_version, have_version, sizeof was_version);
      yg__start_test_windows = 1;
      yg__start_test_macos = 0;
      program_now = &genuine[want_staging];
      ++cases;
      box_reset();
      installed = finds = version_reads = signed_ok = launches = 1;
      have_version[0] = 0; have_version[1] = 13; have_version[2] = 1407;
      CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
      yg__box_take(&r);
      CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_RUNNING && yg_box_poll() == YG_BOX_RUNNING);
      CHECK(launch_calls == 1 && !worker_starts && !download_calls);
      ++cases;
      box_reset();
      installed = finds = version_reads = signed_ok = launches = 1;
      have_version[2] = 1406;
      CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
      yg__box_take(&r);
      CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_OFFERED && !launch_calls && download_calls == 1);
      installed = finds = version_reads = signed_ok = launches = 0;
      memcpy(have_version, was_version, sizeof was_version);
      program_now = was_program;
      yg__start_test_windows = was_windows;
      yg__start_test_macos = was_macos;
    }

    /* Update: the download page. */
    ++cases;
    box_reset();
    o = box_opts(YG_BOX_UPDATE, NULL);
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&r);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_OFFERED && download_calls == 1 && !running_calls);
    CHECK(yg_box_poll() == YG_BOX_OFFERED);

    /* Sign in: opens the link and stays up (the code is still needed) until Back or close. */
    ++cases;
    box_reset();
    o = box_opts(YG_BOX_SIGN_IN, NULL);
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    CHECK(strcmp(yg__box_s.code, "AB-12") == 0 && strcmp(yg__box_s.link, o.link) == 0 && !yg__box_s.game[0]);
    yg__box_take(&r);
    expect_url = o.link;
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_SHOWN && download_calls == 1);
    CHECK(yg_box_poll() == YG_BOX_SHOWN && yg__box_s.want);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_SHOWN && download_calls == 2);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_BACK) == YG_BOX_BACK && yg_box_poll() == YG_BOX_BACK);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_NONE && download_calls == 2); /* answered: gone */
    expect_url = NULL;

    /* A newer show replaces the box: an answer to the old one is dropped. */
    ++cases;
    box_reset();
    o = box_opts(YG_BOX_PLAY_ONLINE, NULL);
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&r);
    o = box_opts(YG_BOX_UPDATE, NULL);
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN && yg__box_test_kicks == 2);
    yg__box_take(&r2);
    CHECK(r2.seq == r.seq + 1 && r2.screen == YG_BOX_UPDATE);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_BACK) == YG_BOX_NONE && yg_box_poll() == YG_BOX_SHOWN);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_NONE && !download_calls && !running_calls);
    CHECK(yg__box_pressed(&r2, YG__BOX_ITEM_BACK) == YG_BOX_BACK && yg_box_poll() == YG_BOX_BACK);

    /* The game closes it: no answer, and a late press is dropped. */
    ++cases;
    box_reset();
    o = box_opts(YG_BOX_PLAY_ONLINE, NULL);
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&r);
    yg_box_close();
    CHECK(yg__box_test_kicks == 2 && !yg__box_s.want && yg__box_s.seq == r.seq + 1);
    CHECK(yg_box_poll() == YG_BOX_NONE);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_MAIN) == YG_BOX_NONE && yg_box_poll() == YG_BOX_NONE);
    CHECK(!worker_starts && !download_calls && !running_calls);
    /* An answer not yet polled is dropped by close too. */
    ++cases;
    box_reset();
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&r);
    CHECK(yg__box_pressed(&r, YG__BOX_ITEM_BACK) == YG_BOX_BACK);
    yg_box_close();
    CHECK(yg_box_poll() == YG_BOX_NONE && yg__box_test_kicks == 1);
    /* The game's window went (the window thread answers NONE), or the thread could not start. */
    ++cases;
    box_reset();
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&r);
    yg__box_finish(r.seq, YG_BOX_NONE);
    CHECK(yg_box_poll() == YG_BOX_NONE && !yg__box_s.want);
    ++cases;
    box_reset();
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_test_ui_failed = 1;
    CHECK(yg_box_poll() == YG_BOX_UNAVAILABLE && yg_box_poll() == YG_BOX_NONE);
    yg__box_test_ui_failed = 0;

    /* Notices: the game's words, copied (UTF-8 kept whole), a new one replacing the last. */
    ++cases;
    box_reset();
    CHECK(yg_notice_show(NULL, NULL, "x") == 0 && yg_notice_show(NULL, "", "x") == 0 && !yg__box_s.notice_seq);
    CHECK(yg_notice_show(NULL, "Ana invited you", NULL) == 1 && yg__box_s.notice_seq == 1);
    CHECK(yg__box_s.notice_window == &game_window && strcmp(yg__box_s.notice[0], "Ana invited you") == 0);
    CHECK(!yg__box_s.notice[1][0] && yg__box_test_kicks == 1 && !yg__box_test_fronts); /* never takes focus */
    CHECK(yg_notice_show(&other_window, "Ana: gg", "Bo invited you") == 1 && yg__box_s.notice_seq == 2);
    CHECK(yg__box_s.notice_window == &other_window && strcmp(yg__box_s.notice[1], "Bo invited you") == 0);
    memset(big, 'a', sizeof big);
    big[199] = (char)0xc3; /* an e-acute across the 200-byte cut */
    big[200] = (char)0xa9;
    big[201] = 0;
    CHECK(yg_notice_show(NULL, big, big) == 1);
    CHECK(strlen(yg__box_s.notice[0]) == 199 && strlen(yg__box_s.notice[1]) == 199);
    big[201] = 'a';
    big[299] = 0;
    big[198] = (char)0xe2; /* a euro sign ending at the 200th byte (of big + 1) is kept whole */
    big[199] = (char)0x82;
    big[200] = (char)0xac;
    CHECK(yg_notice_show(NULL, big + 1, NULL) == 1 && strlen(yg__box_s.notice[0]) == 200);
    CHECK(yg_box_poll() == YG_BOX_NONE); /* notices are not the box */
  }
  want_staging = 0;
}

static void box_notice_tests(void) {
  static const float scales[3] = {1.f, 1.5f, 2.f};
  unsigned long ms;
  int last = 255, si;
  /* About 6 s: solid until the last 0.4 s, then down to nothing. */
  ++cases;
  CHECK(yg__box_notice_alpha(0) == 255 && yg__box_notice_alpha(5600) == 255);
  CHECK(yg__box_notice_alpha(5601) < 255 && yg__box_notice_alpha(5800) == 128);
  CHECK(yg__box_notice_alpha(5999) > 0 && yg__box_notice_alpha(6000) == 0 && yg__box_notice_alpha(60000) == 0);
  for (ms = 0; ms <= 6100; ++ms) {
    int a = yg__box_notice_alpha(ms);
    CHECK(a <= last && a >= 0);
    last = a;
  }
  for (si = 0; si < 3; ++si) {
    float s = scales[si];
    yg__box_notice_layout N;
    ++cases;
    yg__box_notice_lay(s, (int)(1280 * s), box_px(100.f, s), 0, 0, &N);
    CHECK(N.x == box_px(16.f, s) && N.y == box_px(16.f, s) && N.pill_h == box_px(40.f, s));
    CHECK(N.radius == box_px(20.f, s) && N.h == N.pill_h && N.w2 == 0);
    CHECK(N.w1 == box_px(100.f, s) + 2 * box_px(16.f, s) && N.w == N.w1);
    /* At most 480 px wide; the second line 8 px under the first, each its own width. */
    yg__box_notice_lay(s, (int)(1904 * s), box_px(900.f, s), box_px(50.f, s), 0, &N);
    CHECK(N.w1 == box_px(480.f, s) && N.w2 == box_px(50.f, s) + 2 * N.pad && N.w == N.w1);
    CHECK(N.h == 2 * N.pill_h + box_px(8.f, s) && N.gap == box_px(8.f, s));
    /* A narrow window: never past its client area less 16 px a side. */
    yg__box_notice_lay(s, (int)(300 * s), box_px(900.f, s), 0, 0, &N);
    CHECK(N.w1 == (int)(300 * s) - box_px(32.f, s));
    /* Under the box while one shows. */
    yg__box_notice_lay(s, (int)(1280 * s), 10, 0, 333, &N);
    CHECK(N.y == 333 && N.x == box_px(16.f, s));
  }
}

static void box_get_line_tests(void) {
  char line[80];
  ++cases;
  CHECK(yg__box_get_line(YG_START_GET_DOWNLOADING, 42, line, sizeof line) && strcmp(line, "Downloading YouGame, 42%") == 0);
  CHECK(yg__box_get_line(YG_START_GET_DOWNLOADING, 140, line, sizeof line) && strcmp(line, "Downloading YouGame, 100%") == 0);
  CHECK(yg__box_get_line(YG_START_GET_DOWNLOADING, -3, line, sizeof line) && strcmp(line, "Downloading YouGame, 0%") == 0);
  CHECK(yg__box_get_line(YG_START_GET_INSTALLING, 0, line, sizeof line) && strcmp(line, "Installing YouGame") == 0);
  CHECK(yg__box_get_line(YG_START_GET_READY, 0, line, sizeof line) && strcmp(line, "YouGame is ready to play online") == 0);
  CHECK(yg__box_get_line(YG_START_GET_FAILED, 0, line, sizeof line) && strstr(line, "download page") != NULL);
  CHECK(!yg__box_get_line(YG_START_GET_NONE, 0, line, sizeof line) && !yg__box_get_line(9, 0, line, sizeof line));
  CHECK(!yg__box_get_line(YG_START_GET_INSTALLING, 0, line, 5));
}

/* What the box's window thread does about a changed request, and the keyboard. */
static void box_sync_tests(void) {
  yg__box_req shown, asked;
  yg__box_fg f;
  int game_window = 0, other_window = 0;
  ++cases;
  memset(&shown, 0, sizeof shown);
  shown.seq = 4;
  shown.want = 1;
  shown.screen = YG_BOX_SIGN_IN;
  shown.window = &game_window;
  asked = shown;
  CHECK(yg__box_sync_plan(0, &shown, &asked) == YG__BOX_SYNC_OPEN);
  CHECK(yg__box_sync_plan(1, &shown, &asked) == YG__BOX_SYNC_KEEP);
  asked.seq = 5; /* a new sign-in code over the same window: updated in place, never reopened */
  CHECK(yg__box_sync_plan(1, &shown, &asked) == YG__BOX_SYNC_UPDATE);
  asked.screen = YG_BOX_PLAY_ONLINE;
  CHECK(yg__box_sync_plan(1, &shown, &asked) == YG__BOX_SYNC_OPEN);
  asked.screen = YG_BOX_SIGN_IN;
  asked.window = &other_window;
  CHECK(yg__box_sync_plan(1, &shown, &asked) == YG__BOX_SYNC_OPEN);
  asked.window = &game_window;
  asked.no_game = 1; /* the Back pill's words change: laid out and drawn again in place */
  CHECK(yg__box_sync_plan(1, &shown, &asked) == YG__BOX_SYNC_UPDATE);
  CHECK(strcmp(yg__box_back_words(asked.no_game), "Back") == 0);
  CHECK(strcmp(yg__box_back_words(shown.no_game), "Back to game") == 0);
  asked.staging = 1;
  CHECK(yg__box_sync_plan(1, &shown, &asked) == YG__BOX_SYNC_OPEN);
  asked.want = 0;
  CHECK(yg__box_sync_plan(1, &shown, &asked) == YG__BOX_SYNC_HIDE);
  CHECK(yg__box_sync_plan(0, &shown, &asked) == YG__BOX_SYNC_KEEP);

  /* The keyboard: taken only from this process's window, never from another program. */
  ++cases;
  memset(&f, 0, sizeof f);
  CHECK(yg__box_fg_step(&f, 1000, 0, 0) == YG__BOX_FG_KEEP && !f.took); /* a browser in front */
  CHECK(yg__box_fg_step(&f, 2000, 1, 0) == YG__BOX_FG_TAKE && f.took_ms == 2000); /* clicked the game */
  CHECK(yg__box_fg_step(&f, 2050, 0, 0) == YG__BOX_FG_KEEP);
  CHECK(yg__box_fg_step(&f, 9000, 0, 1) == YG__BOX_FG_KEEP && !f.drops); /* minimised long after: the player */
  CHECK(yg__box_fg_step(&f, 9050, 0, 1) == YG__BOX_FG_KEEP);
  /* Exclusive full screen: minimised right after the box took the keys, twice; restored between. */
  ++cases;
  memset(&f, 0, sizeof f);
  CHECK(yg__box_fg_step(&f, 100, 1, 0) == YG__BOX_FG_TAKE);
  CHECK(yg__box_fg_step(&f, 400, 0, 1) == YG__BOX_FG_KEEP && f.drops == 1);
  CHECK(yg__box_fg_step(&f, 450, 0, 1) == YG__BOX_FG_KEEP && f.drops == 1); /* still minimised: once */
  CHECK(yg__box_fg_step(&f, 20000, 1, 0) == YG__BOX_FG_TAKE); /* brought back: the box takes it again */
  CHECK(yg__box_fg_step(&f, 20000 + YG__BOX_FG_DROP_MS - 1, 0, 1) == YG__BOX_FG_GIVE_UP && f.drops == 2);
  ++cases;
  memset(&f, 0, sizeof f);
  CHECK(yg__box_fg_step(&f, 100, 1, 0) == YG__BOX_FG_TAKE);
  CHECK(yg__box_fg_step(&f, 100 + YG__BOX_FG_DROP_MS, 0, 1) == YG__BOX_FG_KEEP && !f.drops);
  /* The tick counter wraps. */
  ++cases;
  memset(&f, 0, sizeof f);
  CHECK(yg__box_fg_step(&f, 0xFFFFFF00UL, 1, 0) == YG__BOX_FG_TAKE);
  CHECK(yg__box_fg_step(&f, 0x100UL, 0, 1) == YG__BOX_FG_KEEP && f.drops == 1);
}

/* Re-entry: the main button's work (a page opening) can run while the game shows another box, the
   player presses again, or presses Back. */
static yg__box_req reentry_req;
static int reentry_answer;
static void reentry_show_update(void) {
  yg_box_options o = box_opts(YG_BOX_UPDATE, NULL);
  CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
}
static void reentry_press_again(void) { reentry_answer = yg__box_pressed(&reentry_req, YG__BOX_ITEM_MAIN); }
static void reentry_back(void) { reentry_answer = yg__box_pressed(&reentry_req, YG__BOX_ITEM_BACK); }
static void reentry_close(void) { yg_box_close(); }
static void box_reentry_tests(void) {
  yg_box_options o;
  yg__box_req r2;
  int game_window = 0;
  yg__start_test_get_launch = fake_get_launch;
  yg__start_test_windows = 1;
  yg__start_test_macos = 0;
  yg__box_test_front = &game_window;
  raised = installed = running = 0;
  for (want_staging = 0; want_staging < 2; ++want_staging) {
    /* A new box shown while the old one's page opens: the old answer is dropped, the new box stays. */
    ++cases;
    box_reset();
    download = 1;
    o = box_opts(YG_BOX_UPDATE, NULL);
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&reentry_req);
    shell_hook = reentry_show_update;
    CHECK(yg__box_pressed(&reentry_req, YG__BOX_ITEM_MAIN) == YG_BOX_NONE && download_calls == 1);
    CHECK(yg_box_poll() == YG_BOX_SHOWN && yg__box_s.want && yg__box_s.seq == reentry_req.seq + 1);
    CHECK(!yg__box_s.pressing);
    yg__box_take(&r2);
    CHECK(yg__box_pressed(&r2, YG__BOX_ITEM_BACK) == YG_BOX_BACK && yg_box_poll() == YG_BOX_BACK);
    /* Pressed again while the first press's page opens: one page, one answer. */
    ++cases;
    box_reset();
    download = 1;
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&reentry_req);
    reentry_answer = -9;
    shell_hook = reentry_press_again;
    CHECK(yg__box_pressed(&reentry_req, YG__BOX_ITEM_MAIN) == YG_BOX_OFFERED && reentry_answer == YG_BOX_NONE);
    CHECK(download_calls == 1 && yg_box_poll() == YG_BOX_OFFERED && yg_box_poll() == YG_BOX_NONE);
    CHECK(yg__box_pressed(&reentry_req, YG__BOX_ITEM_MAIN) == YG_BOX_NONE && download_calls == 1);
    /* The same for sign in, which stays up: one tab per press, and the next press opens it again. */
    ++cases;
    box_reset();
    o = box_opts(YG_BOX_SIGN_IN, NULL);
    expect_url = o.link;
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&reentry_req);
    reentry_answer = -9;
    shell_hook = reentry_press_again;
    CHECK(yg__box_pressed(&reentry_req, YG__BOX_ITEM_MAIN) == YG_BOX_SHOWN && reentry_answer == YG_BOX_NONE);
    CHECK(download_calls == 1 && yg_box_poll() == YG_BOX_SHOWN);
    CHECK(yg__box_pressed(&reentry_req, YG__BOX_ITEM_MAIN) == YG_BOX_SHOWN && download_calls == 2);
    /* Back while the page opens: Back is the answer; the page's answer is dropped. */
    ++cases;
    box_reset();
    o = box_opts(YG_BOX_UPDATE, NULL);
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&reentry_req);
    shell_hook = reentry_back;
    CHECK(yg__box_pressed(&reentry_req, YG__BOX_ITEM_MAIN) == YG_BOX_NONE && reentry_answer == YG_BOX_BACK);
    CHECK(download_calls == 1 && yg_box_poll() == YG_BOX_BACK && yg_box_poll() == YG_BOX_NONE);
    /* Sign in closed by the game while its link opens: nothing for the box to do. */
    ++cases;
    box_reset();
    o = box_opts(YG_BOX_SIGN_IN, NULL);
    expect_url = o.link;
    CHECK(yg_box_show(&o) == YG_BOX_SHOWN);
    yg__box_take(&reentry_req);
    shell_hook = reentry_close;
    CHECK(yg__box_pressed(&reentry_req, YG__BOX_ITEM_MAIN) == YG_BOX_NONE && download_calls == 1);
    CHECK(yg_box_poll() == YG_BOX_NONE);
  }
  want_staging = 0;
  expect_url = NULL;
}

/* Two callers start the background install at once: one worker. */
static void box_get_claim_tests(void) {
  ++cases;
  box_reset();
  yg__start_test_get_launch = fake_get_launch;
  worker_launches = 1;
  raised = installed = running = 0;
  CHECK(yg__start_get_begin(0, "start-test") == 1 && worker_starts == 1);
  CHECK(yg__start_get_begin(0, "start-test") == 1 && worker_starts == 1);
  CHECK(yg__start_test_cas(&yg__start_g.running, 1, 0) == 1); /* claimed: a second claim fails */
  yg__start_g.running = 0;
  worker_launches = 0;
  CHECK(yg__start_get_begin(0, "start-test") == 0 && worker_starts == 2 && !yg__start_g.running);
}

static void box_tests(void) {
  CHECK(YG_BOX_PLAY_ONLINE == 0 && YG_BOX_UPDATE == 1 && YG_BOX_SIGN_IN == 2);
  CHECK(YG_BOX_UNAVAILABLE == -1 && YG_BOX_NONE == 0 && YG_BOX_SHOWN == 1 && YG_BOX_BACK == 2 &&
        YG_BOX_GETTING == 3 && YG_BOX_OFFERED == 4 && YG_BOX_RUNNING == 5);
  box_type_tests();
  box_word_tests();
  box_layout_tests();
  box_input_tests();
  box_answer_tests();
  box_sync_tests();
  box_reentry_tests();
  box_get_claim_tests();
  box_notice_tests();
  box_get_line_tests();
}

int main(void) {
  unsigned mask, tray, ask_i;
  yg_start_options o;
  unit_tests();
  path_tests();
  marker_tests();
  /* Every combination of: running, comes up later, installed, quiet option, quiet environment,
     staging, Windows, no_open, program found, version readable, signed, launch works, a wait,
     Get YouGame, download page opens, the program is the YouGame app (else the uninstaller), a valid
     update marker at the first look, one appearing while the hook waits, the marker's version
     already installed (a leftover); times seven tray_from cases. */
  steam_env[0] = "480"; /* Steam markers never matter off Linux */
  /* ...and when the game asks: at start, later (start quietly, never a window), on use, and a value
     the header doesn't know (taken as at start). */
  for (ask_i = 0; ask_i < 4; ++ask_i)
  for (tray = 0; tray < TRAYS; ++tray)
    for (mask = 0; mask < (1u << 19); ++mask) {
      static const int asks[4] = {YG_START_ASK_AT_START, YG_START_ASK_LATER, YG_START_ASK_ON_USE, 7};
      yg_start_result expected = YG_START_UNAVAILABLE, got;
      int quiet, tried, found, named, versioned, new_enough, checked, launched, started, text, offers;
      int look, done, reached, upd_first, waits, upd_wait, later, on_use, would_offer;
      char update_to[64];
      ++cases;
      memset(&o, 0, sizeof o);
      o.game = "start-test";
      running = !!(mask & 1);
      after = !!(mask & 2);
      installed = !!(mask & 4);
      o.quiet = !!(mask & 8);
      quiet_env = !!(mask & 16);
      o.staging = want_staging = !!(mask & 32);
      yg__start_test_windows = !!(mask & 64);
      o.no_open = !!(mask & 128);
      finds = !!(mask & 256);
      version_reads = !!(mask & 512);
      signed_ok = !!(mask & 1024);
      launches = !!(mask & 2048);
      o.open_wait_ms = (mask & 4096) ? 1200 : 0;
      picks_get = !!(mask & 8192);
      download = !!(mask & 16384);
      program_now = (mask & 32768) ? &genuine[want_staging] : &uninstaller[want_staging];
      marker = !!(mask & 65536);
      marker_later = !!(mask & 131072);
      reached = !!(mask & 262144);
      marker_to = reached ? "0.0.1" : "99.0"; /* every tray case's version reaches 0.0.1, none 99.0 */
      o.tray_from = trays[tray].tray_from;
      memcpy(have_version, trays[tray].have, sizeof have_version);
      strcpy(update_to, "unset");
      o.update_to = update_to;
      o.update_to_cap = sizeof update_to;
      o.update_to_magic = YG_START_UPDATE_TO_MAGIC; /* cleared at entry: "" on every other result */
      o.ask = asks[ask_i];

      /* The model, written out independently of the header. */
      later = ask_i == 1;
      on_use = ask_i == 2;
      quiet = o.quiet || quiet_env;
      /* (a) and (d): Windows, not running, a valid marker: updating, whatever else holds, unless the
         installed program is the YouGame app and its version reaches the marker's (a leftover). */
      look = !running && yg__start_test_windows && marker;
      done = look && version_reads && reached;
      upd_first = look && !done;
      tried = !running && !upd_first && !quiet && installed && yg__start_test_windows && !o.no_open &&
              trays[tray].valid;
      found = tried && finds;
      named = found && (mask & 32768);
      versioned = named;
      new_enough = versioned && version_reads && trays[tray].new_enough;
      checked = new_enough;
      launched = checked && signed_ok;
      started = launched && launches;
      if (!installed) text = YG__START_TEXT_MISSING;
      else if (!named) text = YG__START_TEXT_NOT_RUNNING; /* not found, or not the YouGame app */
      else if (!new_enough) text = YG__START_TEXT_UPDATE;
      else if (!signed_ok) text = YG__START_TEXT_NOT_RUNNING;
      else text = YG__START_TEXT_DIDNT_OPEN; /* launch failed, or never came up */
      /* (b): started, waiting, not up at the first poll, and the marker is there by then. */
      waits = started && o.open_wait_ms;
      upd_wait = waits && !after && marker_later && !reached; /* started at have: a leftover is not news */
      would_offer = !running && !upd_first && !quiet && !(started && (!o.open_wait_ms || after || upd_wait));
      offers = would_offer && !later; /* asked later: no window, ever */
      if (running) expected = YG_START_RUNNING;
      else if (upd_first) expected = YG_START_UPDATING;
      else if (quiet) expected = installed ? YG_START_INSTALLED : YG_START_MISSING;
      else if (upd_wait) expected = YG_START_UPDATING;
      else if (!would_offer) expected = YG_START_OPENED;
      else if (later) expected = installed ? YG_START_INSTALLED : YG_START_MISSING;
      else if (!picks_get) expected = YG_START_DECLINED;
      else expected = download ? YG_START_OFFERED : YG_START_UNAVAILABLE;

      reset();
      got = yg_start(&o);
      CHECK(got == expected);
      CHECK(installed_calls == !running);
      /* Play offline at start is noted once, read only where the window would come up at start. */
      CHECK(offline_reads == (would_offer && !later && !on_use));
      CHECK(offline_notes == (offers && !on_use && !picks_get));
      /* The leftover check at the first look reads the version by path, holding nothing. */
      CHECK(installed_version_calls == look);
      CHECK(find_calls == tried);
      CHECK(named_calls == found);
      CHECK(version_calls == versioned);
      CHECK(signed_calls == checked);
      CHECK(launch_calls == launched);
      CHECK(close_calls == found && open_finds == 0); /* every held program is let go */
      CHECK(offer_calls == offers);
      if (offers) CHECK(offer_text == text && offer_on_use == on_use);
      CHECK(download_calls == (offers && picks_get));
      if (later) CHECK(!offer_calls && !download_calls && got != YG_START_OFFERED && got != YG_START_DECLINED);
      if (waits) {
        CHECK(sleeps == (after || upd_wait ? 1 : 3) && slept == (after || upd_wait ? 500u : 1200u) &&
              last_sleep_ok);
      } else {
        CHECK(sleeps == 0);
      }
      CHECK(running_calls == 1 + sleeps && steam_calls == 0);
      /* The marker is read once after the first look, then at each poll the channel did not answer;
         never on macOS or Linux. */
      CHECK(marker_calls == (!running && yg__start_test_windows) + (waits && !after ? sleeps : 0));
      CHECK(strcmp(update_to, got == YG_START_UPDATING ? marker_to : "") == 0);
      if (got == YG_START_UPDATING) CHECK(yg__start_test_windows && !offer_calls && !download_calls);
      if (upd_first) CHECK(!find_calls && !launch_calls && !sleeps); /* nothing started or shown */
      if (look && done) CHECK(got != YG_START_UPDATING); /* (e) a leftover marker changes nothing */
      /* (c): no marker at any look: exactly the behaviour without the marker. */
      if (!marker && !marker_later) CHECK(got != YG_START_UPDATING);
      /* The rules the owner set, checked directly as well. */
      if (quiet) CHECK(!find_calls && !launch_calls && !offer_calls && !download_calls && !sleeps);
      if (!yg__start_test_windows) CHECK(!find_calls && !launch_calls && got != YG_START_OPENED);
      if (!yg__start_test_windows && installed && offers) CHECK(offer_text == YG__START_TEXT_NOT_RUNNING);
      if (o.no_open || !trays[tray].valid) CHECK(!find_calls && !launch_calls);
      if (o.no_open && installed && offers) CHECK(offer_text == YG__START_TEXT_NOT_RUNNING);
      if (launch_calls) CHECK(signed_calls && version_calls && trays[tray].new_enough);
      if (launch_calls) CHECK(program_now == &genuine[want_staging]);
      if (running) CHECK(!installed_calls && !offer_calls && !download_calls);
    }

  marker_to = "0.13.1415";
  /* The wait is capped at 60 s, polled every 500 ms, without actually sleeping. */
  ++cases;
  memset(&o, 0, sizeof o);
  o.game = "start-test";
  o.tray_from = "0.13.1407";
  o.open_wait_ms = UINT_MAX;
  yg__start_test_windows = 1;
  want_staging = running = after = quiet_env = picks_get = marker = marker_later = 0;
  installed = finds = version_reads = signed_ok = launches = 1;
  program_now = &genuine[0];
  have_version[0] = 0; have_version[1] = 13; have_version[2] = 1407;
  reset();
  CHECK(yg_start(&o) == YG_START_DECLINED);
  CHECK(sleeps == 120 && slept == 60000 && running_calls == 121 && marker_calls == 121 && last_sleep_ok);
  CHECK(offer_calls == 1 && offer_text == YG__START_TEXT_DIDNT_OPEN);
  /* Open YouGame in that window: the same checked tray start, at any version, now the player asked.
     It starts: opened. It won't start: the download page, as Get YouGame. On the needs-update window
     there is no Open button, so that answer only declines. */
  {
    int download_was = download;
    ++cases;
    picks_get = YG__START_ANSWER_OPEN;
    o.open_wait_ms = 500; /* started, but not up in time: "didn't open", then Open starts it again */
    up_after_launch = 2;  /* ...and the second start comes up within open_wait_ms */
    reset();
    CHECK(yg_start(&o) == YG_START_OPENED && offer_text == YG__START_TEXT_DIDNT_OPEN);
    CHECK(offer_calls == 1 && launch_calls == 2 && !download_calls && sleeps == 2);
    ++cases;
    up_after_launch = 0;  /* the second start never comes up either: Open waits, then declines (it is starting) */
    download = 1;
    reset();
    CHECK(yg_start(&o) == YG_START_DECLINED && offer_text == YG__START_TEXT_DIDNT_OPEN);
    CHECK(launch_calls == 2 && !download_calls && sleeps == 2);
    ++cases;
    launches = 0; /* the start fails both times: the download page */
    reset();
    CHECK(yg_start(&o) == YG_START_OFFERED && offer_text == YG__START_TEXT_DIDNT_OPEN);
    CHECK(launch_calls == 2 && download_calls == 1);
    ++cases;
    o.open_wait_ms = 0;
    launches = 1;
    o.no_open = 1; /* "isn't running", then Open: the player's own choice, so it starts even with no_open */
    reset();
    CHECK(yg_start(&o) == YG_START_OPENED && offer_text == YG__START_TEXT_NOT_RUNNING);
    CHECK(offer_calls == 1 && launch_calls == 1 && !download_calls);
    ++cases;
    after = 1; /* YouGame came up while the window was open: taken as is, nothing started */
    reset();
    CHECK(yg_start(&o) == YG_START_OPENED && offer_calls == 1 && !launch_calls && !find_calls);
    after = 0;
    ++cases;
    marker_later = 1; /* ...or quit to install an update meanwhile: say so, nothing started */
    {
      char upd[64] = "";
      o.update_to = upd;
      o.update_to_cap = sizeof upd;
      reset();
      CHECK(yg_start(&o) == YG_START_UPDATING && offer_calls == 1 && !launch_calls && !download_calls);
      CHECK(strcmp(upd, marker_to) == 0);
      o.update_to = NULL;
      o.update_to_cap = 0;
    }
    ++cases;
    have_version[2] = 1415; /* an old marker whose version is installed: a finished update, so Open starts it */
    reset();
    CHECK(yg_start(&o) == YG_START_OPENED && launch_calls == 1 && marker_calls == 2);
    ++cases;
    marker_written_at = 1e12; /* a young marker, its version installed: still updating (post-steps) */
    reset();
    CHECK(yg_start(&o) == YG_START_UPDATING && !launch_calls && marker_calls == 2);
    marker_written_at = -20000;
    have_version[2] = 1407;
    ++cases;
    marker_from = 3; /* the marker appears while Open waits: it quit to install an update */
    o.open_wait_ms = 500;
    reset();
    CHECK(yg_start(&o) == YG_START_UPDATING && launch_calls == 1 && sleeps == 1 && marker_calls == 3);
    CHECK(!download_calls);
    marker_from = 2;
    o.open_wait_ms = 0;
    marker_later = 0;
    ++cases;
    launches = 0;
    reset();
    CHECK(yg_start(&o) == YG_START_OFFERED && offer_text == YG__START_TEXT_NOT_RUNNING);
    CHECK(launch_calls == 1 && download_calls == 1);
    ++cases;
    launches = 1;
    raised = 1; /* run as administrator: the OK-only window, and Open is never offered */
    reset();
    CHECK(yg_start(&o) == YG_START_DECLINED && offer_text == YG__START_TEXT_RAISED);
    CHECK(!launch_calls && !download_calls);
    ++cases;
    yg__start_test_windows = 0; /* not Windows: never the administrator window */
    yg__start_test_macos = 1;
    reset();
    yg_start(&o);
    CHECK(offer_text == YG__START_TEXT_NOT_RUNNING && !launch_calls);
    yg__start_test_windows = 1;
    yg__start_test_macos = 0;
    raised = 0;
    ++cases;
    o.no_open = 0;
    have_version[2] = 1406; /* older than tray_from: "needs an update" */
    reset();
    CHECK(yg_start(&o) == YG_START_DECLINED && offer_text == YG__START_TEXT_UPDATE);
    CHECK(!launch_calls && !download_calls);
    have_version[2] = 1407;
    picks_get = 0;
    download = download_was;
    o.open_wait_ms = UINT_MAX;
  }
  /* (b) A YouGame the hook started quits to install an update: its marker shows up at the third
     poll, and the hook stops waiting there, with no small window. */
  ++cases;
  o.open_wait_ms = 25000;
  marker_later = 1;
  marker_from = 4; /* the first look, then polls 1 and 2 find nothing */
  reset();
  CHECK(yg_start(&o) == YG_START_UPDATING);
  CHECK(launch_calls == 1 && sleeps == 3 && slept == 1500 && running_calls == 4 && marker_calls == 4);
  CHECK(!offer_calls && !download_calls);
  /* the channel answering first still wins */
  ++cases;
  after = 1;
  reset();
  CHECK(yg_start(&o) == YG_START_OPENED && sleeps == 1 && marker_calls == 1);
  /* The wait is bounded by the clock: marker reads that take 1 s each (a busy disk) end a 5 s wait
     after 4 polls (the clock reads 0.5, 2, 3.5 and 5 s), not 10. Across the 32-bit clock's wrap too. */
  after = marker_later = 0;
  o.open_wait_ms = 5000;
  {
    static const unsigned long starts[] = {0, 0xFFFFF000UL, 0xFFFFFFFFUL};
    size_t k;
    for (k = 0; k < 3; ++k) {
      ++cases;
      fake_ms = starts[k];
      marker_cost = 1000;
      reset();
      CHECK(yg_start(&o) == YG_START_DECLINED && offer_text == YG__START_TEXT_DIDNT_OPEN);
      CHECK(sleeps == 4 && slept == 2000 && running_calls == 5 && marker_calls == 5);
    }
    /* reads that cost nothing: the sleeps alone, 10 polls */
    ++cases;
    marker_cost = 0;
    reset();
    CHECK(yg_start(&o) == YG_START_DECLINED && sleeps == 10 && slept == 5000);
    /* a marker read that takes 60 s: the next poll is the last, then the small window */
    ++cases;
    marker_cost = 60000;
    o.open_wait_ms = UINT_MAX;
    reset();
    CHECK(yg_start(&o) == YG_START_DECLINED && sleeps == 2 && marker_calls == 3);
    marker_cost = 0;
  }
  /* (e) A leftover marker: YouGame finished an update to 0.13.1407 and the marker is still there.
     The installed 0.13.1407 reaches it, so YouGame is started as usual; one version older and it is
     still updating. In the wait, the version it was started at decides the same way. */
  ++cases;
  o.open_wait_ms = 0;
  marker = 1;
  marker_to = "0.13.1407";
  marker_written_at = (double)fake_ms;
  reset();
  CHECK(yg_start(&o) == YG_START_UPDATING && !launch_calls && !installed_version_calls);
  fake_ms += 19999;
  reset();
  CHECK(yg_start(&o) == YG_START_UPDATING && !launch_calls);
  ++fake_ms; /* at 20 s, version equality may skip a leftover marker */
  reset();
  CHECK(yg_start(&o) == YG_START_OPENED && launch_calls == 1 && installed_version_calls == 1 && find_calls == 1);
  ++cases;
  marker_to = "0.13.1408";
  reset();
  CHECK(yg_start(&o) == YG_START_UPDATING && installed_version_calls == 1 && !find_calls && !launch_calls && !offer_calls);
  ++cases;
  marker_to = "0.13.1407";
  version_reads = 0; /* the version cannot be read: not proven done, so updating */
  reset();
  CHECK(yg_start(&o) == YG_START_UPDATING && installed_version_calls == 1 && !find_calls && !launch_calls);
  version_reads = 1;
  ++cases;
  marker = 0;
  marker_later = 1;
  marker_from = 2;
  o.open_wait_ms = 1200;
  reset();
  CHECK(yg_start(&o) == YG_START_DECLINED && sleeps == 3 && marker_calls == 4); /* a leftover in the wait */
  marker_written_at = (double)fake_ms;
  reset();
  CHECK(yg_start(&o) == YG_START_UPDATING && sleeps == 1 && marker_calls == 2);
  marker_written_at = -20000;
  ++cases;
  marker_to = "0.13.1408";
  reset();
  CHECK(yg_start(&o) == YG_START_UPDATING && sleeps == 1 && marker_calls == 2);
  marker_to = "0.13.1415";
  marker_later = 0;
  o.open_wait_ms = 25000;
  /* (d) quiet: the marker is a fact, so a quiet run reports it */
  ++cases;
  after = 0;
  marker = 1;
  o.quiet = 1;
  reset();
  /* (the leftover check reads the installed version, 0.13.1407, below the marker's 0.13.1415) */
  CHECK(yg_start(&o) == YG_START_UPDATING && installed_version_calls == 1 && !find_calls && !offer_calls && !sleeps);
  /* macOS and Linux: never updating, the marker is not even read */
  ++cases;
  yg__start_test_windows = 0;
  reset();
  CHECK(yg_start(&o) == YG_START_INSTALLED && marker_calls == 0);
  o.quiet = 0;
  reset();
  CHECK(yg_start(&o) == YG_START_DECLINED && marker_calls == 0 && offer_text == YG__START_TEXT_NOT_RUNNING);
  yg__start_test_windows = 1;
  marker = marker_later = 0;
  marker_from = 2;
  o.open_wait_ms = UINT_MAX;
  /* Programs the same certificate signs, with the same version, are found but never started: the
     uninstaller (right ProductName, wrong FileDescription, no InternalName), the installer,
     elevate.exe, the renamed uninstaller, the other flavour's app, and the rest. */
  o.open_wait_ms = 0;
  {
    size_t i, f;
    for (f = 0; f < 2; ++f)
      for (i = 0; i <= REFUSED_SHAPES; ++i) {
        ++cases;
        o.staging = want_staging = (int)f;
        program_now = i == REFUSED_SHAPES ? &uninstaller[f] : &refused[i][f];
        reset();
        CHECK(yg_start(&o) == YG_START_DECLINED);
        CHECK(find_calls == 1 && named_calls == 1 && close_calls == 1 && open_finds == 0);
        CHECK(!version_calls && !signed_calls && !launch_calls);
        CHECK(offer_calls == 1 && offer_text == YG__START_TEXT_NOT_RUNNING);
      }
    /* and the real app, same settings, is started */
    for (f = 0; f < 2; ++f) {
      ++cases;
      o.staging = want_staging = (int)f;
      program_now = &genuine[f];
      reset();
      CHECK(yg_start(&o) == YG_START_OPENED);
      CHECK(named_calls == 1 && version_calls == 1 && signed_calls == 1 && launch_calls == 1);
    }
    o.staging = want_staging = 0;
  }
  {
    const char *bad[] = {NULL, "", "Upper", "a/b", "a b", "a?x", "a_b", "a\x80", NULL};
    char long_slug[82];
    size_t i;
    memset(long_slug, 'a', 81);
    long_slug[81] = 0;
    for (i = 0; i < 9; ++i) {
      ++cases;
      o.game = i == 8 ? long_slug : bad[i];
      reset();
      CHECK(yg_start(&o) == YG_START_UNAVAILABLE);
      CHECK(!running_calls && !installed_calls && !find_calls && !offer_calls && !download_calls);
    }
    ++cases;
    reset();
    CHECK(yg_start(NULL) == YG_START_UNAVAILABLE);
    CHECK(!running_calls && !installed_calls);
    /* Exactly 80 characters is accepted. */
    ++cases;
    long_slug[80] = 0;
    o.game = long_slug;
    o.quiet = 1;
    reset();
    CHECK(yg_start(&o) == YG_START_INSTALLED);
    CHECK(!find_calls && !offer_calls && !download_calls);
  }
  offline_tests();
  mac_adapter_tests();
  macos_tests();
  linux_adapter_tests();
  linux_tests();
  background_tests();
  box_tests();
  printf("yougame_start_test: %u cases, %u checks passed\n", cases, checks);
  return 0;
}
