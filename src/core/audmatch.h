/* Pure audio track matching/merging helpers (webOS sourceInfo + Matroska head).
   Handles cases where webOS omits unsupported audio tracks (DTS, TrueHD, Opus,
   FLAC, Vorbis, PCM) so the remaining TV tracks still get their language/codec
   backfilled and the omitted MKV tracks are tracked via matchedMask. */
#ifndef SB_AUDMATCH_H
#define SB_AUDMATCH_H
#include "core/video.h"
#include "core/mkvsubs.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>

#define AUD_MAX 32

enum {
  AUD_FAM_UNK = 0,
  AUD_FAM_AC3,
  AUD_FAM_EAC3,
  AUD_FAM_DTS,
  AUD_FAM_TRUEHD,
  AUD_FAM_AAC,
  AUD_FAM_OPUS,
  AUD_FAM_FLAC,
  AUD_FAM_VORBIS,
  AUD_FAM_PCM,
  AUD_FAM_MP3,
  AUD_FAM_MP2,
  AUD_FAM_AC4
};

static inline int aud_codec_family(const char *codec) {
  if (!codec || !*codec) return AUD_FAM_UNK;
  char c[48];
  size_t i = 0;
  const char *s = codec;
  if (!strncasecmp(s, "A_", 2)) s += 2;
  for (; s[i] && i + 1 < sizeof c; i++) c[i] = (char)tolower((unsigned char)s[i]);
  c[i] = 0;
  if (strstr(c, "eac3") || strstr(c, "e-ac-3") || strstr(c, "e-ac3") || strstr(c, "ec-3") || strstr(c, "ec3") || strstr(c, "ddp") || strstr(c, "dd+")) return AUD_FAM_EAC3;
  if (strstr(c, "ac3") || strstr(c, "ac-3")) return AUD_FAM_AC3;
  if (strstr(c, "ac4") || strstr(c, "ac-4")) return AUD_FAM_AC4;
  if (strstr(c, "truehd") || strstr(c, "mlp")) return AUD_FAM_TRUEHD;
  if (strstr(c, "dts")) return AUD_FAM_DTS;
  if (strstr(c, "aac") || strstr(c, "mp4a")) return AUD_FAM_AAC;
  if (strstr(c, "opus")) return AUD_FAM_OPUS;
  if (strstr(c, "flac")) return AUD_FAM_FLAC;
  if (strstr(c, "vorbis")) return AUD_FAM_VORBIS;
  if (strstr(c, "pcm") || strstr(c, "lpcm")) return AUD_FAM_PCM;
  if (strstr(c, "l3") || strstr(c, "mp3")) return AUD_FAM_MP3;
  if (strstr(c, "l2") || strstr(c, "mp2")) return AUD_FAM_MP2;
  return AUD_FAM_UNK;
}

static inline int aud_is_commentary(const char *name) {
  if (!name || !*name) return 0;
  return strcasestr(name, "comment") != NULL ||
         strcasestr(name, "director") != NULL ||
         strcasestr(name, "komment") != NULL ||
         strcasestr(name, "descrip") != NULL ||
         strcasestr(name, "audio desc") != NULL ||
         strstr(name, "\xd0\xba\xd0\xbe\xd0\xbc\xd0\xbc\xd0\xb5\xd0\xbd\xd1\x82") != NULL;
}

static inline int aud_lang_known(const char *lang) {
  return lang && *lang && strcasecmp(lang, "und") != 0 && strcasecmp(lang, "(null)") != 0 &&
         strcasecmp(lang, "null") != 0 && strcasecmp(lang, "unknown") != 0;
}

static inline void aud_backfill_one(VidTrack *t, const MkvAudio *a) {
  if (!t->codec[0] && a->codec[0]) {
    snprintf(t->codec, sizeof t->codec, "%s", a->codec);
    if (!t->channels && a->channels > 0) t->channels = a->channels;
  } else if (!t->channels && a->channels > 0) {
    t->channels = a->channels;
  }
  if (!aud_lang_known(t->lang) && aud_lang_known(a->lang)) {
    snprintf(t->lang, sizeof t->lang, "%s", a->lang);
  }
  if (!t->name[0] && t->codec[0]) {
    const char *s = t->codec;
    if (!strncasecmp(s, "A_", 2)) s += 2;
    char up[24];
    size_t k = 0;
    for (; s[k] && k + 1 < sizeof up; k++) up[k] = (char)toupper((unsigned char)s[k]);
    up[k] = 0;
    int ch = t->channels;
    snprintf(t->name, sizeof t->name, "%s%s", up,
             ch == 8 ? " 7.1" : ch == 6 ? " 5.1" : ch == 2 ? " 2.0" : ch == 1 ? " 1.0" : "");
  }
}

static inline int aud_pair_compat(const VidTrack *tv, const MkvAudio *mk,
                                  int (*lang_eq)(const char *, const char *),
                                  int requireCodecMatch) {
  int tf = aud_codec_family(tv->codec), mf = aud_codec_family(mk->codec);
  if (tf != AUD_FAM_UNK && mf != AUD_FAM_UNK && tf != mf) return 0;
  if (requireCodecMatch && (tf == AUD_FAM_UNK || mf == AUD_FAM_UNK)) {
    /* Allow unknown codec if at least one side omits codec */
  }
  if (aud_lang_known(tv->lang) && aud_lang_known(mk->lang) && lang_eq && !lang_eq(tv->lang, mk->lang))
    return 0;
  return 1;
}

/* Matches TV tracks (ts[0..n-1]) against container tracks (ma[0..m-1]).
   Fills tvToMkv[i] with the matched MKV index (or -1), sets bits in *matchedMask
   for every matched MKV track j < 32, and backfills missing codec/channels/lang. */
static inline void aud_merge_mkv(VidTrack *ts, int n, const MkvAudio *ma, int m,
                                 int (*is_bad)(const MkvAudio *),
                                 int (*lang_eq)(const char *, const char *),
                                 int *tvToMkv, uint32_t *matchedMask) {
  if (tvToMkv) for (int i = 0; i < n; i++) tvToMkv[i] = -1;
  if (matchedMask) *matchedMask = 0;
  if (!ts || n <= 0 || !ma || m <= 0) return;

  int map[AUD_MAX];
  int nn = n < AUD_MAX ? n : AUD_MAX;
  for (int i = 0; i < nn; i++) map[i] = -1;

  if (m == n) {
    for (int i = 0; i < nn; i++) map[i] = i;
  } else if (m > n) {
    /* Strategy 1: if the count of playable MKV tracks equals n and all match in order, use that exact mapping. */
    int cand[AUD_MAX], nc = 0;
    if (is_bad) {
      for (int j = 0; j < m && nc < AUD_MAX; j++) if (!is_bad(&ma[j])) cand[nc++] = j;
    }
    int s1Ok = (is_bad && nc == nn);
    if (s1Ok) {
      for (int i = 0; i < nn; i++) {
        if (!aud_pair_compat(&ts[i], &ma[cand[i]], lang_eq, 1)) { s1Ok = 0; break; }
      }
    }
    if (s1Ok) {
      for (int i = 0; i < nn; i++) map[i] = cand[i];
    } else {
      /* Strategy 2: greedy in-order subsequence matching (codec family + language). */
      int j = 0, matched = 0;
      for (int i = 0; i < nn; i++) {
        int found = -1;
        for (int k = j; k < m; k++) {
          if (aud_pair_compat(&ts[i], &ma[k], lang_eq, 1)) { found = k; break; }
        }
        if (found >= 0) { map[i] = found; j = found + 1; matched++; }
      }
      /* Strategy 3: if any unmatched remain, retry matching by codec family only (ignoring language mismatch). */
      if (matched < nn) {
        int used[AUD_MAX];
        memset(used, 0, sizeof used);
        for (int i = 0; i < nn; i++) if (map[i] >= 0 && map[i] < AUD_MAX) used[map[i]] = 1;
        int last = 0;
        for (int i = 0; i < nn; i++) {
          if (map[i] >= 0) { last = map[i] + 1; continue; }
          int tf = aud_codec_family(ts[i].codec);
          int found = -1;
          for (int k = last; k < m; k++) {
            if (k < AUD_MAX && used[k]) continue;
            int mf = aud_codec_family(ma[k].codec);
            if (tf == AUD_FAM_UNK || mf == AUD_FAM_UNK || tf == mf) { found = k; break; }
          }
          if (found >= 0) {
            map[i] = found;
            if (found < AUD_MAX) used[found] = 1;
            last = found + 1;
          }
        }
      }
    }
  } else {
    /* m < n: greedy in-order match as far as MKV tracks allow */
    int j = 0;
    for (int i = 0; i < nn && j < m; i++) {
      for (int k = j; k < m; k++) {
        if (aud_pair_compat(&ts[i], &ma[k], lang_eq, 1)) { map[i] = k; j = k + 1; break; }
      }
    }
  }

  for (int i = 0; i < nn; i++) {
    int j = map[i];
    if (j >= 0 && j < m) {
      aud_backfill_one(&ts[i], &ma[j]);
      if (tvToMkv) tvToMkv[i] = j;
      if (matchedMask && j < 32) *matchedMask |= (1u << j);
    }
  }
}
#endif
