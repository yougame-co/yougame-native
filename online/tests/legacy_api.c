/* Loader fixtures advertise an old version with sentinel values beyond its table prefix. */
#include "yougame_online.h"
static void cancel(void) {}
static void hold(int paused) { (void)paused; }
static int next(yg_match_event *ev, void *out) { (void)ev; (void)out; return 17; }
#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif
static void close_host(void *ctx) { (void)ctx; }
static int connects(void *ctx, const char *line, size_t len) { (void)ctx; (void)line; (void)len; return 1; }
EXPORT const yg_host *yougame_online_host(int version) {
  static const yg_host host = {NULL, NULL, NULL, close_host, NULL, connects, NULL};
  return version == (LEGACY_VERSION == 1 ? 1 : 2) ? &host : NULL;
}
EXPORT const yg_match_api *yougame_online_match(int version) {
  static const yg_match_api api = {NULL, cancel, NULL, NULL, NULL, NULL, NULL, next, hold, NULL, NULL};
  return version == LEGACY_VERSION ? &api : NULL;
}
