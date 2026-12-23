/* Pure Annex-B Dolby Vision stripping helper for non-DV HDR10/HDR10+ TVs.
   Removes HEVC UNSPEC62 (DV RPU), UNSPEC63 (DV enhancement layer), and any
   non-zero nuh_layer_id NALUs while preserving all base-layer NALUs (VPS/SPS/PPS,
   VCL slices, AUD, and all SEI NALUs including HDR10 Mastering Display / MaxCLL
   and HDR10+ ST 2094-40 T.35 dynamic metadata) verbatim. */
#ifndef SBD_DVSTRIP_H
#define SBD_DVSTRIP_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline const uint8_t *sbd_next_sc(const uint8_t *p, const uint8_t *e, int *len) {
  for (; p + 3 <= e; p++) {
    if (p[0] || p[1]) continue;
    if (p[2] == 1) { *len = 3; return p; }
    if (p + 4 <= e && !p[2] && p[3] == 1) { *len = 4; return p; }
  }
  *len = 0;
  return e;
}

/* Returns 0 when no DV NALUs are present (caller keeps original buffer, zero-copy)
   or when input is not Annex-B / outCap is too small.
   Returns 1 when at least one DV NALU was removed; *on receives the output length
   (may be 0 if every NALU in the packet was DV-only) and *dropped is incremented
   by the count of removed NALUs. */
static inline int sbd_strip_dv_annexb(const uint8_t *b, int n, uint8_t *out, size_t outCap, int *on, long *dropped) {
  if (!b || n <= 0 || !on) return 0;
  const uint8_t *e = b + n;
  int sl = 0;
  const uint8_t *first = sbd_next_sc(b, e, &sl);
  if (!sl) return 0;

  /* Fast read-only scan: avoid copying frames that contain no DV NALUs. */
  int found = 0;
  const uint8_t *p = first;
  int psl = sl;
  while (p < e) {
    const uint8_t *u = p + psl;
    int nl = 0;
    const uint8_t *q = sbd_next_sc(u, e, &nl);
    size_t ul = (size_t)(q - u);
    if (ul >= 2) {
      int type = (u[0] >> 1) & 63;
      int layer = ((u[0] & 1) << 5) | (u[1] >> 3);
      if (type == 62 || type == 63 || layer > 0) { found = 1; break; }
    }
    p = q;
    psl = nl;
  }
  if (!found || !out || outCap < (size_t)n) return 0;

  size_t o = 0;
  long dropCnt = 0;
  p = first;
  psl = sl;
  while (p < e) {
    const uint8_t *u = p + psl;
    int nl = 0;
    const uint8_t *q = sbd_next_sc(u, e, &nl);
    size_t ul = (size_t)(q - u);
    int isDv = 0;
    if (ul >= 2) {
      int type = (u[0] >> 1) & 63;
      int layer = ((u[0] & 1) << 5) | (u[1] >> 3);
      isDv = (type == 62 || type == 63 || layer > 0);
    }
    if (isDv) {
      dropCnt++;
    } else {
      size_t chunk = (size_t)(q - p);
      if (o + chunk > outCap) return 0;
      memcpy(out + o, p, chunk);
      o += chunk;
    }
    p = q;
    psl = nl;
  }
  *on = (int)o;
  if (dropped) *dropped += dropCnt;
  return 1;
}
#endif
