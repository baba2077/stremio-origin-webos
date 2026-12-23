/* Host unit test for format parsing, blaming, and 4K HDR non-DV TV guards in core/best.c. */
#include "core/best.h"
#include <stdio.h>
#include <string.h>

static char tbuf[4][256]; static int tn;
const char *T(const char *en) { return en; }
const char *T1(const char *en, const char *k, const char *v) {
  char *o = tbuf[tn++ & 3], key[40]; snprintf(key, sizeof key, "{%s}", k); const char *p = strstr(en, key);
  if (!p) snprintf(o, 256, "%s", en); else snprintf(o, 256, "%.*s%s%s", (int)(p - en), en, v, p + strlen(key)); return o;
}
const TvCaps *best_caps(void) { return NULL; }
double best_net_mbps(void) { return 0; }

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
  /* 1. best_fmt_of recognizes HDR10+ variants alongside DV and HEVC 10-bit */
  const char *hyb1 = "Movie.2025.2160p.WEB-DL.DV.HDR10+.HEVC.10bit.DDP5.1";
  const char *hyb2 = "Movie.2025.2160p.BluRay.DoVi.HDR10Plus.x265.10-bit";
  const char *hyb3 = "Movie.2025.2160p.WEB-DL.Dolby Vision.HDR10P.H.265";
  const char *hevc10 = "Movie.2025.2160p.WEB-DL.HDR10.x265.10bit.EAC3";
  int f1 = best_fmt_of(hyb1), f2 = best_fmt_of(hyb2), f3 = best_fmt_of(hyb3), f4 = best_fmt_of(hevc10);
  CHECK((f1 & (FMT_4K | FMT_DV | FMT_HDR | FMT_HEVC10)) == (FMT_4K | FMT_DV | FMT_HDR | FMT_HEVC10), "hyb1 flags=%d", f1);
  CHECK((f2 & (FMT_4K | FMT_DV | FMT_HDR | FMT_HEVC10)) == (FMT_4K | FMT_DV | FMT_HDR | FMT_HEVC10), "hyb2 flags=%d", f2);
  CHECK((f3 & (FMT_4K | FMT_DV | FMT_HDR)) == (FMT_4K | FMT_DV | FMT_HDR), "hyb3 flags=%d", f3);
  CHECK((f4 & (FMT_4K | FMT_HDR | FMT_HEVC10)) == (FMT_4K | FMT_HDR | FMT_HEVC10) && !(f4 & FMT_DV), "hevc10 flags=%d", f4);

  /* 2. best_fmt_blame blames DV (NOT HEVC10 or HDR) on hybrid DV+HDR10+ streams */
  CHECK(best_fmt_blame(hyb1) == FMT_DV, "hyb1 blame=%d (%s)", best_fmt_blame(hyb1), best_fmt_word(best_fmt_blame(hyb1)));
  CHECK(best_fmt_blame(hyb2) == FMT_DV, "hyb2 blame=%d", best_fmt_blame(hyb2));
  CHECK(best_fmt_blame(hyb3) == FMT_DV, "hyb3 blame=%d", best_fmt_blame(hyb3));
  CHECK(best_fmt_blame("Movie.2025.2160p.AV1.DV.HDR10+") == FMT_AV1, "av1 blame=%d", best_fmt_blame("Movie.2025.2160p.AV1.DV.HDR10+"));
  CHECK(best_fmt_blame(hevc10) == FMT_HEVC10, "plain hevc10 blame=%d", best_fmt_blame(hevc10));

  /* 3. best_facts & best_rate on a 4K HDR non-DV TV (LG 65QNED80TUC profile) */
  TvCaps tv = { 2160, 1, 0, 1, 0, 0 };
  Stream s;
  memset(&s, 0, sizeof s);
  snprintf(s.url, sizeof s.url, "https://cdn.example/movie.mkv");
  snprintf(s.name, sizeof s.name, "Addon 4K");
  snprintf(s.title, sizeof s.title, "Movie 2025 2160p WEB-DL DV HDR10+ HEVC 10bit DDP 5.1 18 GB");
  snprintf(s.filename, sizeof s.filename, "Movie.2025.2160p.WEB-DL.DV.HDR10+.HEVC.10bit.DDP5.1.mkv");

  BestRate r;
  CHECK(best_rate(&s, &tv, 100, 120, &r) == 1, "hybrid DV+HDR10+ must be playable on 4K HDR non-DV TV");
  BestFacts ft;
  best_facts(&s, &tv, 100, 120, &ft);
  CHECK(ft.out == 0 && ft.warn[0] == 0, "hybrid out=%d warn=%s", ft.out, ft.warn);
  CHECK(strstr(ft.facts, "HDR10+") != NULL && strstr(ft.facts, "DV") != NULL, "facts=%s", ft.facts);

  /* Also verify best_rate with a pure HDR10 HEVC 10-bit stream */
  Stream s2;
  memset(&s2, 0, sizeof s2);
  snprintf(s2.url, sizeof s2.url, "https://cdn.example/hdr10.mkv");
  snprintf(s2.title, sizeof s2.title, "Movie 2025 2160p WEB-DL HDR10 x265 10bit EAC3 5.1 15 GB");
  CHECK(best_rate(&s2, &tv, 100, 120, &r) == 1, "HDR10 HEVC10 must be playable");
  best_facts(&s2, &tv, 100, 120, &ft);
  CHECK(ft.out == 0 && ft.warn[0] == 0, "hdr10 out=%d warn=%s", ft.out, ft.warn);

  /* Verify DV+HDR10+ only takes -5 (not -30) relative to non-DV HDR10+ */
  Stream s3;
  memset(&s3, 0, sizeof s3);
  snprintf(s3.url, sizeof s3.url, "https://cdn.example/hdr10p.mkv");
  snprintf(s3.title, sizeof s3.title, "Movie 2025 2160p WEB-DL HDR10+ HEVC 10bit DDP 5.1 18 GB");
  BestRate rHyb, rHdr;
  CHECK(best_rate(&s, &tv, 100, 120, &rHyb) == 1 && best_rate(&s3, &tv, 100, 120, &rHdr) == 1, "rate both");
  CHECK(rHdr.sc - rHyb.sc < 10.0 && rHdr.sc - rHyb.sc > 0.0, "expected small DV+HDR penalty, got %.2f", rHdr.sc - rHyb.sc);

  printf("bestfmt: %s\n", fails ? "FAILED" : "all passed");
  return fails ? 1 : 0;
}
