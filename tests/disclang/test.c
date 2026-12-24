#include "core/disclang.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); fails++; } } while (0)

static void test_langs(void) {
  int n = disclang_count();
  CHECK(n == 35, "expected 35 languages");
  for (int i = 0; i < n; i++) {
    const char *c = disclang_code(i), *nm = disclang_name(i);
    CHECK(c && *c && nm && *nm, "non-empty code and name");
    for (int j = i + 1; j < n; j++) CHECK(strcmp(c, disclang_code(j)) != 0, "unique language codes");
  }
  CHECK(!strcmp(disclang_label("hi"), "Hindi"), "label for hi");
  CHECK(!strcmp(disclang_label("ko"), "Korean"), "label for ko");
  CHECK(!strcmp(disclang_label("zh"), "Chinese"), "label for zh");
  CHECK(!strcmp(disclang_label("xx"), "xx"), "unknown label fallback");
  CHECK(!strcmp(disclang_label(""), ""), "empty label");
  CHECK(!strcmp(disclang_code(-1), ""), "out-of-range code");
  CHECK(!strcmp(disclang_name(999), ""), "out-of-range name");
}

static void test_modes(void) {
  CHECK(disclang_mode_from_catalog("Popular", "https://v3-cinemeta.strem.io/catalog/movie/top") == DL_POPULAR, "Popular -> DL_POPULAR");
  CHECK(disclang_mode_from_catalog("New", "https://v3-cinemeta.strem.io/catalog/movie/top") == DL_NEW, "New -> DL_NEW");
  CHECK(disclang_mode_from_catalog("Releases", "https://v3-cinemeta.strem.io/catalog/movie/year") == DL_NEW, "/year -> DL_NEW");
  CHECK(disclang_mode_from_catalog("Latest", "https://addon.example/catalog/movie/x") == DL_NEW, "Latest -> DL_NEW");
  CHECK(disclang_mode_from_catalog("Featured", "https://v3-cinemeta.strem.io/catalog/movie/imdbRating") == DL_TOP, "Featured -> DL_TOP");
  CHECK(disclang_mode_from_catalog("Top Rated", "https://addon.example/catalog/movie/x") == DL_TOP, "Top Rated -> DL_TOP");
  CHECK(disclang_mode_from_catalog("Catalog", "https://addon.example/catalog/movie/top_rated") == DL_TOP, "top_rated -> DL_TOP");
}

static void test_genres(void) {
  const char *g;
  g = disclang_imdb_genre("Sci-Fi"); CHECK(g && !strcmp(g, "Sci-Fi"), "exact Sci-Fi");
  g = disclang_imdb_genre("Drama"); CHECK(g && !strcmp(g, "Drama"), "exact Drama");
  g = disclang_imdb_genre("Reality-TV"); CHECK(g && !strcmp(g, "Reality-TV"), "exact Reality-TV");
  g = disclang_imdb_genre("action"); CHECK(g && !strcmp(g, "Action"), "case-insensitive action");
  g = disclang_imdb_genre("Science Fiction"); CHECK(g && !strcmp(g, "Sci-Fi"), "alias Science Fiction");
  g = disclang_imdb_genre("Action & Adventure"); CHECK(g && !strcmp(g, "Action"), "alias Action & Adventure");
  g = disclang_imdb_genre("Kids"); CHECK(g && !strcmp(g, "Family"), "alias Kids");
  CHECK(disclang_imdb_genre("2026") == NULL, "year returns NULL");
  CHECK(disclang_imdb_genre("Netflix") == NULL, "unknown returns NULL");
  CHECK(disclang_imdb_genre("") == NULL, "empty returns NULL");
}

static void test_queries(void) {
  char q[4096];
  CHECK(disclang_build_query("movie", DL_POPULAR, "Action", "hi", "2026-12-24", NULL, 48, q, sizeof q), "build movie hi action");
  CHECK(strstr(q, "first:48") != NULL, "first:48");
  CHECK(strstr(q, "anyTitleTypeIds:[\"movie\"]") != NULL, "movie type");
  CHECK(strstr(q, "anyPrimaryLanguages:[\"hi\"]") != NULL, "hi lang");
  CHECK(strstr(q, "allGenreIds:[\"Action\"]") != NULL, "Action genre");
  CHECK(strstr(q, "releaseDateRange:{end:\"2026-12-24\"}") != NULL, "popular date end");
  CHECK(strstr(q, "sort:{sortBy:POPULARITY,sortOrder:ASC}") != NULL, "popular sort");

  CHECK(disclang_build_query("series", DL_TOP, "", "zh", "2026-12-24", NULL, 99, q, sizeof q), "build series zh top");
  CHECK(strstr(q, "first:50") != NULL, "first clamped to 50");
  CHECK(strstr(q, "anyTitleTypeIds:[\"tvSeries\",\"tvMiniSeries\"]") != NULL, "series types");
  CHECK(strstr(q, "anyPrimaryLanguages:[\"zh\",\"cmn\",\"yue\"]") != NULL, "zh multi-code");
  CHECK(strstr(q, "userRatingsConstraint:{aggregateRatingRange:{min:5.0},ratingsCountRange:{min:500}}") != NULL, "top rating constraint");
  CHECK(strstr(q, "sort:{sortBy:USER_RATING,sortOrder:DESC}") != NULL, "top sort");
  CHECK(strstr(q, "genreConstraint") == NULL, "no empty genre");

  CHECK(disclang_build_query("*", DL_NEW, "", "ko", "2025-02-29", NULL, 20, q, sizeof q), "build all ko new leap");
  CHECK(strstr(q, "anyTitleTypeIds:[\"movie\",\"tvSeries\",\"tvMiniSeries\"]") != NULL, "all types");
  CHECK(strstr(q, "start:\"2024-02-28\",end:\"2025-02-29\"") != NULL, "leap clamp 2025-02-29 -> 2024-02-28");

  CHECK(disclang_build_query("*", DL_NEW, "", "ko", "2024-02-29", NULL, 20, q, sizeof q), "build all ko new real leap");
  CHECK(strstr(q, "start:\"2023-02-28\",end:\"2024-02-29\"") != NULL, "leap clamp 2024-02-29 -> 2023-02-28");

  CHECK(disclang_build_query("movie", DL_NEW, "2025", "ta", "2026-12-24", NULL, 48, q, sizeof q), "build year 2025");
  CHECK(strstr(q, "start:\"2025-01-01\",end:\"2025-12-31\"") != NULL, "past year full range");
  CHECK(strstr(q, "genreConstraint") == NULL, "year not emitted as genre");

  CHECK(disclang_build_query("movie", DL_NEW, "2026", "ta", "2026-12-24", NULL, 48, q, sizeof q), "build year 2026");
  CHECK(strstr(q, "start:\"2026-01-01\",end:\"2026-12-24\"") != NULL, "current year clamped to today");

  CHECK(disclang_build_query("movie", DL_POPULAR, "", "en", "2026-12-24", "abc+123/xyz==_-", 10, q, sizeof q), "valid cursor");
  CHECK(strstr(q, ",after:\"abc+123/xyz==_-\"") != NULL, "valid cursor emitted");

  CHECK(disclang_build_query("movie", DL_POPULAR, "", "en", "2026-12-24", "bad\"cursor{x}", 10, q, sizeof q), "invalid cursor ignored");
  CHECK(strstr(q, "after:") == NULL, "invalid cursor omitted");

  CHECK(!disclang_build_query("movie", DL_POPULAR, "", "BAD", "2026-12-24", NULL, 10, q, sizeof q), "bad lang rejected");
  CHECK(!disclang_build_query("movie", DL_POPULAR, "", "hi", "2026-12-24", NULL, 10, q, 64), "tiny buffer rejected");
}

static void test_parse(void) {
  const char *json =
    "{\"data\":{\"advancedTitleSearch\":{"
      "\"pageInfo\":{\"hasNextPage\":true,\"endCursor\":\"CUR_123==\"},"
      "\"edges\":["
        "{\"node\":{\"title\":{\"id\":\"tt1234567\",\"titleText\":{\"text\":\"Film One\"},\"titleType\":{\"id\":\"movie\"},\"releaseYear\":{\"year\":2025},\"runtime\":{\"seconds\":7500},\"ratingsSummary\":{\"aggregateRating\":8.2},\"primaryImage\":{\"url\":\"https://m.media-amazon.com/images/M/abc._V1_.jpg\"},\"plot\":{\"plotText\":{\"plainText\":\"A test plot.\"}}}}},"
        "{\"node\":{\"title\":{\"id\":\"tt7654321\",\"titleText\":{\"text\":\"Show Two\"},\"titleType\":{\"id\":\"tvSeries\"},\"releaseYear\":{\"year\":2026},\"runtime\":null,\"ratingsSummary\":{\"aggregateRating\":null},\"primaryImage\":null,\"plot\":null}}},"
        "{\"node\":{\"title\":{\"id\":\"tt9999999\",\"titleText\":{\"text\":\"Mini Three\"},\"titleType\":{\"id\":\"tvMiniSeries\"},\"releaseYear\":{\"year\":2024},\"runtime\":{\"seconds\":3600},\"ratingsSummary\":{\"aggregateRating\":7.0},\"primaryImage\":{\"url\":\"https://example.com/poster.png\"},\"plot\":{\"plotText\":{\"plainText\":\"Mini plot.\"}}}}},"
        "{\"node\":{\"title\":{\"id\":\"badid\",\"titleText\":{\"text\":\"Skip Me\"}}}}"
      "]"
    "}}}";
  cJSON *root = cJSON_Parse(json);
  CHECK(root != NULL, "fixture parsed");
  int more = 0;
  char cur[128];
  ItemList *l = disclang_parse_response(root, &more, cur, sizeof cur);
  cJSON_Delete(root);
  CHECK(l != NULL, "list allocated");
  CHECK(more == 1, "hasNextPage");
  CHECK(!strcmp(cur, "CUR_123=="), "endCursor");
  CHECK(l->n == 3 && l->total == 3, "3 valid items");

  CHECK(!strcmp(l->items[0].id, "tt1234567"), "item 0 id");
  CHECK(!strcmp(l->items[0].type, "movie"), "item 0 type");
  CHECK(!strcmp(l->items[0].name, "Film One"), "item 0 name");
  CHECK(!strcmp(l->items[0].poster, "https://m.media-amazon.com/images/M/abc._V1_QL75_UX300_.jpg"), "item 0 resized poster");
  CHECK(!strcmp(l->items[0].metaLine, "2025   125 min   IMDb 8.2"), "item 0 metaLine");
  CHECK(!strcmp(l->items[0].description, "A test plot."), "item 0 plot");

  CHECK(!strcmp(l->items[1].id, "tt7654321"), "item 1 id");
  CHECK(!strcmp(l->items[1].type, "series"), "item 1 tvSeries -> series");
  CHECK(!strcmp(l->items[1].poster, "https://images.metahub.space/poster/medium/tt7654321/img"), "item 1 metahub fallback");
  CHECK(!strcmp(l->items[1].metaLine, "2026"), "item 1 year-only metaLine");

  CHECK(!strcmp(l->items[2].type, "series"), "item 2 tvMiniSeries -> series");
  CHECK(!strcmp(l->items[2].poster, "https://example.com/poster.png"), "item 2 non-amazon poster kept");
  CHECK(!strcmp(l->items[2].metaLine, "2024   60 min   IMDb 7.0"), "item 2 metaLine");

  free(l->items);
  free(l);
}

int main(void) {
  test_langs();
  test_modes();
  test_genres();
  test_queries();
  test_parse();
  if (fails) { fprintf(stderr, "disclang: %d failure(s)\n", fails); return 1; }
  printf("disclang: ok\n");
  return 0;
}
