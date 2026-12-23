#ifndef SB_TEST_FAKE_SDL_H
#define SB_TEST_FAKE_SDL_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
typedef uint32_t Uint32;
typedef struct SDL_Window SDL_Window;
typedef struct { int unused; } SDL_KeyboardEvent;
typedef struct { int type; } SDL_Event;
static inline char *SDL_GetBasePath(void) { const char *b = getenv("HPROXY_LIB_DIR"); return strdup(b ? b : "."); }
static inline void SDL_free(void *p) { free(p); }
static inline void SDL_Delay(unsigned ms) { usleep(ms * 1000); }
static inline Uint32 SDL_GetTicks(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (Uint32)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}
#endif
