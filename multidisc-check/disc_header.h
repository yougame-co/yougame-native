/* Reads the public disc header (game ID, revision and title) of a GameCube or Wii disc image the
 * player owns. Only the first bytes of the image are read; nothing is copied or sent anywhere.
 *
 * Formats: plain ISO/GCM, WBFS (header copy at 0x200), WIA and RVZ (header kept uncompressed at
 * 0x58) and CISO (data starts at 0x8000). GCZ and other compressed formats report "unknown format".
 */
#ifndef DISC_HEADER_H
#define DISC_HEADER_H

#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

typedef struct {
  int ok;
  char id[7];     /* e.g. GALE01, RSBE01 */
  int revision;
  char title[65]; /* as the disc names itself */
  const char *system; /* "GameCube" or "Wii" */
  const char *format; /* "ISO", "WBFS", "RVZ", "WIA", "CISO" */
  char error[96];
} disc_header;

static int dh_be32(const unsigned char *p) { return (int)((unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3]); }

static int dh_parse(const unsigned char *h, disc_header *out) {
  unsigned wii = (unsigned)dh_be32(h + 0x18), gc = (unsigned)dh_be32(h + 0x1c);
  if (wii == 0x5D1C9EA3u) out->system = "Wii";
  else if (gc == 0xC2339F3Du) out->system = "GameCube";
  else return 0;
  int i;
  for (i = 0; i < 6; i++) out->id[i] = (h[i] >= 0x20 && h[i] < 0x7f) ? (char)h[i] : '?';
  out->id[6] = 0;
  out->revision = h[7];
  for (i = 0; i < 64 && h[0x20 + i]; i++) out->title[i] = (h[0x20 + i] >= 0x20 && h[0x20 + i] < 0x7f) ? (char)h[0x20 + i] : '?';
  out->title[i] = 0;
  out->ok = 1;
  return 1;
}

static FILE *dh_open(const char *path) {
#ifdef _WIN32
  wchar_t wide[4096];
  if (!MultiByteToWideChar(65001 /* CP_UTF8 */, 0, path, -1, wide, 4096)) return NULL;
  return _wfopen(wide, L"rb");
#else
  return fopen(path, "rb");
#endif
}

static disc_header read_disc_header(const char *path) {
  disc_header d;
  memset(&d, 0, sizeof d);
  if (!path || !*path) { snprintf(d.error, sizeof d.error, "not given to the game"); return d; }
  FILE *f = dh_open(path);
  if (!f) { snprintf(d.error, sizeof d.error, "could not open the disc image"); return d; }
  unsigned char buf[0x8000 + 0x80];
  size_t n = fread(buf, 1, sizeof buf, f);
  fclose(f);
  if (n < 0x80) { snprintf(d.error, sizeof d.error, "the disc image is too short"); return d; }
  struct { const char *name; size_t at; int magic; } tries[] = {
    { "ISO", 0, 0 },
    { "WBFS", 0x200, 1 },
    { "RVZ", 0x58, 2 },
    { "WIA", 0x58, 3 },
    { "CISO", 0x8000, 4 },
  };
  for (size_t t = 0; t < sizeof tries / sizeof tries[0]; t++) {
    if (tries[t].at + 0x80 > n) continue;
    if (tries[t].magic == 1 && memcmp(buf, "WBFS", 4)) continue;
    if (tries[t].magic == 2 && memcmp(buf, "RVZ\x01", 4)) continue;
    if (tries[t].magic == 3 && memcmp(buf, "WIA\x01", 4)) continue;
    if (tries[t].magic == 4 && memcmp(buf, "CISO", 4)) continue;
    if (dh_parse(buf + tries[t].at, &d)) { d.format = tries[t].name; return d; }
  }
  snprintf(d.error, sizeof d.error, "unknown format (no GameCube or Wii header found)");
  return d;
}

#endif
