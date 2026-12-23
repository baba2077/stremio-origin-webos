/* Pure parser for webOS com.webos.media sourceInfo events (cJSON-based).
   Handles both compact and pretty-printed JSON, programInfo[*].audioTrackInfo
   and top-level audioTrackInfo, partial updates (never wipes existing arrays
   when the matching key is absent), arbitrary whitespace, and up to 32 audio /
   48 subtitle tracks. Keep t->idx as the 0-based position in audioTrackInfo,
   since com.webos.media/selectTrack (type: "audio") expects that index. */
#ifndef SB_WEBOS_SRCINFO_H
#define SB_WEBOS_SRCINFO_H
#include "core/video.h"
#include "cJSON.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define WEBOS_MAX_AUD 32
#define WEBOS_MAX_TXT 48

static inline int wosi_unknown(const char *s) {
  return !s || !*s || !strcasecmp(s, "(null)") || !strcasecmp(s, "null") ||
         !strcasecmp(s, "none") || !strcasecmp(s, "unknown") || !strcasecmp(s, "und");
}

static inline const char *wosi_first_str(const cJSON *obj, const char *const *keys, int nkeys) {
  if (!cJSON_IsObject(obj)) return NULL;
  for (int i = 0; i < nkeys; i++) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, keys[i]);
    if (cJSON_IsString(v) && v->valuestring && *v->valuestring) return v->valuestring;
  }
  return NULL;
}

static inline int wosi_parse_channels(const cJSON *obj) {
  static const char *const CK[] = { "channels", "channel", "numChannels", "channelCount", "numOfChannels" };
  if (!cJSON_IsObject(obj)) return 0;
  for (int i = 0; i < 5; i++) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, CK[i]);
    if (!v) continue;
    if (cJSON_IsNumber(v) && v->valuedouble > 0) return (int)v->valuedouble;
    if (cJSON_IsString(v) && v->valuestring && *v->valuestring) {
      const char *s = v->valuestring;
      if (strstr(s, "7.1")) return 8;
      if (strstr(s, "5.1")) return 6;
      if (strstr(s, "2.1")) return 3;
      if (strstr(s, "2.0")) return 2;
      if (strstr(s, "1.0")) return 1;
      int n = atoi(s);
      if (n > 0) return n;
    }
  }
  return 0;
}

static inline int wosi_int_field(const cJSON *obj, const char *const *keys, int nkeys, int *out) {
  if (!cJSON_IsObject(obj)) return 0;
  for (int i = 0; i < nkeys; i++) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, keys[i]);
    if (cJSON_IsNumber(v)) { *out = (int)v->valuedouble; return 1; }
  }
  return 0;
}

static inline const cJSON *wosi_find_arr(const cJSON *si, const char *key, const cJSON **ownerOut) {
  if (!cJSON_IsObject(si)) return NULL;
  const cJSON *pi = cJSON_GetObjectItemCaseSensitive(si, "programInfo");
  if (cJSON_IsArray(pi)) {
    const cJSON *prog;
    cJSON_ArrayForEach(prog, pi) {
      const cJSON *a = cJSON_GetObjectItemCaseSensitive(prog, key);
      if (cJSON_IsArray(a)) {
        if (ownerOut) *ownerOut = prog;
        return a;
      }
    }
  }
  const cJSON *a = cJSON_GetObjectItemCaseSensitive(si, key);
  if (cJSON_IsArray(a)) {
    if (ownerOut) *ownerOut = si;
    return a;
  }
  return NULL;
}

/* Returns bitmask: 1 = audioTrackInfo array found (aud/naud replaced),
   2 = subtitleTrackInfo array found (txt/ntxt replaced). */
static inline int webos_parse_source_info(const char *json,
                                          VidTrack *aud, int maxAud, int *naud,
                                          VidTrack *txt, int maxTxt, int *ntxt,
                                          int *curAud) {
  if (!json || !*json) return 0;
  cJSON *root = cJSON_Parse(json);
  if (!root) return 0;
  const cJSON *si = cJSON_GetObjectItemCaseSensitive(root, "sourceInfo");
  if (!cJSON_IsObject(si)) si = root;

  int mask = 0;
  const cJSON *audOwner = NULL;
  const cJSON *aa = wosi_find_arr(si, "audioTrackInfo", &audOwner);
  if (aa && aud && naud && maxAud > 0) {
    static const char *const LK[] = { "language", "lang", "languageCode" };
    static const char *const CK[] = { "codec", "audioCodec", "encoding" };
    static const char *const IK[] = { "immersive", "immersiveType" };
    static const char *const TK[] = { "title", "name", "description", "label" };
    int n = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, aa) {
      if (n >= maxAud || !cJSON_IsObject(item)) continue;
      VidTrack *t = &aud[n];
      memset(t, 0, sizeof *t);
      const char *lang = wosi_first_str(item, LK, 3);
      if (lang && !wosi_unknown(lang)) snprintf(t->lang, sizeof t->lang, "%s", lang);
      const char *codec = wosi_first_str(item, CK, 3);
      if (codec && !wosi_unknown(codec)) snprintf(t->codec, sizeof t->codec, "%s", codec);
      const char *imm = wosi_first_str(item, IK, 2);
      int ch = wosi_parse_channels(item);
      t->channels = ch > 0 ? ch : 0;
      const char *title = wosi_first_str(item, TK, 4);
      if (title && (wosi_unknown(title) || !strcasecmp(title, "main"))) title = NULL;
      int atmos = imm && !strcasecmp(imm, "ATMOS");
      if (t->codec[0]) {
        const char *cs = ch == 6 ? " 5.1" : ch == 8 ? " 7.1" : ch == 2 ? " 2.0" : ch == 1 ? " 1.0" : "";
        snprintf(t->name, sizeof t->name, "%s%s%s", t->codec, cs, atmos ? " Atmos" : "");
        if (title && strcasecmp(title, t->codec) && (!t->lang[0] || strcasecmp(title, t->lang)) &&
            !strcasestr(t->name, title)) {
          size_t l = strlen(t->name);
          if (l + 4 < sizeof t->name) snprintf(t->name + l, sizeof t->name - l, " \xc2\xb7 %s", title);
        }
      } else if (title) {
        snprintf(t->name, sizeof t->name, "%s", title);
      } else if (atmos) {
        snprintf(t->name, sizeof t->name, "Atmos");
      }
      t->idx = n; /* 0-based position in audioTrackInfo for selectTrack */
      n++;
    }
    *naud = n;
    mask |= 1;
    if (curAud) {
      static const char *const SEL[] = { "audioTrackIndex", "selectedAudioTrack" };
      int sel = -1;
      if ((wosi_int_field(audOwner, SEL, 2, &sel) || wosi_int_field(si, SEL, 2, &sel)) &&
          sel >= 0 && sel < n) {
        *curAud = sel;
      }
    }
  }

  const cJSON *sa = wosi_find_arr(si, "subtitleTrackInfo", NULL);
  if (sa && txt && ntxt && maxTxt > 0) {
    static const char *const LK[] = { "language", "lang", "languageCode" };
    int n = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, sa) {
      if (n >= maxTxt || !cJSON_IsObject(item)) continue;
      VidTrack *t = &txt[n];
      memset(t, 0, sizeof *t);
      const char *lang = wosi_first_str(item, LK, 3);
      if (lang && !wosi_unknown(lang)) snprintf(t->lang, sizeof t->lang, "%s", lang);
      const cJSON *tn = cJSON_GetObjectItemCaseSensitive(item, "trackNum");
      t->idx = (cJSON_IsNumber(tn) && tn->valuedouble >= 0) ? (int)tn->valuedouble : n;
      n++;
    }
    *ntxt = n;
    mask |= 2;
  }

  cJSON_Delete(root);
  return mask;
}
#endif
