/* Host integration test for src/core/hproxy.c + src/core/net.c against an in-process HTTP server.
   Uses 127.0.0.2 (loopback, distinct from 127.0.0.1 which hproxy treats as internal non-cached). */
#include "core/hproxy.h"
#include "core/net.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

/* Minimal stubs for symbols referenced by hproxy.c / net.c */
void plat_thread_background(int nicev) { (void)nicev; }
const char *plat_device_name(void) { return "test-tv"; }
int plat_mem_total_mb(void) { return 1250; }
int plat_mem_free_mb(void) { return 250; }
const char *update_current(void) { return "1.2.2"; }

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define BODY_LEN (512 * 1024)
static unsigned char g_body[BODY_LEN];

static pthread_mutex_t srv_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_port;
static int g_stop;
static int g_lsock = -1;

/* Per-scenario counters / state */
static int g_s1_hits;
static int g_s1_range_hits;
static int g_s2_origin_hits;
static int g_s2_cdn1_hits;
static int g_s2_cdn2_hits;
static int g_s3_origin_hits;
static int g_s3_cdn_hits;
static int g_s4_hits;
static int g_s4_client_closed_seen;
static int g_s5_hits;
static int g_s6_origin_hits;
static int g_s6_cdn1_hits;
static int g_s6_cdn2_hits;
static int g_s8_client_closed_seen;

/* Tap state to verify tap survives mid-stream resumes in order */
typedef struct {
  int opens;
  int closes;
  long long bytes;
  unsigned char *buf;
  size_t cap;
  int bad;
  pthread_mutex_t mu;
} TapState;

static void tap_ref(void *ud, int d) { (void)ud; (void)d; }
static void *tap_open(void *ud, long long at) {
  TapState *ts = ud;
  pthread_mutex_lock(&ts->mu);
  ts->opens++;
  if (at != 0) ts->bad = 1;
  pthread_mutex_unlock(&ts->mu);
  return ts;
}
static void tap_feed(void *st, const unsigned char *p, long n) {
  TapState *ts = st;
  pthread_mutex_lock(&ts->mu);
  if (ts->bytes + n <= (long long)ts->cap) memcpy(ts->buf + ts->bytes, p, (size_t)n);
  ts->bytes += n;
  pthread_mutex_unlock(&ts->mu);
}
static void tap_close(void *st) {
  TapState *ts = st;
  pthread_mutex_lock(&ts->mu);
  ts->closes++;
  pthread_mutex_unlock(&ts->mu);
}
static const HpTapOps g_tap_ops = { tap_open, tap_feed, tap_close, tap_ref };

static int write_all_srv(int fd, const void *buf, size_t len) {
  const unsigned char *p = buf;
  while (len > 0) {
    ssize_t k = send(fd, p, len, MSG_NOSIGNAL);
    if (k <= 0) return 0;
    p += k;
    len -= (size_t)k;
  }
  return 1;
}

static void send_body_slice(int fd, size_t start, size_t end_excl, int is_range, size_t drop_at_sent) {
  char hdr[256];
  int hl;
  size_t total = end_excl - start;
  if (is_range) {
    hl = snprintf(hdr, sizeof hdr,
                  "HTTP/1.1 206 Partial Content\r\n"
                  "Content-Type: video/x-matroska\r\n"
                  "Accept-Ranges: bytes\r\n"
                  "Content-Range: bytes %zu-%zu/%d\r\n"
                  "Content-Length: %zu\r\n"
                  "Connection: close\r\n\r\n",
                  start, end_excl - 1, BODY_LEN, total);
  } else {
    hl = snprintf(hdr, sizeof hdr,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: video/x-matroska\r\n"
                  "Accept-Ranges: bytes\r\n"
                  "Content-Length: %zu\r\n"
                  "Connection: close\r\n\r\n",
                  total);
  }
  if (!write_all_srv(fd, hdr, (size_t)hl)) return;
  size_t to_send = (drop_at_sent > 0 && drop_at_sent < total) ? drop_at_sent : total;
  size_t off = 0;
  while (off < to_send) {
    size_t chunk = to_send - off;
    if (chunk > 16384) chunk = 16384;
    if (!write_all_srv(fd, g_body + start + off, chunk)) return;
    off += chunk;
  }
}

static void parse_range_hdr(const char *req, size_t *start, size_t *end_excl, int *has_range) {
  *has_range = 0;
  *start = 0;
  *end_excl = BODY_LEN;
  const char *r = strcasestr(req, "\r\nrange:");
  if (!r) return;
  r += 8;
  while (*r == ' ') r++;
  long long a = -1, b = -1;
  int n = sscanf(r, "bytes=%lld-%lld", &a, &b);
  if (n >= 1 && a >= 0 && a < BODY_LEN) {
    *has_range = 1;
    *start = (size_t)a;
    if (n == 2 && b >= a && b < BODY_LEN) *end_excl = (size_t)b + 1;
  }
}

static void *srv_conn(void *arg) {
  int fd = (int)(intptr_t)arg;
  char req[4096];
  size_t got = 0;
  while (got < sizeof req - 1) {
    ssize_t k = recv(fd, req + got, sizeof req - 1 - got, 0);
    if (k <= 0) break;
    got += (size_t)k;
    req[got] = 0;
    if (strstr(req, "\r\n\r\n")) break;
  }
  char method[16] = "", path[512] = "";
  sscanf(req, "%15s %511s", method, path);
  size_t r0 = 0, r1 = BODY_LEN;
  int has_range = 0;
  parse_range_hdr(req, &r0, &r1, &has_range);

  pthread_mutex_lock(&srv_mu);
  if (!strcmp(path, "/s1/movie.mkv")) {
    int hit = ++g_s1_hits;
    if (has_range) g_s1_range_hits++;
    pthread_mutex_unlock(&srv_mu);
    if (hit == 1) {
      /* Drop after 100 KB */
      send_body_slice(fd, r0, r1, has_range, 100 * 1024);
    } else if (hit == 2) {
      /* Drop after 160 KB more (260 KB total) */
      send_body_slice(fd, r0, r1, has_range, 160 * 1024);
    } else {
      send_body_slice(fd, r0, r1, has_range, 0);
    }
  } else if (!strcmp(path, "/s2/origin.mkv")) {
    int hit = ++g_s2_origin_hits;
    int port = g_port;
    pthread_mutex_unlock(&srv_mu);
    const char *dest = (hit == 1) ? "/s2/cdn1.mkv" : "/s2/cdn2.mkv";
    char resp[512];
    int rl = snprintf(resp, sizeof resp,
                      "HTTP/1.1 302 Found\r\n"
                      "Location: http://127.0.0.2:%d%s\r\n"
                      "Content-Length: 0\r\n"
                      "Connection: close\r\n\r\n",
                      port, dest);
    write_all_srv(fd, resp, (size_t)rl);
  } else if (!strcmp(path, "/s2/cdn1.mkv")) {
    int hit = ++g_s2_cdn1_hits;
    pthread_mutex_unlock(&srv_mu);
    if (hit == 1) {
      send_body_slice(fd, r0, r1, has_range, 64 * 1024);
    } else {
      const char *resp = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
      write_all_srv(fd, resp, strlen(resp));
    }
  } else if (!strcmp(path, "/s2/cdn2.mkv")) {
    g_s2_cdn2_hits++;
    pthread_mutex_unlock(&srv_mu);
    send_body_slice(fd, r0, r1, has_range, 0);
  } else if (!strcmp(path, "/s3/origin.mkv")) {
    int hit = ++g_s3_origin_hits;
    int port = g_port;
    pthread_mutex_unlock(&srv_mu);
    const char *dest = (hit == 1) ? "/s3/cdn_bad.mkv" : "/s3/cdn_good.mkv";
    char resp[512];
    int rl = snprintf(resp, sizeof resp,
                      "HTTP/1.1 302 Found\r\n"
                      "Location: http://127.0.0.2:%d%s\r\n"
                      "Content-Length: 0\r\n"
                      "Connection: close\r\n\r\n",
                      port, dest);
    write_all_srv(fd, resp, (size_t)rl);
  } else if (!strcmp(path, "/s3/cdn_bad.mkv")) {
    int hit = ++g_s3_cdn_hits;
    pthread_mutex_unlock(&srv_mu);
    if (hit == 1) {
      /* Populate cached fin cleanly on the first request */
      send_body_slice(fd, r0, r1, has_range, 0);
    } else {
      /* Second request: close immediately with 0 bytes (status 0) */
    }
  } else if (!strcmp(path, "/s3/cdn_good.mkv")) {
    pthread_mutex_unlock(&srv_mu);
    send_body_slice(fd, r0, r1, has_range, 0);
  } else if (!strcmp(path, "/s4/slow.mkv")) {
    g_s4_hits++;
    pthread_mutex_unlock(&srv_mu);
    char hdr[256];
    int hl = snprintf(hdr, sizeof hdr,
                      "HTTP/1.1 200 OK\r\n"
                      "Content-Type: video/x-matroska\r\n"
                      "Accept-Ranges: bytes\r\n"
                      "Content-Length: %d\r\n"
                      "Connection: close\r\n\r\n",
                      BODY_LEN);
    if (write_all_srv(fd, hdr, (size_t)hl)) {
      size_t sent = 0;
      while (sent < BODY_LEN) {
        size_t chunk = 8192;
        if (sent + chunk > BODY_LEN) chunk = BODY_LEN - sent;
        if (!write_all_srv(fd, g_body + sent, chunk)) {
          pthread_mutex_lock(&srv_mu);
          g_s4_client_closed_seen = 1;
          pthread_mutex_unlock(&srv_mu);
          break;
        }
        sent += chunk;
        usleep(10000);
      }
    }
  } else if (!strcmp(path, "/s5/range_nocl.mkv")) {
    int hit = ++g_s5_hits;
    pthread_mutex_unlock(&srv_mu);
    /* 206 with Content-Range only (no Content-Length) */
    char hdr[256];
    int hl = snprintf(hdr, sizeof hdr,
                      "HTTP/1.1 206 Partial Content\r\n"
                      "Content-Type: video/x-matroska\r\n"
                      "Accept-Ranges: bytes\r\n"
                      "Content-Range: bytes %zu-%zu/%d\r\n"
                      "Connection: close\r\n\r\n",
                      r0, r1 - 1, BODY_LEN);
    if (write_all_srv(fd, hdr, (size_t)hl)) {
      size_t total = r1 - r0;
      size_t to_send = (hit == 1 && total > 80 * 1024) ? 80 * 1024 : total;
      size_t off = 0;
      while (off < to_send) {
        size_t chunk = to_send - off;
        if (chunk > 16384) chunk = 16384;
        if (!write_all_srv(fd, g_body + r0 + off, chunk)) break;
        off += chunk;
      }
    }
  } else if (!strcmp(path, "/s6/origin.mkv")) {
    int hit = ++g_s6_origin_hits;
    int port = g_port;
    pthread_mutex_unlock(&srv_mu);
    char resp[512];
    int rl;
    if (hit == 1) {
      rl = snprintf(resp, sizeof resp,
                    "HTTP/1.1 302 Found\r\n"
                    "Location: http://127.0.0.2:%d/s6/cdn1.mkv\r\n"
                    "Content-Length: 0\r\n"
                    "Connection: close\r\n\r\n",
                    port);
    } else {
      /* Relative Location header: must resolve against origin (tryUrl), not stale cdn1 host/path */
      rl = snprintf(resp, sizeof resp,
                    "HTTP/1.1 302 Found\r\n"
                    "Location: /s6/cdn2.mkv\r\n"
                    "Content-Length: 0\r\n"
                    "Connection: close\r\n\r\n");
    }
    write_all_srv(fd, resp, (size_t)rl);
  } else if (!strcmp(path, "/s6/cdn1.mkv")) {
    int hit = ++g_s6_cdn1_hits;
    pthread_mutex_unlock(&srv_mu);
    if (hit == 1) {
      send_body_slice(fd, r0, r1, has_range, 64 * 1024);
    } else {
      const char *resp = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
      write_all_srv(fd, resp, strlen(resp));
    }
  } else if (!strcmp(path, "/s6/cdn2.mkv")) {
    g_s6_cdn2_hits++;
    pthread_mutex_unlock(&srv_mu);
    send_body_slice(fd, r0, r1, has_range, 0);
  } else if (!strcmp(path, "/s7/tiny.mkv")) {
    pthread_mutex_unlock(&srv_mu);
    const char *resp = "HTTP/1.1 200 OK\r\nContent-Type: video/x-matroska\r\nContent-Length: 4\r\nConnection: close\r\n\r\n#EX!";
    write_all_srv(fd, resp, strlen(resp));
  } else if (!strcmp(path, "/s8/big.mkv")) {
    pthread_mutex_unlock(&srv_mu);
    const size_t total = 8u << 20;
    char hdr[256];
    int hl = snprintf(hdr, sizeof hdr,
                      "HTTP/1.1 200 OK\r\n"
                      "Content-Type: video/x-matroska\r\n"
                      "Accept-Ranges: bytes\r\n"
                      "Content-Length: %zu\r\n"
                      "Connection: close\r\n\r\n",
                      total);
    if (write_all_srv(fd, hdr, (size_t)hl)) {
      unsigned char blk[16384];
      memset(blk, 'A', sizeof blk);
      size_t sent = 0;
      while (sent < total) {
        size_t chunk = total - sent;
        if (chunk > sizeof blk) chunk = sizeof blk;
        if (!write_all_srv(fd, blk, chunk)) {
          pthread_mutex_lock(&srv_mu);
          g_s8_client_closed_seen = 1;
          pthread_mutex_unlock(&srv_mu);
          break;
        }
        sent += chunk;
      }
    }
  } else {
    pthread_mutex_unlock(&srv_mu);
    const char *resp = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    write_all_srv(fd, resp, strlen(resp));
  }
  close(fd);
  return NULL;
}

static void *srv_accept(void *arg) {
  (void)arg;
  for (;;) {
    int fd = accept(g_lsock, NULL, NULL);
    if (fd < 0) {
      if (g_stop) break;
      continue;
    }
    pthread_t t;
    if (pthread_create(&t, NULL, srv_conn, (void *)(intptr_t)fd)) close(fd);
    else pthread_detach(t);
  }
  return NULL;
}

static int start_srv(void) {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return 0;
  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = inet_addr("127.0.0.2");
  a.sin_port = 0;
  socklen_t al = sizeof a;
  if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 32) || getsockname(s, (struct sockaddr *)&a, &al)) {
    perror("bind/listen 127.0.0.2");
    close(s);
    return 0;
  }
  g_port = ntohs(a.sin_port);
  g_lsock = s;
  pthread_t t;
  if (pthread_create(&t, NULL, srv_accept, NULL)) return 0;
  pthread_detach(t);
  return 1;
}

static int fetch_local(const char *url, unsigned char *out, size_t max_bytes, size_t *got_bytes, int close_after) {
  char host[64] = "", path[512] = "";
  int port = 0;
  if (sscanf(url, "http://%63[^:]:%d%511s", host, &port, path) != 3) return -1;
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  struct timeval tv = { 10, 0 };
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = inet_addr(host);
  a.sin_port = htons((uint16_t)port);
  if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) { close(fd); return -1; }
  char req[1024];
  int rl = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s:%d\r\nConnection: close\r\n\r\n", path, host, port);
  if (!write_all_srv(fd, req, (size_t)rl)) { close(fd); return -1; }

  unsigned char *tmp = malloc(max_bytes + 8192);
  if (!tmp) { close(fd); return -1; }
  size_t total = 0;
  size_t hdr_end = 0;
  while (total < max_bytes + 8192) {
    ssize_t k = recv(fd, tmp + total, (max_bytes + 8192) - total, 0);
    if (k <= 0) break;
    total += (size_t)k;
    if (!hdr_end && total >= 4) {
      for (size_t i = 0; i + 3 < total; i++) {
        if (tmp[i] == '\r' && tmp[i + 1] == '\n' && tmp[i + 2] == '\r' && tmp[i + 3] == '\n') {
          hdr_end = i + 4;
          break;
        }
      }
    }
    if (close_after > 0 && hdr_end > 0 && total - hdr_end >= (size_t)close_after) break;
  }
  close(fd);
  if (!hdr_end) { free(tmp); return -1; }
  int status = 0;
  sscanf((const char *)tmp, "HTTP/%*s %d", &status);
  size_t body_got = total - hdr_end;
  if (body_got > max_bytes) body_got = max_bytes;
  if (out) memcpy(out, tmp + hdr_end, body_got);
  if (got_bytes) *got_bytes = body_got;
  free(tmp);
  return status;
}

static long long now_ms(void) {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return (long long)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

int main(void) {
  for (int i = 0; i < BODY_LEN; i++) g_body[i] = (unsigned char)((i * 131 + (i >> 8) * 17 + 42) & 0xFF);
  CHECK(start_srv(), "failed to bind test server on 127.0.0.2");
  if (fails) return 1;

  unsigned char *got = malloc(BODY_LEN + 1024);
  char src[256], local[256];
  size_t n = 0;
  int st = 0;

  /* 1. Mid-stream drops at 100 KB and 260 KB of 512 KB, resumed via Range + tap intact */
  TapState ts;
  memset(&ts, 0, sizeof ts);
  ts.buf = calloc(1, BODY_LEN);
  ts.cap = BODY_LEN;
  pthread_mutex_init(&ts.mu, NULL);
  snprintf(src, sizeof src, "http://127.0.0.2:%d/s1/movie.mkv", g_port);
  CHECK(hproxy_tap_url(src, &g_tap_ops, &ts, local, sizeof local) == 1, "s1 hproxy_tap_url");
  st = fetch_local(local, got, BODY_LEN + 1024, &n, 0);
  CHECK(st == 200, "s1 status %d", st);
  CHECK(n == BODY_LEN, "s1 got %zu, expected %d", n, BODY_LEN);
  CHECK(n == BODY_LEN && memcmp(got, g_body, BODY_LEN) == 0, "s1 body mismatch");
  CHECK(g_s1_hits == 3 && g_s1_range_hits == 2, "s1 hits=%d range_hits=%d", g_s1_hits, g_s1_range_hits);
  CHECK(ts.opens == 1 && ts.closes == 1 && !ts.bad && ts.bytes == BODY_LEN && memcmp(ts.buf, g_body, BODY_LEN) == 0,
        "s1 tap opens=%d closes=%d bad=%d bytes=%lld", ts.opens, ts.closes, ts.bad, ts.bytes);
  hproxy_tap_off(local);
  free(ts.buf);
  printf("ok: s1 mid-stream drop resume (hits=%d, range=%d)\n", g_s1_hits, g_s1_range_hits);

  /* 2. 302 -> /cdn1 drops at 64 KB then returns 403 -> clears fin, re-fetches origin -> 302 -> /cdn2 -> full body */
  snprintf(src, sizeof src, "http://127.0.0.2:%d/s2/origin.mkv", g_port);
  CHECK(hproxy_tap_url(src, NULL, NULL, local, sizeof local) == 1, "s2 hproxy_tap_url");
  st = fetch_local(local, got, BODY_LEN + 1024, &n, 0);
  CHECK(st == 200, "s2 status %d", st);
  CHECK(n == BODY_LEN, "s2 got %zu, expected %d", n, BODY_LEN);
  CHECK(n == BODY_LEN && memcmp(got, g_body, BODY_LEN) == 0, "s2 body mismatch");
  CHECK(g_s2_origin_hits == 2 && g_s2_cdn1_hits == 2 && g_s2_cdn2_hits == 1,
        "s2 origin=%d cdn1=%d cdn2=%d", g_s2_origin_hits, g_s2_cdn1_hits, g_s2_cdn2_hits);
  hproxy_tap_off(local);
  printf("ok: s2 302 token expiry refresh (origin=%d, cdn1=%d, cdn2=%d)\n", g_s2_origin_hits, g_s2_cdn1_hits, g_s2_cdn2_hits);

  /* 3. Cached fin returns status 0 (immediate close) -> falls back to origin -> full body */
  memset(&ts, 0, sizeof ts);
  ts.buf = calloc(1, BODY_LEN);
  ts.cap = BODY_LEN;
  pthread_mutex_init(&ts.mu, NULL);
  snprintf(src, sizeof src, "http://127.0.0.2:%d/s3/origin.mkv", g_port);
  CHECK(hproxy_tap_url(src, &g_tap_ops, &ts, local, sizeof local) == 1, "s3 hproxy_tap_url");
  st = fetch_local(local, got, BODY_LEN + 1024, &n, 0);
  CHECK(st == 200 && n == BODY_LEN && memcmp(got, g_body, BODY_LEN) == 0, "s3 prime failed: st=%d n=%zu", st, n);
  st = fetch_local(local, got, BODY_LEN + 1024, &n, 0);
  CHECK(st == 200, "s3 retry status %d", st);
  CHECK(n == BODY_LEN && memcmp(got, g_body, BODY_LEN) == 0, "s3 retry body mismatch (n=%zu)", n);
  CHECK(g_s3_origin_hits == 2 && g_s3_cdn_hits >= 2 && g_s3_cdn_hits <= 3, "s3 origin=%d cdn=%d", g_s3_origin_hits, g_s3_cdn_hits);
  hproxy_tap_off(local);
  free(ts.buf);
  printf("ok: s3 cached fin status-0 fallback (origin=%d, cdn=%d)\n", g_s3_origin_hits, g_s3_cdn_hits);

  /* 4. Client closes after 32 KB -> upstream transfer stops promptly */
  snprintf(src, sizeof src, "http://127.0.0.2:%d/s4/slow.mkv", g_port);
  CHECK(hproxy_tap_url(src, NULL, NULL, local, sizeof local) == 1, "s4 hproxy_tap_url");
  long long t0 = now_ms();
  st = fetch_local(local, got, 64 * 1024, &n, 32 * 1024);
  long long dt = now_ms() - t0;
  CHECK(st == 200 && n >= 32 * 1024 && dt < 2000, "s4 st=%d n=%zu dt=%lld ms", st, n, dt);
  int closed_seen = 0;
  for (int i = 0; i < 40; i++) {
    pthread_mutex_lock(&srv_mu);
    closed_seen = g_s4_client_closed_seen;
    pthread_mutex_unlock(&srv_mu);
    if (closed_seen) break;
    usleep(50000);
  }
  CHECK(closed_seen == 1, "s4 upstream did not stop promptly after client close");
  hproxy_tap_off(local);
  printf("ok: s4 client close stops upstream promptly (%lld ms)\n", dt);

  /* 5. 206 without Content-Length (Content-Range only) dropping at 80 KB -> resumes to full 512 KB */
  snprintf(src, sizeof src, "http://127.0.0.2:%d/s5/range_nocl.mkv", g_port);
  CHECK(hproxy_tap_url(src, NULL, NULL, local, sizeof local) == 1, "s5 hproxy_tap_url");
  st = fetch_local(local, got, BODY_LEN + 1024, &n, 0);
  CHECK(st == 206, "s5 status %d", st);
  CHECK(n == BODY_LEN && memcmp(got, g_body, BODY_LEN) == 0, "s5 body mismatch (n=%zu)", n);
  CHECK(g_s5_hits == 2, "s5 hits=%d", g_s5_hits);
  hproxy_tap_off(local);
  printf("ok: s5 206 without Content-Length resume (hits=%d)\n", g_s5_hits);

  /* 6. 302 -> /cdn1 drops at 64 KB then 403 -> origin returns relative Location: /s6/cdn2.mkv -> full 512 KB */
  snprintf(src, sizeof src, "http://127.0.0.2:%d/s6/origin.mkv", g_port);
  CHECK(hproxy_tap_url(src, NULL, NULL, local, sizeof local) == 1, "s6 hproxy_tap_url");
  st = fetch_local(local, got, BODY_LEN + 1024, &n, 0);
  CHECK(st == 200, "s6 status %d", st);
  CHECK(n == BODY_LEN && memcmp(got, g_body, BODY_LEN) == 0, "s6 body mismatch (n=%zu)", n);
  CHECK(g_s6_origin_hits == 2 && g_s6_cdn1_hits == 2 && g_s6_cdn2_hits == 1,
        "s6 origin=%d cdn1=%d cdn2=%d", g_s6_origin_hits, g_s6_cdn1_hits, g_s6_cdn2_hits);
  hproxy_tap_off(local);
  printf("ok: s6 relative Location after 403 refresh (origin=%d, cdn1=%d, cdn2=%d)\n",
         g_s6_origin_hits, g_s6_cdn1_hits, g_s6_cdn2_hits);

  /* 7. Short sniffed response (< 7 bytes starting with "#EX") must close tap opened in sniff_pass() */
  memset(&ts, 0, sizeof ts);
  ts.buf = calloc(1, 64);
  ts.cap = 64;
  pthread_mutex_init(&ts.mu, NULL);
  snprintf(src, sizeof src, "http://127.0.0.2:%d/s7/tiny.mkv", g_port);
  CHECK(hproxy_tap_url(src, &g_tap_ops, &ts, local, sizeof local) == 1, "s7 hproxy_tap_url");
  st = fetch_local(local, got, 64, &n, 0);
  CHECK(st == 200 && n == 4 && memcmp(got, "#EX!", 4) == 0, "s7 st=%d n=%zu", st, n);
  for (int i = 0; i < 40; i++) {
    pthread_mutex_lock(&ts.mu);
    int done = (ts.opens == 1 && ts.closes == 1);
    pthread_mutex_unlock(&ts.mu);
    if (done) break;
    usleep(25000);
  }
  CHECK(ts.opens == 1 && ts.closes == 1 && ts.bytes == 4,
        "s7 tap leak: opens=%d closes=%d bytes=%lld", ts.opens, ts.closes, ts.bytes);
  hproxy_drop(local);
  free(ts.buf);
  printf("ok: s7 short sniffed response closes tap (opens=%d, closes=%d)\n", ts.opens, ts.closes);

  /* 8. Stalled client that stops reading must unblock and close tap/upstream promptly on hproxy_drop() */
  memset(&ts, 0, sizeof ts);
  ts.buf = calloc(1, 1024);
  ts.cap = 1024;
  pthread_mutex_init(&ts.mu, NULL);
  snprintf(src, sizeof src, "http://127.0.0.2:%d/s8/big.mkv", g_port);
  CHECK(hproxy_tap_url(src, &g_tap_ops, &ts, local, sizeof local) == 1, "s8 hproxy_tap_url");
  {
    char host[64] = "", path[512] = "";
    int lport = 0;
    CHECK(sscanf(local, "http://%63[^:]:%d%511s", host, &lport, path) == 3, "s8 parse url");
    int cfd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(cfd >= 0, "s8 socket");
    if (cfd >= 0) {
      int rcv = 4096;
      setsockopt(cfd, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof rcv);
      struct sockaddr_in a;
      memset(&a, 0, sizeof a);
      a.sin_family = AF_INET;
      a.sin_addr.s_addr = inet_addr(host);
      a.sin_port = htons((uint16_t)lport);
      CHECK(connect(cfd, (struct sockaddr *)&a, sizeof a) == 0, "s8 connect");
      char req[1024];
      int rl = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s:%d\r\nConnection: close\r\n\r\n", path, host, lport);
      CHECK(write_all_srv(cfd, req, (size_t)rl), "s8 send req");
      /* Wait until server starts streaming and fills the loopback send buffer (client never reads) */
      for (int i = 0; i < 40; i++) {
        pthread_mutex_lock(&ts.mu);
        int opened = ts.opens > 0;
        pthread_mutex_unlock(&ts.mu);
        if (opened) break;
        usleep(50000);
      }
      usleep(200000);
      long long d0 = now_ms();
      hproxy_drop(local);
      int closed_seen8 = 0;
      for (int i = 0; i < 50; i++) {
        pthread_mutex_lock(&ts.mu);
        int tap_done = (ts.opens > 0 && ts.closes == ts.opens);
        pthread_mutex_unlock(&ts.mu);
        pthread_mutex_lock(&srv_mu);
        closed_seen8 = g_s8_client_closed_seen;
        pthread_mutex_unlock(&srv_mu);
        if (tap_done && closed_seen8) break;
        usleep(50000);
      }
      long long ddt = now_ms() - d0;
      CHECK(ts.opens >= 1 && ts.closes == ts.opens && closed_seen8 == 1 && ddt < 2500,
            "s8 stalled drop failed: opens=%d closes=%d srv_closed=%d dt=%lld ms",
            ts.opens, ts.closes, closed_seen8, ddt);
      close(cfd);
      printf("ok: s8 stalled client aborted by hproxy_drop (%lld ms, opens=%d, closes=%d)\n",
             ddt, ts.opens, ts.closes);
    }
  }
  free(ts.buf);

  usleep(150000); /* allow final detached serve threads to free ServeCtx before LSan exit check */
  free(got);
  g_stop = 1;
  close(g_lsock);
  printf("hproxy: %s\n", fails ? "FAILED" : "all passed");
  return fails ? 1 : 0;
}
