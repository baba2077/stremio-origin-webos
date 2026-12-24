#include "core/disclang.h"
#include "core/json.h"
#ifndef DISCLANG_TEST
#include "core/net.h"
#endif
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define DL_IMDB_GQL "https://api.graphql.imdb.com/"
#define DL_PAGE_SIZE 48
#define DL_CACHE_SLOTS 4
#define DL_CACHE_TTL_SEC 600.0
#define DL_CACHE_MAX_BYTES (256 * 1024)
#define DL_CURSOR_MAX 1500

typedef struct { const char *code, *name; } LangEntry;

static const LangEntry LANGS[] = {
  { "en", "English" },    { "hi", "Hindi" },      { "es", "Spanish" },    { "ko", "Korean" },
  { "ja", "Japanese" },   { "fr", "French" },     { "de", "German" },     { "it", "Italian" },
  { "pt", "Portuguese" }, { "ta", "Tamil" },      { "te", "Telugu" },     { "ml", "Malayalam" },
  { "kn", "Kannada" },    { "pa", "Punjabi" },    { "bn", "Bengali" },    { "mr", "Marathi" },
  { "ur", "Urdu" },       { "gu", "Gujarati" },   { "zh", "Chinese" },    { "ar", "Arabic" },
  { "tr", "Turkish" },    { "ru", "Russian" },    { "th", "Thai" },       { "id", "Indonesian" },
  { "fa", "Persian" },    { "pl", "Polish" },     { "nl", "Dutch" },      { "sv", "Swedish" },
  { "da", "Danish" },     { "no", "Norwegian" },  { "vi", "Vietnamese" }, { "tl", "Filipino" },
  { "el", "Greek" },      { "he", "Hebrew" },     { "uk", "Ukrainian" },
};
#define NLANGS ((int)(sizeof LANGS / sizeof LANGS[0]))

int disclang_count(void) { return NLANGS; }
const char *disclang_code(int i) { return i >= 0 && i < NLANGS ? LANGS[i].code : ""; }
const char *disclang_name(int i) { return i >= 0 && i < NLANGS ? LANGS[i].name : ""; }
const char *disclang_label(const char *code) {
  if (!code || !*code) return "";
  for (int i = 0; i < NLANGS; i++) if (!strcmp(LANGS[i].code, code)) return LANGS[i].name;
  return code;
}

static int has_ci(const char *hay, const char *needle) {
  if (!hay || !needle || !*needle) return 0;
  size_t nl = strlen(needle);
  for (const char *p = hay; *p; p++) if (!strncasecmp(p, needle, nl)) return 1;
  return 0;
}

int disclang_mode_from_catalog(const char *title, const char *path) {
  if (has_ci(path, "imdbRating") || has_ci(path, "top_rated") ||
      has_ci(title, "top rated") || has_ci(title, "featured") || has_ci(title, "best"))
    return DL_TOP;
  if (has_ci(path, "/year") || has_ci(title, "new") ||
      has_ci(title, "latest") || has_ci(title, "recent") || has_ci(title, "year"))
    return DL_NEW;
  return DL_POPULAR;
}

static int parse_year(const char *s) {
  if (!s || strlen(s) != 4) return 0;
  for (int i = 0; i < 4; i++) if (!isdigit((unsigned char)s[i])) return 0;
  int y = atoi(s);
  return y >= 1890 && y <= 2100 ? y : 0;
}

const char *disclang_imdb_genre(const char *genre) {
  static const char *const EXACT[] = {
    "Action", "Adventure", "Animation", "Biography", "Comedy", "Crime",
    "Documentary", "Drama", "Family", "Fantasy", "Film-Noir", "Game-Show",
    "History", "Horror", "Music", "Musical", "Mystery", "News",
    "Reality-TV", "Romance", "Sci-Fi", "Short", "Sport", "Talk-Show",
    "Thriller", "War", "Western",
  };
  static const char *const ALIAS[][2] = {
    { "Science Fiction", "Sci-Fi" },
    { "Sci-Fi & Fantasy", "Sci-Fi" },
    { "Action & Adventure", "Action" },
    { "War & Politics", "War" },
    { "Kids", "Family" },
    { "Soap", "Drama" },
    { "Reality", "Reality-TV" },
    { "Talk", "Talk-Show" },
  };
  if (!genre || !*genre || parse_year(genre)) return NULL;
  for (size_t i = 0; i < sizeof EXACT / sizeof EXACT[0]; i++)
    if (!strcasecmp(genre, EXACT[i])) return EXACT[i];
  for (size_t i = 0; i < sizeof ALIAS / sizeof ALIAS[0]; i++)
    if (!strcasecmp(genre, ALIAS[i][0])) return ALIAS[i][1];
  return NULL;
}

static int valid_lang_code(const char *s) {
  if (!s) return 0;
  size_t n = strlen(s);
  if (n < 2 || n > 3) return 0;
  for (size_t i = 0; i < n; i++) if (s[i] < 'a' || s[i] > 'z') return 0;
  return 1;
}

static int valid_ymd(const char *s) {
  if (!s || strlen(s) != 10) return 0;
  return isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]) &&
         isdigit((unsigned char)s[2]) && isdigit((unsigned char)s[3]) &&
         s[4] == '-' && isdigit((unsigned char)s[5]) && isdigit((unsigned char)s[6]) &&
         s[7] == '-' && isdigit((unsigned char)s[8]) && isdigit((unsigned char)s[9]);
}

static int valid_cursor(const char *s) {
  if (!s || !*s) return 0;
  size_t n = strlen(s);
  if (n >= DL_CURSOR_MAX) return 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (!isalnum(c) && c != '+' && c != '/' && c != '=' && c != '_' && c != '-') return 0;
  }
  return 1;
}

static int appendf(char *buf, size_t cap, size_t *pos, const char *fmt, ...) {
  if (*pos >= cap) return 0;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf + *pos, cap - *pos, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= cap - *pos) return 0;
  *pos += (size_t)n;
  return 1;
}

int disclang_build_query(const char *type, int mode, const char *genre,
                         const char *langCode, const char *todayYmd,
                         const char *after, int first,
                         char *out, size_t cap) {
  if (!out || cap == 0 || !valid_lang_code(langCode) || !valid_ymd(todayYmd)) return 0;
  out[0] = 0;
  if (first < 1) first = 1;
  if (first > 50) first = 50;

  const char *types = "[\"movie\",\"tvSeries\",\"tvMiniSeries\"]";
  if (type && !strcmp(type, "movie")) types = "[\"movie\"]";
  else if (type && !strcmp(type, "series")) types = "[\"tvSeries\",\"tvMiniSeries\"]";

  size_t pos = 0;
  if (!appendf(out, cap, &pos, "query{advancedTitleSearch(first:%d", first)) return 0;
  if (valid_cursor(after)) {
    if (!appendf(out, cap, &pos, ",after:\"%s\"", after)) return 0;
  }

  if (!appendf(out, cap, &pos, ",constraints:{titleTypeConstraint:{anyTitleTypeIds:%s}", types)) return 0;
  if (!strcmp(langCode, "zh")) {
    if (!appendf(out, cap, &pos, ",languageConstraint:{anyPrimaryLanguages:[\"zh\",\"cmn\",\"yue\"]}")) return 0;
  } else {
    if (!appendf(out, cap, &pos, ",languageConstraint:{anyPrimaryLanguages:[\"%s\"]}", langCode)) return 0;
  }

  int yr = parse_year(genre);
  if (yr) {
    char start[16], end[16];
    snprintf(start, sizeof start, "%04d-01-01", yr);
    snprintf(end, sizeof end, "%04d-12-31", yr);
    if (strcmp(end, todayYmd) > 0) snprintf(end, sizeof end, "%s", todayYmd);
    if (!appendf(out, cap, &pos, ",releaseDateConstraint:{releaseDateRange:{start:\"%s\",end:\"%s\"}}", start, end)) return 0;
  } else if (mode == DL_NEW) {
    int ty = atoi(todayYmd), tm = atoi(todayYmd + 5), td = atoi(todayYmd + 8);
    if (tm == 2 && td == 29) td = 28;
    char start[16];
    snprintf(start, sizeof start, "%04d-%02d-%02d", ty - 1, tm, td);
    if (!appendf(out, cap, &pos, ",releaseDateConstraint:{releaseDateRange:{start:\"%s\",end:\"%s\"}}", start, todayYmd)) return 0;
  } else {
    if (!appendf(out, cap, &pos, ",releaseDateConstraint:{releaseDateRange:{end:\"%s\"}}", todayYmd)) return 0;
  }

  if (!yr) {
    const char *ig = disclang_imdb_genre(genre);
    if (ig && !appendf(out, cap, &pos, ",genreConstraint:{allGenreIds:[\"%s\"]}", ig)) return 0;
  }

  if (mode == DL_TOP) {
    if (!appendf(out, cap, &pos, ",userRatingsConstraint:{aggregateRatingRange:{min:5.0},ratingsCountRange:{min:500}}")) return 0;
    if (!appendf(out, cap, &pos, "},sort:{sortBy:USER_RATING,sortOrder:DESC}")) return 0;
  } else {
    if (!appendf(out, cap, &pos, "},sort:{sortBy:POPULARITY,sortOrder:ASC}")) return 0;
  }

  if (!appendf(out, cap, &pos,
               "){pageInfo{hasNextPage endCursor} edges{node{title{id titleText{text} titleType{id} releaseYear{year} runtime{seconds} ratingsSummary{aggregateRating} primaryImage{url} plot{plotText{plainText}}}}}}}"))
    return 0;
  return 1;
}

static void copy_str(char *dst, size_t cap, const char *s) {
  if (!cap) return;
  if (!s) { dst[0] = 0; return; }
  size_t n = strlen(s);
  if (n >= cap) n = cap - 1;
  memmove(dst, s, n);
  dst[n] = 0;
}

static int is_imdb(const char *id) { return id && id[0] == 't' && id[1] == 't'; }

ItemList *disclang_parse_response(const cJSON *root, int *hasMore,
                                  char *endCursor, size_t cursorCap) {
  if (hasMore) *hasMore = 0;
  if (endCursor && cursorCap) endCursor[0] = 0;
  ItemList *l = calloc(1, sizeof *l);
  if (!l) return NULL;
  const cJSON *ats = js_obj(js_obj(root, "data"), "advancedTitleSearch");
  const cJSON *pi = js_obj(ats, "pageInfo");
  if (hasMore) *hasMore = js_bool(pi, "hasNextPage", 0);
  if (endCursor && cursorCap) copy_str(endCursor, cursorCap, js_str(pi, "endCursor", ""));
  const cJSON *edges = js_arr(ats, "edges");
  int cap = edges ? cJSON_GetArraySize(edges) : 0;
  l->items = calloc((size_t)(cap ? cap : 1), sizeof(Item));
  if (!l->items) { free(l); return NULL; }
  const cJSON *e;
  cJSON_ArrayForEach(e, edges) {
    const cJSON *t = js_obj(js_obj(e, "node"), "title");
    if (!t) continue;
    const char *id = js_str(t, "id", "");
    const char *name = js_str(js_obj(t, "titleText"), "text", "");
    if (!is_imdb(id) || !*name) continue;
    Item *it = &l->items[l->n++];
    copy_str(it->id, sizeof it->id, id);
    copy_str(it->name, sizeof it->name, name);
    const char *tt = js_str(js_obj(t, "titleType"), "id", "");
    copy_str(it->type, sizeof it->type, !strcmp(tt, "movie") ? "movie" : "series");
    const char *img = js_str(js_obj(t, "primaryImage"), "url", "");
    if (*img) {
      copy_str(it->poster, sizeof it->poster, img);
      char *v = strstr(it->poster, "._V1_.");
      if (v) {
        char ext[16];
        copy_str(ext, sizeof ext, v + 5);
        size_t rem = sizeof it->poster - (size_t)(v - it->poster);
        snprintf(v, rem, "._V1_QL75_UX300_%s", ext);
      }
    } else {
      snprintf(it->poster, sizeof it->poster, "https://images.metahub.space/poster/medium/%s/img", id);
    }
    copy_str(it->description, sizeof it->description, js_str(js_obj(js_obj(t, "plot"), "plotText"), "plainText", ""));
    char yr[16] = "", rt[24] = "", irs[16] = "";
    int y = (int)js_num(js_obj(t, "releaseYear"), "year", 0);
    if (y > 0) snprintf(yr, sizeof yr, "%d", y);
    int sec = (int)js_num(js_obj(t, "runtime"), "seconds", 0);
    if (sec >= 60) snprintf(rt, sizeof rt, "%d min", sec / 60);
    double r = js_num(js_obj(t, "ratingsSummary"), "aggregateRating", 0);
    if (r > 0) snprintf(irs, sizeof irs, "%.1f", r);
    snprintf(it->metaLine, sizeof it->metaLine, "%s%s%s%s%s%s",
             yr, (*yr && (*rt || *irs)) ? "   " : "",
             rt, (*rt && *irs) ? "   " : "",
             *irs ? "IMDb " : "", irs);
  }
  l->total = l->n;
  return l;
}

#ifndef DISCLANG_TEST
typedef struct {
  char key[160];
  char *json;
  size_t len;
  double at;
  unsigned use;
} CacheSlot;

typedef struct {
  DiscLangCb cb;
  void *ud;
  char key[160];
  int cacheable;
} FetchReq;

static CacheSlot dlCache[DL_CACHE_SLOTS];
static unsigned dlUse;

static double mono_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void today_ymd(char out[16]) {
  time_t t = time(NULL) + 86400;
  struct tm tm;
  gmtime_r(&t, &tm);
  snprintf(out, 16, "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

static CacheSlot *cache_find(const char *key) {
  double now = mono_s();
  for (int i = 0; i < DL_CACHE_SLOTS; i++) {
    if (dlCache[i].json && !strcmp(dlCache[i].key, key)) {
      if (now - dlCache[i].at < DL_CACHE_TTL_SEC) {
        dlCache[i].use = ++dlUse;
        return &dlCache[i];
      }
      free(dlCache[i].json);
      dlCache[i].json = NULL;
      dlCache[i].key[0] = 0;
      dlCache[i].len = 0;
      return NULL;
    }
  }
  return NULL;
}

static void cache_store(const char *key, const unsigned char *body, size_t len) {
  if (!key || !*key || !body || !len || len > DL_CACHE_MAX_BYTES) return;
  int slot = 0;
  for (int i = 0; i < DL_CACHE_SLOTS; i++) {
    if (!dlCache[i].json || !strcmp(dlCache[i].key, key)) { slot = i; break; }
    if (dlCache[i].use < dlCache[slot].use) slot = i;
  }
  char *copy = malloc(len + 1);
  if (!copy) return;
  memcpy(copy, body, len);
  copy[len] = 0;
  free(dlCache[slot].json);
  copy_str(dlCache[slot].key, sizeof dlCache[slot].key, key);
  dlCache[slot].json = copy;
  dlCache[slot].len = len;
  dlCache[slot].at = mono_s();
  dlCache[slot].use = ++dlUse;
}

static void on_net(int st, const unsigned char *body, size_t len, void *ud) {
  FetchReq *req = ud;
  if (st == -1) { free(req); return; }
  if (st >= 200 && st < 300 && body && len) {
    cJSON *j = net_json(body);
    int hasMore = 0;
    char cursor[DL_CURSOR_MAX + 64];
    cursor[0] = 0;
    ItemList *l = j ? disclang_parse_response(j, &hasMore, cursor, sizeof cursor) : NULL;
    if (req->cacheable && l && l->n > 0) cache_store(req->key, body, len);
    net_json_free(j);
    if (l) { req->cb(l, hasMore, cursor, req->ud); free(req); return; }
  }
  fprintf(stderr, "[disc] language fetch failed (%d)\n", st);
  req->cb(NULL, 0, "", req->ud);
  free(req);
}

unsigned disclang_fetch(const char *type, int mode, const char *genre,
                        const char *langCode, const char *after,
                        DiscLangCb cb, void *ud) {
  if (!cb || !valid_lang_code(langCode)) return 0;
  const char *ty = type && *type ? type : "*";
  const char *g = genre ? genre : "";
  int firstPage = !after || !*after;
  char key[160];
  snprintf(key, sizeof key, "%s|%d|%s|%s", ty, mode, g, langCode);
  if (firstPage) {
    CacheSlot *c = cache_find(key);
    if (c) {
      cJSON *j = cJSON_Parse(c->json);
      if (j) {
        int hasMore = 0;
        char cursor[DL_CURSOR_MAX + 64];
        cursor[0] = 0;
        ItemList *l = disclang_parse_response(j, &hasMore, cursor, sizeof cursor);
        cJSON_Delete(j);
        if (l) { cb(l, hasMore, cursor, ud); return 0; }
      }
    }
  }
  char today[16];
  today_ymd(today);
  char q[4096];
  if (!disclang_build_query(ty, mode, g, langCode, today, after, DL_PAGE_SIZE, q, sizeof q)) {
    cb(NULL, 0, "", ud);
    return 0;
  }
  cJSON *obj = cJSON_CreateObject();
  if (!obj) { cb(NULL, 0, "", ud); return 0; }
  cJSON_AddStringToObject(obj, "query", q);
  char *body = cJSON_PrintUnformatted(obj);
  cJSON_Delete(obj);
  FetchReq *req = calloc(1, sizeof *req);
  if (!body || !req) { free(body); free(req); cb(NULL, 0, "", ud); return 0; }
  req->cb = cb;
  req->ud = ud;
  req->cacheable = firstPage;
  copy_str(req->key, sizeof req->key, key);
  unsigned id = net_post_hdr_t(DL_IMDB_GQL, body, "application/json",
                               "x-imdb-client-name: imdb-web-next\nUser-Agent: Mozilla/5.0",
                               12000, on_net, req);
  free(body);
  if (!id) { free(req); cb(NULL, 0, "", ud); }
  return id;
}
#endif
