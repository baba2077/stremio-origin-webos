/* Discover language filter backed by IMDb GraphQL (no API key required).
   Queries titles by primary spoken language, type (movie/series/all), sort mode
   (Popular / New / Featured), and genre or release year with cursor paging. */
#ifndef SB_DISCLANG_H
#define SB_DISCLANG_H
#include "core/stremio.h"
#include <stddef.h>

enum { DL_POPULAR = 0, DL_NEW = 1, DL_TOP = 2 };

typedef void (*DiscLangCb)(ItemList *list, int hasMore, const char *endCursor, void *ud);

int         disclang_count(void);
const char *disclang_code(int i);
const char *disclang_name(int i);
const char *disclang_label(const char *code);

int         disclang_mode_from_catalog(const char *title, const char *path);
const char *disclang_imdb_genre(const char *genre);
int         disclang_build_query(const char *type, int mode, const char *genre,
                                 const char *langCode, const char *todayYmd,
                                 const char *after, int first,
                                 char *out, size_t cap);
ItemList   *disclang_parse_response(const cJSON *root, int *hasMore,
                                    char *endCursor, size_t cursorCap);

unsigned    disclang_fetch(const char *type, int mode, const char *genre,
                           const char *langCode, const char *after,
                           DiscLangCb cb, void *ud);

#endif
