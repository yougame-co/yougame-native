/* Windows only: draws the start hook's small window offscreen, with the real layout and GDI text
 * code, and checks it at every scale from 100% to 300% for four names: the main pill inside the
 * window and clear of the other button, both buttons inside the text column, and the panel's name
 * inside the panel. Both windows: "Play <game> online" (online is an extra) and "<game> needs
 * YouGame" (the game needs it). It saves pictures, as 32-bit BMP files, for "Melee Unlocked" at
 * 100%, 150% and 200%.
 *
 * Then the plugin's box over the game (yg_box_show), each screen at 1x/1.5x/2x in a 1280x720, 1904x993
 * and 640x360 client: the heading in a real bold face with heavier strokes than the body, the focus
 * ring drawn on the main button from the start at every size and moving to Back on Tab, and the main
 * label on its pill; and a two-line notice's alpha (pill 95%, words solid, clear around). Pictures:
 * box-<screen>-<client>-<scale>.bmp and notice-100.bmp.
 *
 *   x86_64-w64-mingw32-gcc -std=c99 -Wall -Wextra -Wpedantic tests/yougame_start_render.c \
 *     -I. -ladvapi32 -lshell32 -luser32 -lgdi32 -o yougame_start_render.exe
 *   yougame_start_render.exe <folder for the pictures>
 *
 * Exit 0: every check passed. Exit 1: a check failed (each failure printed). It shows no window and
 * starts nothing; it needs a Windows desktop session only for the Segoe UI font. */
#ifndef _WIN32
#error "yougame_start_render.c draws with GDI: build it for Windows"
#endif
#define YOUGAME_START_IMPLEMENTATION
#include "../yougame_start.h"

static int failures;

static int save_bmp(const char *path, const DWORD *bits, int w, int h) {
  BITMAPFILEHEADER fh;
  BITMAPINFOHEADER ih;
  FILE *f = fopen(path, "wb");
  DWORD size = (DWORD)w * (DWORD)h * 4;
  if (!f) return 0;
  memset(&fh, 0, sizeof fh);
  memset(&ih, 0, sizeof ih);
  fh.bfType = 0x4d42;
  fh.bfOffBits = sizeof fh + sizeof ih;
  fh.bfSize = fh.bfOffBits + size;
  ih.biSize = sizeof ih;
  ih.biWidth = w;
  ih.biHeight = -h; /* top-down, as the back buffer is */
  ih.biPlanes = 1;
  ih.biBitCount = 32;
  ih.biCompression = BI_RGB;
  ih.biSizeImage = size;
  if (fwrite(&fh, sizeof fh, 1, f) != 1 || fwrite(&ih, sizeof ih, 1, f) != 1 ||
      fwrite(bits, 1, size, f) != size) {
    fclose(f);
    return 0;
  }
  return fclose(f) == 0;
}

/* Lays out one window at scale s; with `path`, draws its buttons into the back buffer and saves it. */
static int render(const yg__start_win *w, float s, const char *path, yg__start_ui *u) {
  memset(u, 0, sizeof *u);
  u->w = w;
  u->s = s;
  u->rounded = 0; /* Windows 10's look: the hairline border is drawn into the picture */
  yg__start_ui_fonts(u);
  if (!yg__start_ui_build(u)) {
    yg__start_ui_free(u);
    return 0;
  }
  if (path) {
    yg__start_ui_button(u, YG__START_ID_MAIN, u->dc, &u->main, u->main.left, u->main.top, 0, 0, 0);
    if (w->later_label)
      yg__start_ui_button(u, YG__START_ID_LATER, u->dc, &u->later, u->later.left, u->later.top, 0, 0, 0);
    yg__start_ui_button(u, YG__START_ID_CLOSE, u->dc, &u->close, u->close.left, u->close.top, 0, 0, 0);
    GdiFlush();
    if (!save_bmp(path, u->bits, u->cw, u->ch)) {
      printf("FAIL could not write %s\n", path);
      ++failures;
    }
  }
  return 1;
}

static void fail(const char *what, const char *popup, const char *name, float s) {
  printf("FAIL %s: %s window, name %s, scale %.2f\n", what, popup, name ? name : "(none)", s);
  ++failures;
}

/* The plugin's box over the game (yg_box_show), drawn the way its window draws it. */
static void box_fail(const char *what, int screen, int cw, int ch, float s) {
  printf("FAIL box %s: screen %d, client %dx%d, scale %.2f\n", what, screen, cw, ch, s);
  ++failures;
}

/* The mean length of a run of ink (pixels brighter than the panel by a clear margin) along rows of r:
   heavier strokes give longer runs at the same size. */
static double box_ink_run(const DWORD *bits, int bw, const yg__box_rect *r) {
  long runs = 0, ink = 0;
  int x, y;
  for (y = r->t; y < r->b; ++y) {
    int in = 0;
    for (x = r->l; x < r->r; ++x) {
      DWORD p = bits[y * bw + x];
      int g = (int)((p >> 8) & 255), on = g > 0x70;
      if (on) ++ink;
      if (on && !in) ++runs;
      in = on;
    }
  }
  return runs ? (double)ink / (double)runs : 0.;
}

/* Pixels of exactly the ring's colour around an item. */
static long box_ring_pixels(const DWORD *bits, const yg__box_layout *L, int item) {
  yg__box_rect o = yg__box_ring(L, item);
  long n = 0;
  int x, y;
  for (y = o.t; y < o.b; ++y)
    for (x = o.l; x < o.r; ++x)
      if (x >= 0 && y >= 0 && x < L->w && y < L->h && (bits[y * L->w + x] & 0xffffffu) == YG__BOX_C_FOCUS) ++n;
  return n;
}

static void box_render_tests(const char *dir) {
  static const float scales[3] = {1.f, 1.5f, 2.f};
  static const int clients[3][2] = {{1280, 720}, {1904, 993}, {640, 360}};
  static const int screens[3] = {YG_BOX_PLAY_ONLINE, YG_BOX_UPDATE, YG_BOX_SIGN_IN};
  unsigned si, ci, ki;
  printf("box screen client scale | WxH | heading weight, ink run heading/body | ring px main/back\n");
  for (ki = 0; ki < 3; ++ki)
    for (si = 0; si < 3; ++si)
      for (ci = 0; ci < 3; ++ci) {
        float s = scales[si];
        yg__box_ui *u = &yg__box_u;
        HDC dc = NULL;
        HBITMAP bmp = NULL, old = NULL;
        DWORD *bits = NULL;
        TEXTMETRICW tm;
        double run_heading, run_body;
        long ring_main, ring_back;
        int cw = (int)(clients[ci][0] * s), ch = (int)(clients[ci][1] * s), item;
        char pa[600];
        memset(u, 0, sizeof *u);
        u->s = s;
        u->cw = cw;
        u->ch = ch;
        u->hot = u->down = -1;
        yg__box_input_reset(&u->in);
        if (!yg__box_compose(screens[ki], "Melee Unlocked", "AB-12", "https://yougame.co/link", &u->words) ||
            !yg__box_layout_now(u) || !yg__start_dib(u->L.w, u->L.h, &dc, &bmp, &old, &bits)) {
          box_fail("draw", screens[ki], cw, ch, s);
          continue;
        }
        yg__box_draw(u, dc, bits);
        /* (a) A real bold heading: the font is bold, and its strokes are heavier than the body's. */
        SelectObject(dc, u->f[YG__BOX_T_HEADING]);
        memset(&tm, 0, sizeof tm);
        GetTextMetricsW(dc, &tm);
        run_heading = box_ink_run(bits, u->L.w, &u->L.heading);
        run_body = box_ink_run(bits, u->L.w, &u->L.body);
        ring_main = box_ring_pixels(bits, &u->L, YG__BOX_ITEM_MAIN);
        ring_back = box_ring_pixels(bits, &u->L, YG__BOX_ITEM_BACK);
        printf("box %d %dx%d %.2f | %dx%d | %ld, %.2f/%.2f | %ld/%ld\n", screens[ki], cw, ch, s, u->L.w, u->L.h,
               (long)tm.tmWeight, run_heading, run_body, ring_main, ring_back);
        if (tm.tmWeight < FW_BOLD) box_fail("heading font is not bold", screens[ki], cw, ch, s);
        if (!(run_heading > run_body * 1.15)) box_fail("heading strokes no heavier than the body's", screens[ki], cw, ch, s);
        /* (b) The focus ring on the main button from the start, at every window size. */
        {
          yg__box_rect o = yg__box_ring(&u->L, YG__BOX_ITEM_MAIN);
          long least = (long)(o.r - o.l) * 2 * u->L.ring / 2;
          if (ring_main < least) box_fail("no focus ring on the main button", screens[ki], cw, ch, s);
          if (ring_back) box_fail("focus ring on Back too", screens[ki], cw, ch, s);
        }
        /* Tab: the ring moves to Back to game. */
        item = yg__box_key(&u->in, YG__BOX_K_TAB, 0, 0);
        yg__box_draw(u, dc, bits);
        if (item != YG__BOX_DO_MOVED || box_ring_pixels(bits, &u->L, YG__BOX_ITEM_MAIN) ||
            box_ring_pixels(bits, &u->L, YG__BOX_ITEM_BACK) < (long)(u->L.back.r - u->L.back.l))
          box_fail("focus ring does not follow Tab", screens[ki], cw, ch, s);
        /* The main pill's label: dark on the light pill, at its centre row. */
        {
          int y = (u->L.main.t + u->L.main.b) / 2, x, dark = 0;
          for (x = u->L.main.l; x < u->L.main.r; ++x)
            if (((bits[y * u->L.w + x] >> 8) & 255) < 0x80) ++dark;
          if (!dark) box_fail("main label missing", screens[ki], cw, ch, s);
        }
        if (ci < 2 && (s == 1.f || s == 2.f)) {
          yg__box_input_reset(&u->in);
          yg__box_draw(u, dc, bits);
          snprintf(pa, sizeof pa, "%s\\box-%d-%dx%d-%d.bmp", dir, screens[ki], clients[ci][0], clients[ci][1],
                   (int)(s * 100 + .5f));
          if (!save_bmp(pa, bits, u->L.w, u->L.h)) {
            printf("FAIL could not write %s\n", pa);
            ++failures;
          }
        }
        SelectObject(dc, old);
        DeleteObject(bmp);
        DeleteDC(dc);
      }
  /* A notice: the pill at 95%, its words solid, nothing around it. */
  for (si = 0; si < 3; ++si) {
    float s = scales[si];
    yg__box_ui *u = &yg__box_u;
    HDC dc = NULL, m;
    HBITMAP bmp = NULL, old = NULL;
    DWORD *bits = NULL;
    int wide[2] = {0, 0}, k, solid = 0, pill = 0, clear = 0, x, y;
    memset(u, 0, sizeof *u);
    yg__box_fonts(u, s);
    u->notice_lines = 2;
    if (!yg__box_utf16("Ana invited you to play", u->notice_text[0], YG__BOX_NOTICE_MAX + 1) ||
        !yg__box_utf16("Bo: gg", u->notice_text[1], YG__BOX_NOTICE_MAX + 1) || !(m = CreateCompatibleDC(NULL))) {
      box_fail("notice", -1, 0, 0, s);
      continue;
    }
    SelectObject(m, u->f[YG__BOX_T_NOTICE]);
    for (k = 0; k < 2; ++k) {
      RECT r;
      r.left = r.top = r.bottom = 0;
      r.right = 4000;
      DrawTextW(m, u->notice_text[k], -1, &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
      wide[k] = r.right;
    }
    DeleteDC(m);
    yg__box_notice_lay(s, (int)(1280 * s), wide[0], wide[1], 0, &u->N);
    if (!yg__start_dib(u->N.w, u->N.h, &dc, &bmp, &old, &bits)) {
      box_fail("notice dib", -1, 0, 0, s);
      continue;
    }
    yg__box_notice_draw(u, dc, bits);
    for (y = 0; y < u->N.h; ++y)
      for (x = 0; x < u->N.w; ++x) {
        unsigned a = (unsigned)(bits[y * u->N.w + x] >> 24);
        if (a == 255) ++solid;
        else if (a == 242) ++pill;
        else if (a == 0) ++clear;
      }
    printf("notice %.2f | %dx%d | solid %d, 95%% %d, clear %d\n", s, u->N.w, u->N.h, solid, pill, clear);
    if (!solid || !pill || !clear || u->N.h != 2 * u->N.pill_h + u->N.gap)
      box_fail("notice pixels", -1, u->N.w, u->N.h, s);
    if (s == 1.f) {
      char pa[600];
      snprintf(pa, sizeof pa, "%s\\notice-100.bmp", dir);
      if (!save_bmp(pa, bits, u->N.w, u->N.h)) ++failures;
    }
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
  }
}

int main(int argc, char **argv) {
  static const float scales[] = {1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.25f, 2.5f, 3.0f};
  static const char *const names[] = {"Melee Unlocked", NULL, "Orb Duel", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW"};
  const char *dir = argc > 1 ? argv[1] : ".";
  unsigned si, ni;
  int needs;
  CreateDirectoryA(dir, NULL); /* the pictures' folder; an existing one is fine */
  /* The main pill's right edge is the text column's (yg__start_ui_build), so the check that matters is
     the other pill's left edge against the column's left edge. */
  printf("window name scale | WxH (title h, body h) | main pill w, other pill w, spare left of it\n");
  for (needs = 0; needs <= 1; ++needs) {
    const char *popup = needs ? "needs" : "online";
    for (ni = 0; ni < sizeof names / sizeof *names; ++ni)
      for (si = 0; si < sizeof scales / sizeof *scales; ++si) {
        float s = scales[si];
        yg__start_win w;
        yg__start_ui a;
        char pa[600];
        int save = ni == 0 && (s == 1.0f || s == 1.5f || s == 2.0f), x0, main_l, main_r, later_l, ok;
        if (!yg__start_compose(YG__START_TEXT_MISSING, 0, names[ni], needs, 1, &w)) {
          fail("compose", popup, names[ni], s);
          continue;
        }
        snprintf(pa, sizeof pa, "%s\\popup-%s-%d.bmp", dir, popup, (int)(s * 100 + .5f));
        if (!render(&w, s, save ? pa : NULL, &a)) {
          fail("draw", popup, names[ni], s);
          continue;
        }
        /* The pills without their focus-ring margin, and the text column they must stay in. */
        x0 = a.side + (int)(20 * s + .5f);
        main_l = a.main.left + a.ring;
        main_r = a.main.right - a.ring;
        later_l = w.later_label ? a.later.left + a.ring : main_l;
        printf("%-6s %-14.14s %.2f | %dx%d (%ld, %ld) | %d, %d, %d\n", popup, names[ni] ? names[ni] : "(none)", s,
               a.cw, a.ch, (long)(a.title.bottom - a.title.top), (long)(a.body.bottom - a.body.top), main_r - main_l,
               w.later_label ? (int)(a.later.right - a.later.left) - 2 * a.ring : 0, later_l - x0);
        if (main_r > a.cw || main_l < x0) fail("the main pill leaves the window's text column", popup, names[ni], s);
        if (later_l < x0) fail("the buttons leave the text column", popup, names[ni], s);
        if (w.later_label && a.later.right - a.ring > main_l)
          fail("the other pill overlaps the main pill", popup, names[ni], s);
        {
          /* The panel's name: inside the panel's margins, in the panel's own font. */
          HDC dc = CreateCompatibleDC(NULL);
          int m = (int)(10 * s + .5f), lw = 0;
          ok = dc != NULL;
          if (ok) {
            yg__start_measure(dc, a.f_brand, "YouGame", 0, &lw);
            ok = lw <= a.side - 2 * m;
          }
          if (dc) DeleteDC(dc);
          if (!ok) fail("panel name wider than the panel", popup, names[ni], s);
        }
        yg__start_ui_free(&a);
      }
  }
  box_render_tests(dir);
  printf(failures ? "%d check(s) failed\n" : "all checks passed\n", failures);
  return failures ? 1 : 0;
}
