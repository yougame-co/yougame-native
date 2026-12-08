/* What "Melee + Brawl check" shows: which discs the YouGame app handed it and what each one says it is.
 *
 * The app passes the player's discs two ways (https://yougame.co/sdk.md, also_requires: "A desktop build ... gets each other game"):
 *   arguments  --disc {disc} --disc-brawl {disc:brawl}   (yougame-native.json)
 *   environment YOUGAME_DISC_BASE, YOUGAME_DISC_BRAWL    (set by the app for every declared slot)
 * Arguments win; the environment is read when an argument is missing.
 *
 * Brawl's unpacked files (sdk.md, "{disc:<slot>:files}"): --brawl-files {disc:brawl:files} or YOUGAME_DISC_BRAWL_FILES,
 * a read-only folder with files/ and sys/. Only names and sizes are read here: no file is opened, copied or sent.
 */
#ifndef REPORT_H
#define REPORT_H

#include <stdlib.h>
#include "disc_header.h"
#ifndef _WIN32
#include <dirent.h>
#include <sys/stat.h>
#endif

#define REPORT_MAX 4096
#define WALK_CAP 20000   /* entries visited before the count stops */
#define NAMES_MAX 512    /* names collected from one folder for sorting */
#define PATH_CAP 4096

/* The environment as UTF-8 (Windows' getenv answers in the ANSI code page). */
static const char *env_utf8(const char *name) {
#ifdef _WIN32
  static char kept[3][4096];
  static int next;
  wchar_t wname[64], value[4096];
  if (!MultiByteToWideChar(65001, 0, name, -1, wname, 64)) return NULL;
  DWORD n = GetEnvironmentVariableW(wname, value, 4096);
  if (!n || n >= 4096) return NULL;
  char *out = kept[next++ % 3];
  return WideCharToMultiByte(65001, 0, value, -1, out, 4096, NULL, NULL) ? out : NULL;
#else
  return getenv(name);
#endif
}

static const char *arg_after(int argc, char **argv, const char *flag) {
  for (int i = 1; i + 1 < argc; i++)
    if (!strcmp(argv[i], flag)) return argv[i + 1];
  return NULL;
}

static void line_for(char *out, size_t cap, const char *label, const char *want, const char *path) {
  disc_header d = read_disc_header(path);
  size_t len = strlen(out);
  if (!d.ok) {
    snprintf(out + len, cap - len, "%s: %s\n", label, d.error);
    return;
  }
  int match = want && !strncmp(d.id, want, strlen(want));
  snprintf(out + len, cap - len, "%s: %s (%s rev %d, %s %s)%s\n", label, d.title, d.id, d.revision, d.system, d.format,
           want && !match ? "  <- not the expected game" : "");
}

/* ---- Brawl's unpacked files: names and sizes only ---- */

typedef struct {
  long files, seen;
  unsigned long long bytes;
  int capped;
} walk_t;

#ifdef _WIN32
static int to_wide(const char *in, wchar_t *out, int cap) { return MultiByteToWideChar(CP_UTF8, 0, in, -1, out, cap) > 0; }

static void walk_w(const wchar_t *dir, walk_t *w, int depth) {
  wchar_t pat[PATH_CAP];
  if (depth > 64 || _snwprintf(pat, PATH_CAP, L"%ls\\*", dir) < 0) return;
  pat[PATH_CAP - 1] = 0;
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(pat, &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
    if (++w->seen > WALK_CAP) { w->capped = 1; break; }
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
      wchar_t sub[PATH_CAP];
      if (_snwprintf(sub, PATH_CAP, L"%ls\\%ls", dir, fd.cFileName) > 0) { sub[PATH_CAP - 1] = 0; walk_w(sub, w, depth + 1); }
      if (w->capped) break;
    } else {
      w->files++;
      w->bytes += ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
    }
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

static void walk_dir(const char *dir, walk_t *w) {
  wchar_t wd[PATH_CAP];
  if (to_wide(dir, wd, PATH_CAP)) walk_w(wd, w, 0);
}

static int file_size(const char *path, unsigned long long *size) {
  wchar_t wp[PATH_CAP];
  WIN32_FILE_ATTRIBUTE_DATA a;
  if (!to_wide(path, wp, PATH_CAP) || !GetFileAttributesExW(wp, GetFileExInfoStandard, &a)) return 0;
  if (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return 0;
  *size = ((unsigned long long)a.nFileSizeHigh << 32) | a.nFileSizeLow;
  return 1;
}

static int list_names(const char *dir, char names[][64], int cap) {
  wchar_t wd[PATH_CAP], pat[PATH_CAP];
  if (!to_wide(dir, wd, PATH_CAP) || _snwprintf(pat, PATH_CAP, L"%ls\\*", wd) < 0) return 0;
  pat[PATH_CAP - 1] = 0;
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(pat, &fd);
  if (h == INVALID_HANDLE_VALUE) return 0;
  int n = 0;
  do {
    if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
    if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, names[n], 64, NULL, NULL) <= 0) continue;
    names[n][63] = 0;
    n++;
  } while (n < cap && FindNextFileW(h, &fd));
  FindClose(h);
  return n;
}
#else
static void walk_rec(char *path, size_t len, walk_t *w, int depth) {
  if (depth > 64) return;
  DIR *d = opendir(path);
  if (!d) return;
  struct dirent *e;
  while ((e = readdir(d))) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    if (++w->seen > WALK_CAP) { w->capped = 1; break; }
    int n = snprintf(path + len, PATH_CAP - len, "/%s", e->d_name);
    if (n < 0 || (size_t)n >= PATH_CAP - len) continue;
    struct stat st;
    if (!lstat(path, &st)) {
      if (S_ISDIR(st.st_mode)) walk_rec(path, len + (size_t)n, w, depth + 1);
      else if (S_ISREG(st.st_mode)) { w->files++; w->bytes += (unsigned long long)st.st_size; }
    }
    path[len] = 0;
    if (w->capped) break;
  }
  closedir(d);
}

static void walk_dir(const char *dir, walk_t *w) {
  char path[PATH_CAP];
  size_t len = strlen(dir);
  if (len >= PATH_CAP) return;
  memcpy(path, dir, len + 1);
  walk_rec(path, len, w, 0);
}

static int file_size(const char *path, unsigned long long *size) {
  struct stat st;
  if (stat(path, &st) || !S_ISREG(st.st_mode)) return 0;
  *size = (unsigned long long)st.st_size;
  return 1;
}

static int list_names(const char *dir, char names[][64], int cap) {
  DIR *d = opendir(dir);
  if (!d) return 0;
  int n = 0;
  struct dirent *e;
  while (n < cap && (e = readdir(d))) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    snprintf(names[n++], 64, "%s", e->d_name);
  }
  closedir(d);
  return n;
}
#endif

static int name_cmp(const void *a, const void *b) {
  const unsigned char *x = a, *y = b;
  for (;; x++, y++) {
    int cx = (*x >= 'A' && *x <= 'Z') ? *x + 32 : *x, cy = (*y >= 'A' && *y <= 'Z') ? *y + 32 : *y;
    if (cx != cy || !cx) return cx - cy;
  }
}

static void sub_path(char *out, const char *root, const char *rest) {
#ifdef _WIN32
  snprintf(out, PATH_CAP, "%s\\%s", root, rest);
  for (char *p = out + strlen(root); *p; p++) if (*p == '/') *p = '\\';
#else
  snprintf(out, PATH_CAP, "%s/%s", root, rest);
#endif
}

static void files_lines(char *out, size_t cap, const char *root) {
  size_t len = strlen(out);
  walk_t all = {0};
  if (root && *root) walk_dir(root, &all);
  if (!root || !*root || !all.files) {
    snprintf(out + len, cap - len, "Brawl's files: not given (app too old or not unpacked yet)\n");
    return;
  }
  char p[PATH_CAP];
  unsigned long long dol = 0;
  sub_path(p, root, "sys/main.dol");
  int have_dol = file_size(p, &dol);
  static char names[NAMES_MAX][64];
  sub_path(p, root, "files/stage/melee");
  int n = list_names(p, names, NAMES_MAX);
  qsort(names, (size_t)n, sizeof names[0], name_cmp);
  walk_t snd = {0};
  sub_path(p, root, "files/sound");
  walk_dir(p, &snd);

  len += (size_t)snprintf(out + len, cap - len, "Brawl's files: %ld%s files, %.1f GB\n", all.files, all.capped ? "+" : "",
                          (double)all.bytes / 1e9);
  if (len >= cap) return;
  if (have_dol) len += (size_t)snprintf(out + len, cap - len, "sys/main.dol: %llu bytes\n", dol);
  else len += (size_t)snprintf(out + len, cap - len, "sys/main.dol: missing\n");
  if (len >= cap) return;
  len += (size_t)snprintf(out + len, cap - len, "Stages: ");
  if (!n && len < cap) len += (size_t)snprintf(out + len, cap - len, "none in files/stage/melee/");
  for (int i = 0; i < n && i < 5 && len < cap; i++)
    len += (size_t)snprintf(out + len, cap - len, "%s%s", i ? ", " : "", names[i]);
  if (n > 5 && len < cap) len += (size_t)snprintf(out + len, cap - len, " (+%d more)", n - 5);
  if (len < cap) len += (size_t)snprintf(out + len, cap - len, "\nSounds: %ld%s files in files/sound/\n", snd.files, snd.capped ? "+" : "");
  /* What a build can list under "discs": {"brawl": {"files": [...]}}: each top folder under files/ and its size. */
  sub_path(p, root, "files");
  int top = list_names(p, names, NAMES_MAX);
  qsort(names, (size_t)top, sizeof names[0], name_cmp);
  if (len < cap) len += (size_t)snprintf(out + len, cap - len, "Folders in files/:");
  int shown = 0;
  for (int i = 0; i < top && shown < 16 && len < cap; i++) {
    char sub[PATH_CAP], rel[80];
    snprintf(rel, sizeof rel, "files/%s", names[i]);
    sub_path(sub, root, rel);
    walk_t f = {0};
    walk_dir(sub, &f);
    if (!f.files) continue;
    len += (size_t)snprintf(out + len, cap - len, "%s %s %.0f MB", shown++ ? "," : "", names[i], (double)f.bytes / 1e6);
  }
  if (top > 16 && len < cap) len += (size_t)snprintf(out + len, cap - len, " (+more)");
  if (len < cap) snprintf(out + len, cap - len, "\n");
}

/* Fills `out`; returns 1 when both discs were read and are the expected games. */
static int build_report(int argc, char **argv, char *out, size_t cap) {
  const char *melee = arg_after(argc, argv, "--disc");
  const char *brawl = arg_after(argc, argv, "--disc-brawl");
  if (!melee) melee = env_utf8("YOUGAME_DISC_BASE");
  if (!brawl) brawl = env_utf8("YOUGAME_DISC_BRAWL");
  const char *brawl_files = arg_after(argc, argv, "--brawl-files");
  if (!brawl_files) brawl_files = env_utf8("YOUGAME_DISC_BRAWL_FILES");
  out[0] = 0;
  snprintf(out, cap, "Melee + Brawl check\n\n");
  line_for(out, cap, "Melee disc", "GAL", melee);
  line_for(out, cap, "Brawl disc", "RSB", brawl);
  files_lines(out, cap, brawl_files);
  disc_header a = read_disc_header(melee), b = read_disc_header(brawl);
  int ok = a.ok && b.ok && !strncmp(a.id, "GAL", 3) && !strncmp(b.id, "RSB", 3);
  size_t len = strlen(out);
  snprintf(out + len, cap - len, "\n%s\n",
           ok ? "Both games came from your own discs. Nothing from either game was downloaded."
              : "One of the discs is missing or is not the expected game.");
  return ok;
}

#endif
