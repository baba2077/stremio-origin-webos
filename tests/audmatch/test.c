/* TV track list against the file's own tracks (core/audmatch.h): webOS 25 leaves DTS / TrueHD / Opus / FLAC tracks
   out of sourceInfo, so the counts differ; the remaining tracks must still get the right language, and the omitted
   ones must show up as unmatched (matchedMask) so the player can offer and convert them */
#include "core/audmatch.h"
#include <stdio.h>
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static const char *canon(const char *c) { if (!strcasecmp(c, "en") || !strcasecmp(c, "eng") || !strncasecmp(c, "en-", 3)) return "eng"; if (!strcasecmp(c, "es") || !strcasecmp(c, "spa")) return "spa"; if (!strcasecmp(c, "fr") || !strcasecmp(c, "fre") || !strcasecmp(c, "fra")) return "fre"; return c; }
static int leq(const char *a, const char *b) { return !strcasecmp(canon(a), canon(b)); }
static int bad_dts_thd(const MkvAudio *a) { int f = aud_codec_family(a->codec); return f == AUD_FAM_DTS || f == AUD_FAM_TRUEHD; }
static VidTrack tv(const char *lang, const char *codec, int ch, int idx) { VidTrack t; memset(&t, 0, sizeof t); snprintf(t.lang, sizeof t.lang, "%s", lang); snprintf(t.codec, sizeof t.codec, "%s", codec); t.channels = ch; t.idx = idx; return t; }
static MkvAudio mk(int n, const char *lang, const char *codec, int ch, const char *name) { MkvAudio a; memset(&a, 0, sizeof a); a.n = n; snprintf(a.lang, sizeof a.lang, "%s", lang); snprintf(a.codec, sizeof a.codec, "%s", codec); a.channels = ch; snprintf(a.name, sizeof a.name, "%s", name); return a; }
int main(void) {
  int map[AUD_MAX]; uint32_t mask;
  { /* same counts: 1:1, languages filled where the TV said nothing */
    VidTrack t[2] = { tv("", "", 0, 0), tv("", "ac3", 6, 1) }; MkvAudio a[2] = { mk(0, "eng", "A_EAC3", 6, ""), mk(1, "spa", "A_AC3", 6, "") };
    aud_merge_mkv(t, 2, a, 2, bad_dts_thd, leq, map, &mask);
    CHECK(!strcmp(t[0].lang, "eng") && !strcmp(t[0].codec, "A_EAC3") && t[0].channels == 6, "backfill %s %s %d", t[0].lang, t[0].codec, t[0].channels);
    CHECK(map[0] == 0 && map[1] == 1 && mask == 3u, "map %d %d mask %u", map[0], map[1], mask); }
  { /* English TrueHD omitted by the TV: 4 in the file, 3 listed */
    VidTrack t[3] = { tv("eng", "ac3", 6, 0), tv("fre", "ac3", 6, 1), tv("eng", "ac3", 2, 2) };
    MkvAudio a[4] = { mk(0, "eng", "A_TRUEHD", 8, "English Atmos"), mk(1, "eng", "A_AC3", 6, ""), mk(2, "fre", "A_AC3", 6, ""), mk(3, "eng", "A_AC3", 2, "Commentary") };
    aud_merge_mkv(t, 3, a, 4, bad_dts_thd, leq, map, &mask);
    CHECK(map[0] == 1 && map[1] == 2 && map[2] == 3, "map %d %d %d", map[0], map[1], map[2]); CHECK(!(mask & 1u), "TrueHD must stay unmatched: %u", mask);
    CHECK(!strcmp(t[2].name, "AC3 2.0") || t[2].name[0], "name filled"); }
  { /* English Opus and FLAC omitted, only a foreign AC3 listed (the reported bug: no English in the list at all) */
    VidTrack t[1] = { tv("", "ac3", 6, 0) };
    MkvAudio a[3] = { mk(0, "eng", "A_OPUS", 6, ""), mk(1, "eng", "A_FLAC", 2, ""), mk(2, "spa", "A_AC3", 6, "Latino") };
    aud_merge_mkv(t, 1, a, 3, bad_dts_thd, leq, map, &mask);
    CHECK(map[0] == 2 && !strcmp(t[0].lang, "spa"), "foreign matched to %d (%s)", map[0], t[0].lang);
    CHECK(mask == 4u, "English Opus/FLAC must stay unmatched: %u", mask); }
  { /* English DTS omitted, TV lists two with no language at all */
    VidTrack t[2] = { tv("", "eac3", 6, 0), tv("", "aac", 2, 1) };
    MkvAudio a[3] = { mk(0, "eng", "A_DTS", 6, ""), mk(1, "ger", "A_EAC3", 6, ""), mk(2, "jpn", "A_AAC", 2, "") };
    aud_merge_mkv(t, 2, a, 3, bad_dts_thd, leq, map, &mask);
    CHECK(map[0] == 1 && map[1] == 2 && !strcmp(t[0].lang, "ger") && !strcmp(t[1].lang, "jpn"), "map %d %d %s %s", map[0], map[1], t[0].lang, t[1].lang); CHECK(mask == 6u, "mask %u", mask); }
  { /* the TV lists more than the head shows (m < n): in order as far as possible */
    VidTrack t[3] = { tv("eng", "ac3", 6, 0), tv("eng", "aac", 2, 1), tv("fre", "ac3", 6, 2) }; MkvAudio a[1] = { mk(0, "eng", "A_AAC", 2, "") };
    aud_merge_mkv(t, 3, a, 1, bad_dts_thd, leq, map, &mask); CHECK(map[0] == -1 && map[1] == 0 && map[2] == -1 && mask == 1u, "m<n %d %d %d", map[0], map[1], map[2]); }
  { /* nothing from the file: nothing changes */
    VidTrack t[1] = { tv("eng", "ac3", 6, 0) }; aud_merge_mkv(t, 1, NULL, 0, bad_dts_thd, leq, map, &mask); CHECK(map[0] == -1 && mask == 0, "empty"); }
  CHECK(aud_codec_family("A_TRUEHD") == AUD_FAM_TRUEHD && aud_codec_family("eac3") == AUD_FAM_EAC3 && aud_codec_family("AC3") == AUD_FAM_AC3 && aud_codec_family("A_DTS/MA") == AUD_FAM_DTS && aud_codec_family("A_PCM/INT/LIT") == AUD_FAM_PCM && aud_codec_family("A_OPUS") == AUD_FAM_OPUS, "families");
  CHECK(aud_is_commentary("Director's Commentary") && aud_is_commentary("Audio Description") && !aud_is_commentary("English Atmos"), "commentary");
  CHECK(!aud_lang_known("und") && !aud_lang_known("(null)") && aud_lang_known("eng"), "known langs");
  printf("audmatch: %s\n", fails ? "FAILED" : "all passed"); return fails ? 1 : 0;
}
