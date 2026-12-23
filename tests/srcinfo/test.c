/* webOS sourceInfo parsing (platform/webos/srcinfo.h): compact and pretty-printed events, programInfo nesting,
   partial updates that must not wipe the tracks already known, "(null)" / "und" languages, string and numeric
   channel counts, Atmos, more than 16 audio tracks, and the 0-based selectTrack index */
#include "platform/webos/srcinfo.h"
#include <stdio.h>
#include <string.h>
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
int main(void) {
  VidTrack a[WEBOS_MAX_AUD], t[WEBOS_MAX_TXT]; int na = 0, nt = 0, cur = -1, m;
  /* 1. compact, top level */
  m = webos_parse_source_info("{\"sourceInfo\":{\"audioTrackInfo\":[{\"language\":\"spa\",\"codec\":\"AC3\",\"channels\":6},{\"language\":\"eng\",\"codec\":\"EAC3\",\"channels\":\"5.1\",\"immersive\":\"ATMOS\"}],\"subtitleTrackInfo\":[{\"language\":\"eng\",\"trackNum\":3}]}}", a, WEBOS_MAX_AUD, &na, t, WEBOS_MAX_TXT, &nt, &cur);
  CHECK(m == 3, "mask %d", m); CHECK(na == 2, "na %d", na); CHECK(!strcmp(a[1].lang, "eng"), "lang %s", a[1].lang);
  CHECK(a[1].channels == 6, "ch %d", a[1].channels); CHECK(a[1].idx == 1, "idx %d", a[1].idx); CHECK(strstr(a[1].name, "Atmos") != NULL, "name %s", a[1].name);
  CHECK(nt == 1 && t[0].idx == 3, "txt %d %d", nt, t[0].idx);
  /* 2. pretty-printed with CRLF / tabs, nested in programInfo, "(null)" and "und" languages, 7.1 */
  m = webos_parse_source_info("{\r\n\t\"sourceInfo\" : {\r\n\t\t\"programInfo\" : [ {\r\n\t\t\t\"audioTrackInfo\" : [\r\n\t\t\t\t{ \"language\" : \"(null)\", \"codec\" : \"AAC\", \"channels\" : 2 },\r\n\t\t\t\t{ \"language\" : \"und\", \"codec\" : \"TRUEHD\", \"channels\" : \"7.1\" },\r\n\t\t\t\t{ \"language\" : \"eng\", \"codec\" : \"AC3\", \"channels\" : 6, \"title\" : \"English\" }\r\n\t\t\t],\r\n\t\t\t\"audioTrackIndex\" : 2\r\n\t\t} ]\r\n\t}\r\n}", a, WEBOS_MAX_AUD, &na, t, WEBOS_MAX_TXT, &nt, &cur);
  CHECK(m & 1, "mask %d", m); CHECK(na == 3, "na %d", na); CHECK(a[0].lang[0] == 0, "null lang kept: %s", a[0].lang); CHECK(a[1].lang[0] == 0, "und kept: %s", a[1].lang);
  CHECK(a[1].channels == 8, "7.1 -> %d", a[1].channels); CHECK(!strcmp(a[2].lang, "eng"), "eng %s", a[2].lang); CHECK(cur == 2, "cur %d", cur);
  CHECK(nt == 1, "subtitles untouched by an update without them: %d", nt);
  /* 3. a partial update (no track arrays): nothing wiped */
  int before = na; m = webos_parse_source_info("{\"sourceInfo\":{\"container\":\"MKV\",\"duration\":7200000}}", a, WEBOS_MAX_AUD, &na, t, WEBOS_MAX_TXT, &nt, &cur);
  CHECK(m == 0, "mask %d", m); CHECK(na == before && !strcmp(a[2].lang, "eng"), "partial update wiped: %d", na);
  /* 4. garbage: nothing */
  m = webos_parse_source_info("{not json", a, WEBOS_MAX_AUD, &na, t, WEBOS_MAX_TXT, &nt, &cur); CHECK(m == 0 && na == before, "garbage");
  /* 5. 20 audio tracks (the old parser stopped at 16): English is the 19th */
  char big[8192]; size_t L = (size_t)snprintf(big, sizeof big, "{\"sourceInfo\":{\"audioTrackInfo\":[");
  for (int i = 0; i < 20; i++) L += (size_t)snprintf(big + L, sizeof big - L, "%s{\"language\":\"%s\",\"codec\":\"AC3\",\"channels\":6}", i ? "," : "", i == 18 ? "eng" : "fre");
  snprintf(big + L, sizeof big - L, "]}}");
  m = webos_parse_source_info(big, a, WEBOS_MAX_AUD, &na, t, WEBOS_MAX_TXT, &nt, NULL);
  CHECK(na == 20, "na %d", na); CHECK(!strcmp(a[18].lang, "eng") && a[18].idx == 18, "19th %s %d", a[18].lang, a[18].idx);
  /* 6. alternative key names */
  m = webos_parse_source_info("{\"audioTrackInfo\":[{\"languageCode\":\"en\",\"audioCodec\":\"OPUS\",\"channels\":\"2.0\"}]}", a, WEBOS_MAX_AUD, &na, NULL, 0, NULL, NULL);
  CHECK(na == 1 && !strcmp(a[0].lang, "en") && !strcmp(a[0].codec, "OPUS") && a[0].channels == 2, "alt keys %s %s %d", a[0].lang, a[0].codec, a[0].channels);
  printf("srcinfo: %s\n", fails ? "FAILED" : "all passed"); return fails ? 1 : 0;
}
