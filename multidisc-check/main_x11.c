/* Linux (X11) window for "Melee + Brawl check".
 *   cc -O2 main_x11.c -o multidisc-check -lX11
 */
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <stdio.h>
#include "report.h"

int main(int argc, char **argv) {
  char report[REPORT_MAX];
  build_report(argc, argv, report, sizeof report);
  fprintf(stderr, "%s", report);
  Display *d = XOpenDisplay(NULL);
  if (!d) return 1;
  int s = DefaultScreen(d);
  Window w = XCreateSimpleWindow(d, RootWindow(d, s), 0, 0, 960, 600, 0, BlackPixel(d, s), BlackPixel(d, s));
  XStoreName(d, w, "Melee + Brawl check");
  XSelectInput(d, w, ExposureMask | KeyPressMask | StructureNotifyMask);
  Atom close = XInternAtom(d, "WM_DELETE_WINDOW", False);
  XSetWMProtocols(d, w, &close, 1);
  XMapWindow(d, w);
  GC gc = XCreateGC(d, w, 0, NULL);
  XSetForeground(d, gc, WhitePixel(d, s));
  XFontStruct *font = XLoadQueryFont(d, "-*-helvetica-medium-r-*-*-20-*-*-*-*-*-*-*");
  if (!font) font = XLoadQueryFont(d, "fixed");
  if (font) XSetFont(d, gc, font->fid);
  int line = font ? font->ascent + font->descent + 6 : 22;
  for (;;) {
    XEvent e;
    XNextEvent(d, &e);
    if (e.type == Expose && e.xexpose.count == 0) {
      int y = 40;
      for (char *p = report; *p;) {
        char *nl = strchr(p, '\n');
        int n = nl ? (int)(nl - p) : (int)strlen(p);
        XDrawString(d, w, gc, 32, y, p, n);
        y += line;
        p += n + (nl ? 1 : 0);
      }
    } else if (e.type == KeyPress && XLookupKeysym(&e.xkey, 0) == XK_Escape) break;
    else if (e.type == ClientMessage && (Atom)e.xclient.data.l[0] == close) break;
  }
  XCloseDisplay(d);
  return 0;
}
