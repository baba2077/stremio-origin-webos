/* Host unit test for tools/dts/dvstrip.h: keeps VPS/SPS/PPS, VCL slices, and HDR10 / HDR10+ T.35 SEI
   byte-for-byte; drops HEVC UNSPEC62 (DV RPU), UNSPEC63 (DV EL), and nuh_layer_id > 0 NALUs;
   leaves clean frames untouched (zero-copy fast path returning 0). */
#include "dvstrip.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static size_t append_nalu(uint8_t *dst, int sc4, int type, int layer, const uint8_t *pay, size_t payLen) {
  size_t o = 0;
  if (sc4) { dst[o++] = 0; dst[o++] = 0; dst[o++] = 0; dst[o++] = 1; }
  else { dst[o++] = 0; dst[o++] = 0; dst[o++] = 1; }
  dst[o++] = (uint8_t)(((type & 63) << 1) | ((layer >> 5) & 1));
  dst[o++] = (uint8_t)(((layer & 31) << 3) | 1);
  if (payLen) { memcpy(dst + o, pay, payLen); o += payLen; }
  return o;
}

int main(void) {
  /* 1. Clean HDR10/HDR10+ frame with no DV NALUs -> returns 0 (zero-copy fast path) */
  uint8_t clean[256], out[256];
  size_t cl = 0;
  const uint8_t vps[] = { 0x10, 0x20, 0x30 };
  const uint8_t sps[] = { 0x40, 0x50, 0x60, 0x70 };
  const uint8_t pps[] = { 0x80, 0x90 };
  const uint8_t seiHdr10[] = { 137, 24, 0xAA, 0xBB, 0xCC };       /* Mastering Display Color Volume */
  const uint8_t seiHdr10p[] = { 4, 16, 0xB5, 0x00, 0x3C, 0x00, 0x01 }; /* T.35 ST 2094-40 HDR10+ */
  const uint8_t idr[] = { 0xDE, 0xAD, 0xBE, 0xEF };
  cl += append_nalu(clean + cl, 1, 32, 0, vps, sizeof vps);
  cl += append_nalu(clean + cl, 0, 33, 0, sps, sizeof sps);
  cl += append_nalu(clean + cl, 0, 34, 0, pps, sizeof pps);
  cl += append_nalu(clean + cl, 1, 39, 0, seiHdr10, sizeof seiHdr10);
  cl += append_nalu(clean + cl, 0, 39, 0, seiHdr10p, sizeof seiHdr10p);
  cl += append_nalu(clean + cl, 1, 19, 0, idr, sizeof idr);

  int on = -1;
  long dropped = 0;
  int r = sbd_strip_dv_annexb(clean, (int)cl, out, sizeof out, &on, &dropped);
  CHECK(r == 0 && dropped == 0, "clean frame should zero-copy: r=%d dropped=%ld", r, dropped);

  /* 2. Hybrid DV+HDR10+ frame containing RPU (62), EL (63), and layer=1 VCL slice -> stripped cleanly */
  uint8_t hyb[512];
  size_t hl = 0;
  const uint8_t rpu[] = { 0x19, 0x08, 0x09, 0x11 };
  const uint8_t el[] = { 0x22, 0x33, 0x44, 0x55, 0x66 };
  const uint8_t l1[] = { 0x77, 0x88, 0x99 };
  hl += append_nalu(hyb + hl, 1, 32, 0, vps, sizeof vps);
  hl += append_nalu(hyb + hl, 0, 33, 0, sps, sizeof sps);
  hl += append_nalu(hyb + hl, 0, 34, 0, pps, sizeof pps);
  hl += append_nalu(hyb + hl, 1, 39, 0, seiHdr10, sizeof seiHdr10);
  hl += append_nalu(hyb + hl, 0, 39, 0, seiHdr10p, sizeof seiHdr10p);
  hl += append_nalu(hyb + hl, 1, 63, 0, el, sizeof el);
  hl += append_nalu(hyb + hl, 1, 19, 1, l1, sizeof l1);
  hl += append_nalu(hyb + hl, 1, 19, 0, idr, sizeof idr);
  hl += append_nalu(hyb + hl, 1, 62, 0, rpu, sizeof rpu);

  on = -1; dropped = 0;
  r = sbd_strip_dv_annexb(hyb, (int)hl, out, sizeof out, &on, &dropped);
  CHECK(r == 1, "hybrid should return 1, got %d", r);
  CHECK(dropped == 3, "expected 3 dropped NALUs (EL, layer=1, RPU), got %ld", dropped);
  CHECK(on == (int)cl && memcmp(out, clean, cl) == 0, "stripped output does not match clean HDR10+ bytes (on=%d cl=%zu)", on, cl);

  /* 3. DV-only packet (only RPU) -> returns 1 with on == 0 */
  uint8_t dvOnly[64];
  size_t dl = append_nalu(dvOnly, 1, 62, 0, rpu, sizeof rpu);
  on = -1; dropped = 0;
  r = sbd_strip_dv_annexb(dvOnly, (int)dl, out, sizeof out, &on, &dropped);
  CHECK(r == 1 && on == 0 && dropped == 1, "dv-only r=%d on=%d dropped=%ld", r, on, dropped);

  /* 4. Non-Annex-B input -> returns 0 */
  uint8_t junk[] = { 0x00, 0x00, 0x00, 0x04, 0x11, 0x22, 0x33, 0x44 };
  on = -1; dropped = 0;
  r = sbd_strip_dv_annexb(junk, (int)sizeof junk, out, sizeof out, &on, &dropped);
  CHECK(r == 0 && dropped == 0, "non-annex-b r=%d dropped=%ld", r, dropped);

  printf("dvstrip: %s\n", fails ? "FAILED" : "all passed");
  return fails ? 1 : 0;
}
