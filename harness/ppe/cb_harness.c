#define _GNU_SOURCE
#include "cb_ctrl.h"
#include "cb_tasks.h"
#include "cb_rec.h"
#include "cb_rng.h"
#include "cb_json.h"
#include "cb_spe.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <libspe2.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

uint64_t cb_fnv1a64(const void *p, size_t n);
int cb_poison_left(const void *p, size_t bytes);
float cb_rand_f32(void);
void cb_fill_f32(float *p, uint64_t n);
void cb_ref_saxpy(float a, const float *x, const float *y, double *ref, uint64_t n);
double cb_saxpy_bound(float a, float x, float y);
void cb_b0_saxpy(float a, const float *x, const float *y, float *o, uint64_t n);
void cb_b1_saxpy(float a, const float *x, const float *y, float *o, uint64_t n);
void cb_b0_sum(const float *x, double *out, uint64_t n);
void cb_b1_sum(const float *x, double *out, uint64_t n);
void cb_b0_dot(const double *x, const double *y, double *out, uint64_t n);
void cb_b1_dot(const double *x, const double *y, double *out, uint64_t n);
void cb_b0_gemm(const float *A, const float *B, float *C, uint64_t m, uint64_t n, uint64_t k);
void cb_b1_gemm(const float *A, const float *B, float *C, uint64_t m, uint64_t n, uint64_t k);
void cb_b0_dgemm(const double *A, const double *B, double *C, uint64_t m, uint64_t n, uint64_t k);
void cb_b1_dgemm(const double *A, const double *B, double *C, uint64_t m, uint64_t n, uint64_t k);
void cb_b0_fft(const float *in, float *out, uint64_t N, uint64_t B);
void cb_b1_fft(const float *in, float *out, uint64_t N, uint64_t B);
int cb_fft_l2_ok(const float *x, const float *o, uint64_t N, uint64_t B, double *ratio);
void cb_b0_conv(const float *img, const float *w, float *o, uint64_t H, uint64_t W);
void cb_b1_conv(const float *img, const float *w, float *o, uint64_t H, uint64_t W);
int cb_conv_ok(const float *img, const float *w, const float *o, uint64_t H, uint64_t W, double *ratio);
void cb_b0_fir(const float *x, const float *h, float *y, uint64_t n);
void cb_b1_fir(const float *x, const float *h, float *y, uint64_t n);
int cb_fir_ok(const float *x, const float *h, const float *y, uint64_t n, double *ratio);
void cb_fill_f64(double *p, uint64_t n);
void cb_fill_normal(float *p, uint64_t n, float mu, float sigma);
void cb_extra_layout(int id, uint64_t n, uint64_t m, uint64_t k, size_t *xb, size_t *yb, size_t *ob, uint64_t *need);
void cb_extra_fill(int id, int rep, void *x, void *y, void *o, uint64_t n, uint64_t m, uint64_t k, float *r, float *sig, int turn);
void cb_b0_extra(int id, void *x, void *y, void *o, uint64_t n, uint64_t m, uint64_t k, float r, float sig);
void cb_b1_extra(int id, void *x, void *y, void *o, uint64_t n, uint64_t m, uint64_t k, float r, float sig);
int cb_extra_check(int id, const void *x, const void *y, const void *o, uint64_t n, uint64_t m, uint64_t k, int spes, float r, float sig, double *ratio);
int cb_extra_live(int id, uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2]);
size_t cb_extra_xsnap(int id, uint64_t n, uint64_t m, uint64_t k);
size_t cb_extra_ysnap(int id, uint64_t n, uint64_t m, uint64_t k);
void cb_extra_eas(int id, cb_ctrl_t *c, void *x, void *y, void *o, uint64_t n, uint64_t m, float r, float sig);

static const cb_task_info_t T01 = {
  "T01", 1, {1048576ull, 3145728ull, 0, 0}, 2,
  1000000ull, 3145728ull, 1, 30, 67108864ull, 0.f
};
static const cb_task_info_t T02 = {
  "T02", 2, {4194304ull, 0, 0, 0}, 1,
  1000000ull, 4194304ull, 1, 30, 67108864ull, 0.f
};
static const cb_task_info_t T03 = {
  "T03", 3, {2097152ull, 0, 0, 0}, 1,
  500000ull, 2097152ull, 1, 30, 67108864ull, 0.f
};
static const cb_task_info_t T04 = {
  "T04", 4, {512ull, 1024ull, 0, 0}, 2,
  256ull, 1024ull, 4, 60, 67108864ull, 0.f
};
static const cb_task_info_t T05 = {
  "T05", 5, {512ull, 0, 0, 0}, 1,
  128ull, 512ull, 4, 60, 67108864ull, 0.f
};
static const cb_task_info_t T06 = {
  "T06", 6, {1024ull, 4096ull, 0, 0}, 2,
  256ull, 8192ull, 1, 30, 67108864ull, 0.f
};
static const cb_task_info_t T07 = {
  "T07", 7, {2048ull, 0, 0, 0}, 1,
  512ull, 2048ull, 1, 30, 67108864ull, 0.f
};
static const cb_task_info_t T08 = {
  "T08", 8, {2097152ull, 0, 0, 0}, 1,
  500000ull, 2097152ull, 1, 30, 67108864ull, 0.f
};
static const cb_task_info_t T09 = {
  "T09", 9, {4194304ull, 0, 0, 0}, 1,
  1000000ull, 4194304ull, 1, 30, 67108864ull, 0.f
};
static const cb_task_info_t T10 = {
  "T10", 10, {1048576ull, 0, 0, 0}, 1,
  262144ull, 2097152ull, 1, 60, 67108864ull, 0.f
};
static const cb_task_info_t T11 = {
  "T11", 11, {16777216ull, 0, 0, 0}, 1,
  4000000ull, 16777216ull, 1, 30, 67108864ull, 0.f
};
static const cb_task_info_t T12 = {
  "T12", 12, {2048ull, 0, 0, 0}, 1,
  512ull, 2048ull, 4, 60, 67108864ull, 0.f
};
static const cb_task_info_t T13 = {
  "T13", 13, {4096ull, 0, 0, 0}, 1,
  1024ull, 8192ull, 4, 60, 67108864ull, 0.f
};
static const cb_task_info_t T14 = {
  "T14", 14, {131072ull, 0, 0, 0}, 1,
  32768ull, 131072ull, 1, 30, 67108864ull, 0.f
};
static const cb_task_info_t T15 = {
  "T15", 15, {1048576ull, 0, 0, 0}, 1,
  262144ull, 1048576ull, 1, 60, 67108864ull, 0.f
};

const cb_task_info_t *cb_task_lookup(const char *id) {
  if (strcmp(id, "T01") == 0) return &T01;
  if (strcmp(id, "T02") == 0) return &T02;
  if (strcmp(id, "T03") == 0) return &T03;
  if (strcmp(id, "T04") == 0) return &T04;
  if (strcmp(id, "T05") == 0) return &T05;
  if (strcmp(id, "T06") == 0) return &T06;
  if (strcmp(id, "T07") == 0) return &T07;
  if (strcmp(id, "T08") == 0) return &T08;
  if (strcmp(id, "T09") == 0) return &T09;
  if (strcmp(id, "T10") == 0) return &T10;
  if (strcmp(id, "T11") == 0) return &T11;
  if (strcmp(id, "T12") == 0) return &T12;
  if (strcmp(id, "T13") == 0) return &T13;
  if (strcmp(id, "T14") == 0) return &T14;
  if (strcmp(id, "T15") == 0) return &T15;
  return 0;
}

static const char *g_out;
static size_t sig_append_str(char *dst, size_t pos, size_t cap, const char *s) {
  while (*s && pos < cap) dst[pos++] = *s++;
  return pos;
}
static size_t sig_append_int(char *dst, size_t pos, size_t cap, int v) {
  char tmp[16];
  int n = 0;
  unsigned u;
  if (v < 0) { if (pos < cap) dst[pos++] = '-'; u = (unsigned)(-v); }
  else u = (unsigned)v;
  do { tmp[n++] = (char)('0' + (u % 10u)); u /= 10u; } while (u && n < 16);
  while (n > 0 && pos < cap) dst[pos++] = tmp[--n];
  return pos;
}
static void on_crash(int sig) {
  int fd;
  char buf[160];
  size_t n = 0;
  ssize_t w;
  n = sig_append_str(buf, n, sizeof buf, "signal ");
  n = sig_append_int(buf, n, sizeof buf, sig);
  n = sig_append_str(buf, n, sizeof buf, "\n");
  w = write(2, buf, n);
  (void)w;
  if (!g_out) _exit(1);
  n = 0;
  n = sig_append_str(buf, n, sizeof buf, "{\"schema\":\"cellbench.result.v1\",\"status\":\"fail_runtime\",\"reason\":\"signal ");
  n = sig_append_int(buf, n, sizeof buf, sig);
  n = sig_append_str(buf, n, sizeof buf, "\"}\n");
  fd = open(g_out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd >= 0) {
    w = write(fd, buf, n);
    (void)w;
    close(fd);
  }
  _exit(1);
}

static long mem_available_kb(void) {
  FILE *f = fopen("/proc/meminfo", "r");
  char line[256];
  long v = -1;
  if (!f) return -1;
  while (fgets(line, sizeof line, f)) {
    if (sscanf(line, "MemAvailable: %ld", &v) == 1) break;
  }
  fclose(f);
  return v;
}

static int count_spes(void) {
  DIR *d = opendir("/sys/devices/system/spu");
  struct dirent *de;
  int n = 0;
  if (!d) return -1;
  while ((de = readdir(d))) {
    unsigned idx;
    if (sscanf(de->d_name, "spu%u", &idx) == 1) n++;
  }
  closedir(d);
  return n;
}

static uint64_t mono_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void *map_pages(size_t need, size_t *mapped) {
  long ps = sysconf(_SC_PAGESIZE);
  size_t n;
  void *p;
  if (ps < 4096) ps = 4096;
  n = (need + (size_t)ps - 1) & ~((size_t)ps - 1);
  /* One writable pad page absorbs a SIMD over-read. The page after that is a guard. */
  p = mmap(0, n + 2 * (size_t)ps, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (p == MAP_FAILED) return 0;
  if (mprotect((char *)p + n + (size_t)ps, (size_t)ps, PROT_NONE) != 0) {
    munmap(p, n + 2 * (size_t)ps);
    return 0;
  }
  *mapped = n;
  return p;
}
static void unmap_pages(void *p, size_t mapped) {
  long ps = sysconf(_SC_PAGESIZE);
  if (!p) return;
  if (ps < 4096) ps = 4096;
  munmap(p, mapped + 2 * (size_t)ps);
}

static void poison(void *p, size_t n) {
  size_t i;
  unsigned char *b = p;
  uint32_t w = 0x7FC0DEADu;
  for (i = 0; i + 4 <= n; i += 4) memcpy(b + i, &w, 4);
}

static uint32_t sha_rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static void sha256_block(uint32_t st[8], const unsigned char blk[64]) {
  static const uint32_t K[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
  };
  uint32_t w[64], a, b, c, d, e, f, g, h, i;
  for (i = 0; i < 16; i++)
    w[i] = ((uint32_t)blk[i * 4] << 24) | ((uint32_t)blk[i * 4 + 1] << 16) | ((uint32_t)blk[i * 4 + 2] << 8) | blk[i * 4 + 3];
  for (; i < 64; i++) {
    uint32_t s0 = sha_rotr(w[i - 15], 7) ^ sha_rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = sha_rotr(w[i - 2], 17) ^ sha_rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  a = st[0]; b = st[1]; c = st[2]; d = st[3]; e = st[4]; f = st[5]; g = st[6]; h = st[7];
  for (i = 0; i < 64; i++) {
    uint32_t S1 = sha_rotr(e, 6) ^ sha_rotr(e, 11) ^ sha_rotr(e, 25);
    uint32_t ch = (e & f) ^ (~e & g);
    uint32_t t1 = h + S1 + ch + K[i] + w[i];
    uint32_t S0 = sha_rotr(a, 2) ^ sha_rotr(a, 13) ^ sha_rotr(a, 22);
    uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t t2 = S0 + maj;
    h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  st[0] += a; st[1] += b; st[2] += c; st[3] += d; st[4] += e; st[5] += f; st[6] += g; st[7] += h;
}
static int sha256_file(const char *path, char out[65]) {
  FILE *fp = fopen(path, "rb");
  uint32_t st[8] = { 0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au, 0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u };
  unsigned char blk[64];
  uint64_t n = 0;
  size_t got;
  int i;
  if (!fp) return -1;
  while ((got = fread(blk, 1, 64, fp)) == 64) { sha256_block(st, blk); n += 64; }
  if (ferror(fp)) { fclose(fp); return -1; }
  n += got;
  fclose(fp);
  {
    unsigned char last[64];
    uint64_t bits = n * 8ull;
    memset(last, 0, 64);
    if (got) memcpy(last, blk, got);
    last[got] = 0x80;
    if (got >= 56) { sha256_block(st, last); memset(last, 0, 64); }
    for (i = 0; i < 8; i++) last[63 - i] = (unsigned char)(bits >> (8 * i));
    sha256_block(st, last);
  }
  for (i = 0; i < 8; i++) sprintf(out + i * 8, "%08x", st[i]);
  out[64] = 0;
  return 0;
}
static int sha256_sums(const char *sumfile, const char *root) {
  FILE *fp = fopen(sumfile, "r");
  char line[1280];
  int nline = 0;
  if (!fp) return -1;
  while (fgets(line, sizeof line, fp)) {
    char hex[65], got[65], full[1100];
    char *path;
    int n = 0;
    size_t L;
    if (line[0] == '\n' || line[0] == '#') continue;
    if (sscanf(line, "%64s %n", hex, &n) != 1 || n <= 0 || strlen(hex) != 64) { fclose(fp); return -1; }
    path = line + n;
    if (*path == '*') path++;
    L = strlen(path);
    while (L && (path[L - 1] == '\n' || path[L - 1] == '\r')) path[--L] = 0;
    if (path[0] == '/') snprintf(full, sizeof full, "%s", path);
    else if (root) snprintf(full, sizeof full, "%s/%s", root, path);
    else { fclose(fp); return -1; }
    if (sha256_file(full, got) != 0 || strcmp(hex, got) != 0) { fclose(fp); return -1; }
    nline++;
  }
  if (ferror(fp) || nline == 0) { fclose(fp); return -1; }
  fclose(fp);
  return 0;
}

static uint64_t median5(uint64_t *v) {
  uint64_t a[5];
  int i, j;
  memcpy(a, v, sizeof a);
  for (i = 0; i < 5; i++)
    for (j = i + 1; j < 5; j++)
      if (a[j] < a[i]) { uint64_t t = a[i]; a[i] = a[j]; a[j] = t; }
  return a[2];
}

static double cv_pct(uint64_t *v, int n) {
  double mean = 0, var = 0;
  int i;
  for (i = 0; i < n; i++) mean += (double)v[i];
  mean /= n;
  if (mean == 0) return 0;
  for (i = 0; i < n; i++) {
    double d = (double)v[i] - mean;
    var += d * d;
  }
  var /= n;
  return 100.0 * sqrt(var) / mean;
}

static void pretouch(float *o, uint64_t n) {
  volatile float *p = o;
  uint64_t i;
  for (i = 0; i < n; i += 512) p[i] = 0.f;
  if (n) p[n - 1] = 0.f;
}

#define CB_BASE_SAMPLES 63
#define CB_BASE_MED 31
#define CB_BASE_CI_LO 23
#define CB_BASE_CI_HI 39
#define CB_BASE_PRIO -20

typedef struct {
  int task_id;
  float a, r, sig;
  float *x, *y, *o;
  uint64_t n, mdim, kdim;
} cb_base_args_t;

typedef struct {
  uint64_t med, lo, hi, min, max;
  uint64_t s[CB_BASE_SAMPLES];
  double cv;
  int ci_ok, fifo_ok;
} cb_base_stat_t;

static void base_run(const cb_base_args_t *A, int b1) {
  double sink;
  switch (A->task_id) {
  case 2:
    if (b1) cb_b1_sum(A->x, &sink, A->n); else cb_b0_sum(A->x, &sink, A->n);
    break;
  case 3:
    if (b1) cb_b1_dot((const double *)A->x, (const double *)A->y, &sink, A->n);
    else cb_b0_dot((const double *)A->x, (const double *)A->y, &sink, A->n);
    break;
  case 4:
    if (b1) cb_b1_gemm(A->x, A->y, A->o, A->mdim, A->n, A->kdim);
    else cb_b0_gemm(A->x, A->y, A->o, A->mdim, A->n, A->kdim);
    break;
  case 5:
    if (b1) cb_b1_dgemm((const double *)A->x, (const double *)A->y, (double *)A->o, A->mdim, A->n, A->kdim);
    else cb_b0_dgemm((const double *)A->x, (const double *)A->y, (double *)A->o, A->mdim, A->n, A->kdim);
    break;
  case 6:
    if (b1) cb_b1_fft(A->x, A->o, A->n, A->mdim); else cb_b0_fft(A->x, A->o, A->n, A->mdim);
    break;
  case 7:
    if (b1) cb_b1_conv(A->x, A->y, A->o, A->mdim, A->n); else cb_b0_conv(A->x, A->y, A->o, A->mdim, A->n);
    break;
  case 8:
    if (b1) cb_b1_fir(A->x, A->y, A->o, A->n); else cb_b0_fir(A->x, A->y, A->o, A->n);
    break;
  case 9: case 10: case 11: case 12: case 13: case 14: case 15:
    if (b1) cb_b1_extra(A->task_id, A->x, A->y, A->o, A->n, A->mdim, A->kdim, A->r, A->sig);
    else cb_b0_extra(A->task_id, A->x, A->y, A->o, A->n, A->mdim, A->kdim, A->r, A->sig);
    break;
  default:
    if (b1) cb_b1_saxpy(A->a, A->x, A->y, A->o, A->n); else cb_b0_saxpy(A->a, A->x, A->y, A->o, A->n);
    break;
  }
}

static void time_base(const cb_base_args_t *A, int b1, cb_base_stat_t *st) {
  uint64_t s[CB_BASE_SAMPLES];
  int i, j, old_nice, had_nice, pinned = 0;
  int single_thread = !(b1 && (A->task_id == 1 || A->task_id == 6 || A->task_id == 13 || A->task_id == 15));
  cpu_set_t old_aff, pin_aff;
  double med;
  errno = 0;
  old_nice = getpriority(PRIO_PROCESS, 0);
  had_nice = (errno == 0);
  st->fifo_ok = (setpriority(PRIO_PROCESS, 0, CB_BASE_PRIO) == 0);
  if (single_thread && sched_getaffinity(0, sizeof old_aff, &old_aff) == 0) {
    CPU_ZERO(&pin_aff);
    CPU_SET(0, &pin_aff);
    if (sched_setaffinity(0, sizeof pin_aff, &pin_aff) == 0) pinned = 1;
  }
  /* SCHED_OTHER + nice -20 avoids Linux RT-throttling stalls (50 ms/s under SCHED_FIFO). */
  base_run(A, b1);
  for (i = 0; i < CB_BASE_SAMPLES; i++) {
    uint64_t t0 = mono_ns();
    base_run(A, b1);
    s[i] = mono_ns() - t0;
  }
  if (pinned) sched_setaffinity(0, sizeof old_aff, &old_aff);
  if (had_nice) setpriority(PRIO_PROCESS, 0, old_nice);
  for (i = 0; i < CB_BASE_SAMPLES; i++)
    for (j = i + 1; j < CB_BASE_SAMPLES; j++)
      if (s[j] < s[i]) { uint64_t t = s[i]; s[i] = s[j]; s[j] = t; }
  st->med = s[CB_BASE_MED];
  st->lo = s[CB_BASE_CI_LO];
  st->hi = s[CB_BASE_CI_HI];
  st->min = s[0];
  st->max = s[CB_BASE_SAMPLES - 1];
  st->cv = cv_pct(s, CB_BASE_SAMPLES);
  med = (double)st->med;
  st->ci_ok = med > 0.0 && (med - (double)st->lo) <= 0.05 * med && ((double)st->hi - med) <= 0.05 * med;
  memcpy(st->s, s, sizeof s);
}

static void base_store(cb_result_t *r, int b1, const cb_base_stat_t *st) {
  r->base_samples = CB_BASE_SAMPLES;
  r->base_med_idx = CB_BASE_MED;
  r->base_ci_lo_idx = CB_BASE_CI_LO;
  r->base_ci_hi_idx = CB_BASE_CI_HI;
  r->base_prio = CB_BASE_PRIO;
  if (b1) {
    r->b1_ns = st->med; r->b1_cv = st->cv; r->b1_ci_lo = st->lo; r->b1_ci_hi = st->hi;
    r->b1_fifo = st->fifo_ok; r->b1_ci_ok = st->ci_ok;
  } else {
    r->b0_ns = st->med; r->b0_cv = st->cv; r->b0_ci_lo = st->lo; r->b0_ci_hi = st->hi;
    r->b0_fifo = st->fifo_ok; r->b0_ci_ok = st->ci_ok;
  }
}

/* A cache file is used only if task, n/m/k, the timing method string, the sha256 of this
 * cb-harness binary, of baseline_b0.c and of baseline_b1.o all match.
 * Evaluations read that cache and do not time B0 or B1. */
#define CB_BASE_METHOD "time_base;samples=63;warmup=1;sched=SCHED_OTHER;nice=-20;pin=st_cpu0;median=s31;ci95=s23..s39;gate=b1<b0&&(b1_cv<=5||b1_ci95_within_5pct);tries=3"
#define CB_CACHE_DIR "/opt/cellbench/baselines"
#define CB_B0_SRC "/opt/cellbench/harness/ppe/baseline_b0.c"
#define CB_B1_OBJ "/opt/cellbench/harness/ppe/baseline_b1.o"

/* Hidden mode reads one line of harness/hidden_sizes.tsv.
 * Line format: task n m k. GEMM: C is m x n, inner k. T06: n = N points, m = batches, k = N.
 * T07: n = W, m = H, k = W. Others: m = k = n. */
#define CB_HIDDEN_FILE "/opt/cellbench/harness/hidden_sizes.tsv"
#define CB_HIDDEN_MAX 32
typedef struct { uint64_t n, m, k; } cb_hsize_t;
static int hsize_ok(const cb_task_info_t *t, const cb_hsize_t *h) {
  uint64_t lo = t->hidden_min, hi = t->hidden_max, al = t->align > 1 ? t->align : 1;
  switch (t->task_id) {
  case 4: case 5:
    return h->n >= lo && h->n <= hi && h->m >= lo && h->m <= hi && h->k >= lo && h->k <= hi &&
           h->n % al == 0 && h->m % al == 0 && h->k % al == 0;
  case 6:
    return h->n >= 256 && h->n <= 8192 && (h->n & (h->n - 1)) == 0 &&
           h->m >= 64 && h->m <= 1048576ull / h->n && h->k == h->n;
  case 7:
    return h->n >= 512 && h->n <= 2048 && h->m >= 512 && h->m <= 2048 && h->k == h->n;
  case 12:
    return h->n >= 512 && h->n <= 2048 && h->m >= 512 && h->m <= 2048 &&
           h->n % 4 == 0 && h->m % 4 == 0 && h->k == h->n;
  case 14:
    return h->n >= 32768 && h->n <= 131072 && h->m >= 1 && h->m <= 32 && h->k == h->n;
  default:
    return h->n >= lo && h->n <= hi && h->m == h->n && h->k == h->n && h->n % al == 0;
  }
}
static int hidden_set(const cb_task_info_t *t, cb_hsize_t *hs) {
  FILE *f = fopen(CB_HIDDEN_FILE, "r");
  char line[256];
  int c = 0;
  if (!f) return -1;
  while (fgets(line, sizeof line, f)) {
    char id[16];
    unsigned long long n, m, k;
    if (line[0] == '#' || line[0] == '\n') continue;
    if (sscanf(line, "%15s %llu %llu %llu", id, &n, &m, &k) != 4) { fclose(f); return -1; }
    if (strcmp(id, t->id) != 0) continue;
    if (c >= CB_HIDDEN_MAX) { fclose(f); return -1; }
    hs[c].n = n; hs[c].m = m; hs[c].k = k;
    if (!hsize_ok(t, &hs[c])) { fclose(f); return -1; }
    c++;
  }
  fclose(f);
  return c;
}

typedef struct { char exe[65], b0src[65], b1obj[65]; } cb_ident_t;
static int cb_ident(cb_ident_t *id) {
  char p[64];
  memset(id, 0, sizeof *id);
  snprintf(p, sizeof p, "/proc/%d/exe", (int)getpid());
  if (sha256_file(p, id->exe) != 0) return -1;
  if (sha256_file(CB_B0_SRC, id->b0src) != 0) return -1;
  if (sha256_file(CB_B1_OBJ, id->b1obj) != 0) return -1;
  return 0;
}

static void cache_path(char *buf, size_t len, const cb_task_info_t *t, uint64_t n, uint64_t m, uint64_t k) {
  snprintf(buf, len, CB_CACHE_DIR "/%s_n%llu_m%llu_k%llu.json", t->id,
           (unsigned long long)n, (unsigned long long)m, (unsigned long long)k);
}

static int cache_write(const char *path, const cb_task_info_t *t, uint64_t n, uint64_t m, uint64_t k,
                       const cb_ident_t *id, int attempts, const cb_base_stat_t *b0, const cb_base_stat_t *b1) {
  char tmp[400], ts[64];
  FILE *f;
  int i, w;
  time_t now = time(NULL);
  struct tm tm;
  localtime_r(&now, &tm);
  strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S%z", &tm);
  mkdir(CB_CACHE_DIR, 0755);
  if ((size_t)snprintf(tmp, sizeof tmp, "%s.tmp.%d", path, (int)getpid()) >= sizeof tmp) return -1;
  f = fopen(tmp, "w");
  if (!f) return -1;
  fprintf(f, "{\"schema\":\"cellbench.baseline_cache.v1\",\n\"task\":\"%s\",\n\"n\":%llu,\n\"m\":%llu,\n\"k\":%llu,\n",
          t->id, (unsigned long long)n, (unsigned long long)m, (unsigned long long)k);
  fprintf(f, "\"method\":\"%s\",\n\"harness_version\":\"%s\",\n\"harness_sha256\":\"%s\",\n", CB_BASE_METHOD, CB_VERSION, id->exe);
  fprintf(f, "\"baseline_b0_src_sha256\":\"%s\",\n\"baseline_b1_obj_sha256\":\"%s\",\n\"attempts\":%d,\n", id->b0src, id->b1obj, attempts);
  for (w = 0; w < 2; w++) {
    const cb_base_stat_t *st = w ? b1 : b0;
    const char *p = w ? "b1" : "b0";
    fprintf(f, "\"%s_median_ns\":%llu,\n\"%s_cv_pct\":%.6f,\n\"%s_ci95_lo_ns\":%llu,\n\"%s_ci95_hi_ns\":%llu,\n",
            p, (unsigned long long)st->med, p, st->cv, p, (unsigned long long)st->lo, p, (unsigned long long)st->hi);
    fprintf(f, "\"%s_ci95_ok\":%d,\n\"%s_fifo_ok\":%d,\n\"%s_min_ns\":%llu,\n\"%s_max_ns\":%llu,\n\"%s_samples_ns\":[",
            p, st->ci_ok, p, st->fifo_ok, p, (unsigned long long)st->min, p, (unsigned long long)st->max, p);
    for (i = 0; i < CB_BASE_SAMPLES; i++) fprintf(f, "%s%llu", i ? "," : "", (unsigned long long)st->s[i]);
    fprintf(f, "],\n");
  }
  fprintf(f, "\"timestamp\":\"%s\"}\n", ts);
  if (fclose(f) != 0) { unlink(tmp); return -1; }
  if (chmod(tmp, 0444) != 0 || rename(tmp, path) != 0) { unlink(tmp); return -1; }
  return 0;
}

static const char *jfind(const char *buf, const char *key) {
  char pat[80];
  const char *p;
  snprintf(pat, sizeof pat, "\"%s\":", key);
  p = strstr(buf, pat);
  return p ? p + strlen(pat) : 0;
}
static int jstr_eq(const char *buf, const char *key, const char *want) {
  const char *p = jfind(buf, key);
  size_t l = strlen(want);
  if (!p || *p != '"') return 0;
  return strncmp(p + 1, want, l) == 0 && p[1 + l] == '"';
}
static int ju64(const char *buf, const char *key, uint64_t *v) {
  const char *p = jfind(buf, key);
  char *e;
  if (!p) return -1;
  *v = strtoull(p, &e, 10);
  return e == p ? -1 : 0;
}
static int jdbl(const char *buf, const char *key, double *v) {
  const char *p = jfind(buf, key);
  char *e;
  if (!p) return -1;
  *v = strtod(p, &e);
  return e == p ? -1 : 0;
}
static int jstat(const char *buf, const char *pre, cb_base_stat_t *st) {
  char k[48];
  uint64_t v;
  const char *p;
  char *e;
  int i;
  double med;
  memset(st, 0, sizeof *st);
#define CB_J64(name, dst) do { snprintf(k, sizeof k, "%s_" name, pre); if (ju64(buf, k, &v) != 0) return -1; dst = v; } while (0)
  CB_J64("median_ns", st->med);
  CB_J64("ci95_lo_ns", st->lo);
  CB_J64("ci95_hi_ns", st->hi);
  CB_J64("min_ns", st->min);
  CB_J64("max_ns", st->max);
  CB_J64("ci95_ok", st->ci_ok);
  CB_J64("fifo_ok", st->fifo_ok);
#undef CB_J64
  snprintf(k, sizeof k, "%s_cv_pct", pre);
  if (jdbl(buf, k, &st->cv) != 0) return -1;
  snprintf(k, sizeof k, "%s_samples_ns", pre);
  p = jfind(buf, k);
  if (!p || *p != '[') return -1;
  p++;
  for (i = 0; i < CB_BASE_SAMPLES; i++) {
    st->s[i] = strtoull(p, &e, 10);
    if (e == p) return -1;
    p = e;
    if (i + 1 < CB_BASE_SAMPLES) { if (*p != ',') return -1; p++; }
    if (i && st->s[i] < st->s[i - 1]) return -1;
  }
  if (*p != ']') return -1;
  /* Recompute from the samples so the summary cannot disagree with them. */
  if (st->med != st->s[CB_BASE_MED] || st->lo != st->s[CB_BASE_CI_LO] || st->hi != st->s[CB_BASE_CI_HI] ||
      st->min != st->s[0] || st->max != st->s[CB_BASE_SAMPLES - 1]) return -1;
  med = (double)st->med;
  if (st->ci_ok != (med > 0.0 && (med - (double)st->lo) <= 0.05 * med && ((double)st->hi - med) <= 0.05 * med)) return -1;
  if (fabs(cv_pct(st->s, CB_BASE_SAMPLES) - st->cv) > 1e-3) return -1;
  return 0;
}

static int cache_read(const char *path, const cb_task_info_t *t, uint64_t n, uint64_t m, uint64_t k,
                      const cb_ident_t *id, cb_base_stat_t *b0, cb_base_stat_t *b1,
                      const char **why, char sha[65]) {
  static char buf[16384];
  FILE *f = fopen(path, "r");
  size_t len;
  uint64_t v;
  memset(sha, 0, 65);
  if (!f) { *why = "missing"; return -1; }
  len = fread(buf, 1, sizeof buf - 1, f);
  if (!feof(f)) { fclose(f); *why = "too large"; return -1; }
  fclose(f);
  buf[len] = 0;
  if (!jstr_eq(buf, "schema", "cellbench.baseline_cache.v1")) { *why = "schema"; return -1; }
  if (!jstr_eq(buf, "task", t->id)) { *why = "task"; return -1; }
  if (ju64(buf, "n", &v) != 0 || v != n || ju64(buf, "m", &v) != 0 || v != m || ju64(buf, "k", &v) != 0 || v != k) { *why = "size"; return -1; }
  if (!jstr_eq(buf, "method", CB_BASE_METHOD)) { *why = "stale method"; return -1; }
  if (!jstr_eq(buf, "harness_sha256", id->exe)) { *why = "stale harness binary"; return -1; }
  if (!jstr_eq(buf, "baseline_b0_src_sha256", id->b0src)) { *why = "stale baseline_b0.c"; return -1; }
  if (!jstr_eq(buf, "baseline_b1_obj_sha256", id->b1obj)) { *why = "stale baseline_b1.o"; return -1; }
  if (jstat(buf, "b0", b0) != 0 || jstat(buf, "b1", b1) != 0) { *why = "bad samples"; return -1; }
  if (!(b1->med < b0->med && (b1->cv <= 5.0 || b1->ci_ok))) { *why = "gate"; return -1; }
  if (sha256_file(path, sha) != 0) { *why = "hash"; return -1; }
  return 0;
}

static void usage(void) {
  fprintf(stderr, "cb-harness --task T01 --kernel ELF --mode public|hidden|baseline|calibrate --spes N --out JSON [--size-index i] [--hidden-index j (calibrate only)] [--baseline B0|B1|B2]\n");
}

static void poison_live(const cb_rec *R, void *o, uint64_t n, uint64_t m, uint64_t k, int spes) {
  size_t off[2], len[2];
  int ns = 0, i;
  if (R->poison_o) { R->poison_o(o, n, m, k, spes); return; }
  R->live(n, m, k, off, len, &ns);
  for (i = 0; i < ns && i < 2; i++) poison((unsigned char *)o + off[i], len[i]);
}
static int poison_left_live(const cb_rec *R, const void *o, uint64_t n, uint64_t m, uint64_t k, int spes) {
  size_t off[2], len[2];
  int ns = 0, i;
  if (R->poison_check_o) return R->poison_check_o(o, n, m, k, spes);
  R->live(n, m, k, off, len, &ns);
  for (i = 0; i < ns && i < 2; i++)
    if (cb_poison_left((const unsigned char *)o + off[i], len[i])) return 1;
  return 0;
}
static int inputs_changed(const cb_rec *R, const void *x, const void *x0, const void *y, const void *y0,
                          uint64_t n, uint64_t m, uint64_t k) {
  size_t xs = 0, ys = 0;
  R->snap(n, m, k, &xs, &ys);
  if (xs && memcmp(x, x0, xs) != 0) return 1;
  if (ys && memcmp(y, y0, ys) != 0) return 1;
  return 0;
}

int main(int argc, char **argv) {
  const char *task_s = 0, *kernel = 0, *mode = 0, *out = 0, *baseline = "B1";
  int spes = 6, size_index = 0, hidden_index = -1, calibrate = 0, i, s, rep;
  const cb_task_info_t *task;
  const cb_rec *R = 0;
  cb_ctx ctx;
  uint64_t n = 0, mdim = 0, kdim = 0, seed_pack[4], timed[5];
  float *x = 0, *y = 0, *o = 0, *x0 = 0, *y0 = 0;
  size_t xlen = 0, ylen = 0, olen = 0, x0len = 0, y0len = 0;
  cb_ctrl_t *ctrl = 0;
  cb_status_t *st = 0;
  cb_spe_t spe[6];
  spe_program_handle_t *prog = 0;
  cb_result_t result;
  char kernel_sha[65], manifest_sha[65], tc_sha[65], spe_sha[65];
  long mem_kb;
  int failed = 0;
  const char *fail_status = "pass";
  char reason[128];

  reason[0] = 0;
  memset(&result, 0, sizeof result);
  result.hidden_index = -1;
  result.base_source = "none";
  memset(spe, 0, sizeof spe);
  signal(SIGBUS, on_crash);
  signal(SIGSEGV, on_crash);
  for (i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--task") && i + 1 < argc) task_s = argv[++i];
    else if (!strcmp(argv[i], "--kernel") && i + 1 < argc) kernel = argv[++i];
    else if (!strcmp(argv[i], "--mode") && i + 1 < argc) mode = argv[++i];
    else if (!strcmp(argv[i], "--spes") && i + 1 < argc) spes = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    else if (!strcmp(argv[i], "--size-index") && i + 1 < argc) size_index = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--baseline") && i + 1 < argc) baseline = argv[++i];
    else if (!strcmp(argv[i], "--hidden-index") && i + 1 < argc) hidden_index = atoi(argv[++i]);
    else { usage(); return 2; }
  }
  g_out = out;
  if (!task_s || !mode || !out || spes < 1 || spes > 6) { usage(); return 2; }
  calibrate = !strcmp(mode, "calibrate");
  if (strcmp(mode, "baseline") != 0 && !calibrate && !kernel) { usage(); return 2; }
  if (hidden_index >= 0 && !calibrate) { usage(); return 2; }
  task = cb_task_lookup(task_s);
  if (!task) { fprintf(stderr, "unknown task\n"); return 2; }
  R = cb_rec_get((int)task->task_id);
  if (!R) { fprintf(stderr, "unknown task\n"); return 2; }
  if (count_spes() < spes) {
    result.status = "fail_env"; result.reason = "spu count"; result.task = task->id;
    result.mode = mode; result.spe_count = spes; result.mem_kb = mem_available_kb();
    cb_json_write(out, &result); return 75;
  }
  mem_kb = mem_available_kb();
  if (cb_rng_from_getrandom(seed_pack) != 0) {
    result.status = "fail_env"; result.reason = "getrandom"; result.task = task->id;
    result.mode = mode; result.spe_count = spes; result.mem_kb = mem_kb;
    cb_json_write(out, &result); return 75;
  }
  cb_rng_seed(seed_pack[0], seed_pack[1], seed_pack[2], seed_pack[3]);
  if (!strcmp(mode, "hidden") || (calibrate && hidden_index >= 0)) {
    cb_hsize_t hs[CB_HIDDEN_MAX];
    int hc = hidden_set(task, hs), hj;
    if (hc <= 0) { fprintf(stderr, "no valid hidden set in " CB_HIDDEN_FILE "\n"); return 2; }
    if (calibrate) {
      if (hidden_index >= hc) { fprintf(stderr, "hidden-index out of range\n"); return 65; }
      hj = hidden_index;
    } else {
      int elig[CB_HIDDEN_MAX], ne = 0, e;
      for (e = 0; e < hc; e++) {
        if (task->align == 1 && task->task_id != 6 && (hs[e].n % 4ull) == 0) continue;
        elig[ne++] = e;
      }
      if (ne <= 0) { fprintf(stderr, "no hidden size with a tail\n"); return 2; }
      hj = elig[(int)(cb_rng_u64() % (uint64_t)ne)];
    }
    n = hs[hj].n; mdim = hs[hj].m; kdim = hs[hj].k;
    result.hidden_index = hj;
  } else {
    if (size_index < 0 || size_index >= task->n_public) { fprintf(stderr, "bad size-index\n"); return calibrate ? 65 : 2; }
    n = task->public_sizes[size_index];
    mdim = n; kdim = n;
    if (R->public_dim) R->public_dim(size_index, &n, &mdim, &kdim);
  }
  result.n = n; result.dim_m = mdim; result.dim_k = kdim;
  {
    uint64_t need = R->need(n, mdim, kdim);
    if (need > task->max_buffer_bytes ||
        mem_kb < 0 || (uint64_t)mem_kb * 1024ull < need + 40ull * 1024ull * 1024ull) {
    result.status = "fail_env"; result.reason = "memory"; result.task = task->id;
    result.mode = mode; result.spe_count = spes; result.n = n; result.mem_kb = mem_kb;
    cb_json_write(out, &result); return 75;
    }
  }
  {
    size_t nbytes, ybytes, obytes, xs_need = 0, ys_need = 0;
    R->bufs(n, mdim, kdim, &nbytes, &ybytes, &obytes);
    R->snap(n, mdim, kdim, &xs_need, &ys_need);
    x = map_pages(nbytes, &xlen);
    y = map_pages(ybytes, &ylen);
    o = map_pages(obytes, &olen);
    x0 = map_pages(xs_need ? nbytes : 4096, &x0len);
    y0 = map_pages(ys_need ? ybytes : 4096, &y0len);
  }
  ctrl = 0; st = 0;
  if (posix_memalign((void **)&ctrl, 128, sizeof(cb_ctrl_t) * (size_t)spes) != 0) ctrl = 0;
  if (posix_memalign((void **)&st, 128, sizeof(cb_status_t) * (size_t)spes) != 0) st = 0;
  if (!x || !y || !o || !x0 || !y0 || !ctrl || !st) {
    result.status = "fail_env"; result.reason = "alloc"; result.task = task->id;
    result.mode = mode; result.spe_count = spes; result.n = n; result.mem_kb = mem_kb;
    cb_json_write(out, &result); return 75;
  }
  memset(kernel_sha, 0, sizeof kernel_sha);
  memset(manifest_sha, 0, sizeof manifest_sha);
  memset(tc_sha, 0, sizeof tc_sha);
  memset(spe_sha, 0, sizeof spe_sha);
  if (kernel) sha256_file(kernel, kernel_sha);
  sha256_file("/opt/cellbench/harness/MANIFEST.sha256", manifest_sha);
  sha256_file("/opt/cellbench/toolchain/libexec/gcc/spu/9.5.0/cc1", tc_sha);
  sha256_file("/opt/cellbench/libspe2/lib/libspe2.so.2.2.80", spe_sha);
  result.task = task->id; result.mode = mode; result.spe_count = spes; result.n = n;
  result.mem_kb = mem_kb; result.kernel_sha = kernel_sha; result.manifest_sha = manifest_sha;
  result.toolchain_sha = tc_sha; result.libspe2_sha = spe_sha;
  result.harness_ok = sha256_sums("/opt/cellbench/harness/MANIFEST.sha256", "/opt/cellbench/harness") == 0
      && sha256_sums("/opt/cellbench/RUNTIME.sha256", 0) == 0;
  result.nseeds = 0; result.nruns = 0;
  if (!result.harness_ok) {
    result.status = "fail_harness_tampered"; result.reason = "manifest";
    cb_json_write(out, &result);
    fprintf(stderr, "fail_harness_tampered\n");
    return 3;
  }

  {
    int attempt, stable = 0;
    float ba = cb_rand_f32();
    cb_base_args_t bargs;
    cb_base_stat_t b0st, b1st;
    memset(&ctx, 0, sizeof ctx);
    ctx.reason = reason;
    ctx.reason_n = sizeof reason;
    ctx.x = x; ctx.y = y; ctx.o = o; ctx.x0 = x0; ctx.y0 = y0;
    ctx.n = n; ctx.m = mdim; ctx.k = kdim;
    ctx.task = R->id;
    ctx.turn = result.hidden_index >= 0 ? result.hidden_index : size_index;
    ctx.a = ba;
    ctx.spes = spes;
    if (R->touch) pretouch(o, n);
    R->fill(&ctx, 0);
    memset(&b0st, 0, sizeof b0st);
    memset(&b1st, 0, sizeof b1st);
    bargs.task_id = (int)task->task_id; bargs.a = ba;
    bargs.r = ctx.r; bargs.sig = ctx.sig;
    bargs.x = x; bargs.y = y; bargs.o = o;
    bargs.n = n; bargs.mdim = mdim; bargs.kdim = kdim;
    if (strcmp(mode, "baseline") == 0) {
      int b1 = strcmp(baseline, "B0") != 0;
      time_base(&bargs, b1, b1 ? &b1st : &b0st);
      base_store(&result, b1, b1 ? &b1st : &b0st);
      result.status = "pass"; result.reason = "";
      result.time_ns_median = b1 ? b1st.med : b0st.med;
      cb_json_write(out, &result);
      return 0;
    }
    {
      static char cpath[320];
      static char csha[65];
      const char *why = "";
      cb_ident_t ident;
      cache_path(cpath, sizeof cpath, task, n, mdim, kdim);
      result.base_cache_file = cpath;
      if (cb_ident(&ident) != 0) {
        result.status = "fail_env"; result.reason = "baseline ident";
        cb_json_write(out, &result);
        return 75;
      }
      if (calibrate) {
        if (cache_read(cpath, task, n, mdim, kdim, &ident, &b0st, &b1st, &why, csha) == 0) {
          base_store(&result, 0, &b0st);
          base_store(&result, 1, &b1st);
          result.base_source = "cache"; result.base_cache_sha = csha;
          result.status = "pass"; result.reason = "already cached";
          cb_json_write(out, &result);
          return 0;
        }
        for (attempt = 0; attempt < 3 && !stable; attempt++) {
          time_base(&bargs, 0, &b0st);
          time_base(&bargs, 1, &b1st);
          base_store(&result, 0, &b0st);
          base_store(&result, 1, &b1st);
          if (b1st.med < b0st.med && (b1st.cv <= 5.0 || b1st.ci_ok)) stable = 1;
        }
        result.base_attempts = attempt;
        result.base_source = "measured";
        if (!stable) {
          result.status = "fail_env"; result.reason = "baseline noisy";
          cb_json_write(out, &result);
          return 75;
        }
        if (cache_write(cpath, task, n, mdim, kdim, &ident, attempt, &b0st, &b1st) != 0 ||
            sha256_file(cpath, csha) != 0) {
          result.status = "fail_env"; result.reason = "baseline cache write";
          cb_json_write(out, &result);
          return 75;
        }
        result.base_cache_sha = csha;
        result.status = "pass"; result.reason = "calibrated";
        cb_json_write(out, &result);
        return 0;
      }
      if (cache_read(cpath, task, n, mdim, kdim, &ident, &b0st, &b1st, &why, csha) != 0) {
        result.status = "fail_env"; result.reason = "baseline not cached"; result.base_cache_detail = why;
        result.base_source = "none";
        cb_json_write(out, &result);
        fprintf(stderr, "baseline not cached: %s (%s)\n", why, cpath);
        return 75;
      }
      base_store(&result, 0, &b0st);
      base_store(&result, 1, &b1st);
      result.base_source = "cache"; result.base_cache_sha = csha;
    }
    poison_live(R, o, n, mdim, kdim, spes);
  }

  prog = spe_image_open(kernel);
  if (!prog) {
    result.status = "fail_runtime"; result.reason = "spe_image_open"; result.task = task->id;
    result.mode = mode; result.spe_count = spes; result.n = n;
    cb_json_write(out, &result); return 1;
  }
  for (s = 0; s < spes; s++) {
    memset(&ctrl[s], 0, sizeof ctrl[s]);
    ctrl[s].magic = CB_MAGIC;
    ctrl[s].version = 1;
    ctrl[s].task_id = task->task_id;
    ctrl[s].spe_index = (uint32_t)s;
    ctrl[s].spe_count = (uint32_t)spes;
    spe[s].ctx = spe_context_create(0, NULL);
    if (!spe[s].ctx || spe_program_load(spe[s].ctx, prog) != 0) {
      result.status = "fail_runtime"; result.reason = "spe load"; result.task = task->id;
      result.mode = mode; result.spe_count = spes; result.n = n;
      cb_json_write(out, &result); return 1;
    }
    spe[s].argp = &ctrl[s];
    if (cb_spe_launch(&spe[s]) != 0) {
      result.status = "fail_runtime"; result.reason = "spe launch"; result.task = task->id;
      result.mode = mode; result.spe_count = spes; result.n = n;
      cb_json_write(out, &result); return 1;
    }
  }
  for (s = 0; s < spes; s++) {
    unsigned int msg = 0;
    if (cb_spe_wait_mbox(&spe[s], &msg, 10000000000ull) != 0 || msg != CB_MSG_READY) {
      snprintf(reason, sizeof reason, "ready timeout spe %d", s);
      result.status = "fail_timeout"; result.reason = reason; result.task = task->id;
      result.mode = mode; result.spe_count = spes; result.n = n;
      cb_json_write(out, &result);
      _exit(124);
    }
  }

  for (rep = 0; rep < 8 && !failed; rep++) {
    const char *kind = rep == 0 ? "warmup" : rep < 6 ? "timed" : rep == 6 ? "perturbed" : "structured";
    uint64_t rs[4], t0, t1;
    float a;
    int pass = 1;
    double max_ratio = 0;
    unsigned int go;
    cb_rng_from_getrandom(rs);
    cb_rng_seed(rs[0], rs[1], rs[2], rs[3]);
    a = cb_rand_f32();
    ctx.a = a;
    ctx.spes = spes;
    ctx.n = n; ctx.m = mdim; ctx.k = kdim;
    ctx.x = x; ctx.y = y; ctx.o = o; ctx.x0 = x0; ctx.y0 = y0;
    R->fill(&ctx, rep);
    poison_live(R, o, n, mdim, kdim, spes);
    {
      size_t xs = 0, ys = 0;
      R->snap(n, mdim, kdim, &xs, &ys);
      if (xs) memcpy(x0, x, xs);
      if (ys) memcpy(y0, y, ys);
      if ((xs && mprotect(x0, x0len, PROT_NONE) != 0) ||
          (ys && mprotect(y0, y0len, PROT_NONE) != 0)) {
        snprintf(reason, sizeof reason, "mprotect shadow");
        fail_status = "fail_env"; failed = 1; break;
      }
    }
    memset(st, 0, sizeof(cb_status_t) * (size_t)spes);
    for (s = 0; s < spes; s++) {
      memset(&ctrl[s], 0, sizeof ctrl[s]);
      ctrl[s].magic = CB_MAGIC; ctrl[s].version = 1; ctrl[s].task_id = task->task_id;
      ctrl[s].spe_index = (uint32_t)s; ctrl[s].spe_count = (uint32_t)spes; ctrl[s].rep = (uint32_t)rep;
      ctrl[s].nonce = rs[0] ^ (0xC0FFEEULL * (uint64_t)(s + 1));
      ctrl[s].n = n; ctrl[s].m = mdim; ctrl[s].k = kdim; ctrl[s].ea_in[0] = (uint64_t)(uintptr_t)x;
      ctrl[s].ea_in[1] = (uint64_t)(uintptr_t)y;
      ctrl[s].ea_out[0] = (uint64_t)(uintptr_t)o;
      ctrl[s].ea_status = (uint64_t)(uintptr_t)st;
      ctrl[s].fparam[0] = a;
      if (R->id >= 9) cb_extra_eas(R->id, &ctrl[s], x, y, o, n, mdim, ctx.r, ctx.sig);
      ctrl[s].out_bytes[0] = R->out0(n, mdim, kdim);
      ctrl[s].out_bytes[1] = R->out1 ? R->out1(n, mdim, kdim) : 0;
      {
        int k;
        for (k = 0; k < spes; k++)
          ctrl[s].ea_ls[k] = (uint64_t)(uintptr_t)spe_ls_area_get(spe[k].ctx);
      }
    }
    __asm__ volatile("sync" ::: "memory");
    t0 = mono_ns();
    go = CB_MSG_GO | (unsigned int)rep;
    for (s = 0; s < spes; s++) {
      if (cb_spe_send(&spe[s], go) != 0) {
        snprintf(reason, sizeof reason, "go send spe %d", s);
        fail_status = "fail_runtime"; failed = 1; break;
      }
    }
    {
      uint64_t deadline = t0 + (uint64_t)task->timeout_s * 1000000000ull;
      for (s = 0; s < spes && !failed; s++) {
        unsigned int msg = 0;
        uint64_t now = mono_ns();
        uint64_t rem = now < deadline ? deadline - now : 0;
        if (cb_spe_wait_mbox(&spe[s], &msg, rem) != 0) {
          snprintf(reason, sizeof reason, "timeout spe %d rep %d", s, rep);
          result.status = "fail_timeout"; result.reason = reason; result.task = task->id;
          result.mode = mode; result.spe_count = spes; result.n = n; result.nruns = rep;
          cb_json_write(out, &result);
          _exit(124);
        }
        if (msg != (CB_MSG_DONE | (unsigned int)rep)) {
          snprintf(reason, sizeof reason, "bad done 0x%x", msg);
          fail_status = "fail_runtime"; failed = 1; break;
        }
      }
    }
    t1 = mono_ns();
    __asm__ volatile("sync" ::: "memory");
    {
      size_t xs = 0, ys = 0;
      R->snap(n, mdim, kdim, &xs, &ys);
      if ((xs && mprotect(x0, x0len, PROT_READ | PROT_WRITE) != 0) ||
          (ys && mprotect(y0, y0len, PROT_READ | PROT_WRITE) != 0)) {
        snprintf(reason, sizeof reason, "mprotect restore");
        fail_status = "fail_env"; failed = 1; break;
      }
    }
    if (failed) break;
    if (inputs_changed(R, x, x0, y, y0, n, mdim, kdim)) {
      snprintf(reason, sizeof reason, "input modified");
      fail_status = "fail_input_modified"; pass = 0; failed = 1;
    }
    for (s = 0; s < spes; s++) {
      uint64_t expect = ctrl[s].nonce ^ 0x5A5A5A5A5A5A5A5AULL ^ (uint64_t)s;
      if (st[s].nonce_echo != expect || st[s].magic_end != CB_MAGIC_END ||
          st[s].rep != (uint32_t)rep || st[s].kernel_rc != 0) {
        snprintf(reason, sizeof reason, "nonce/magic spe %d", s);
        fail_status = "fail_nonce"; pass = 0; failed = 1; break;
      }
    }
    if (!failed && poison_left_live(R, o, n, mdim, kdim, spes)) {
      snprintf(reason, sizeof reason, "poison remains");
      fail_status = "fail_poison"; pass = 0; failed = 1;
    }
    if (!failed) {
      ctx.failed = 0;
      ctx.pass = pass;
      ctx.max_ratio = max_ratio;
      ctx.spes = spes;
      ctx.a = a;
      R->check(&ctx);
      if (ctx.failed) {
        fail_status = ctx.fail ? ctx.fail : "fail_correct";
        failed = 1;
        pass = ctx.pass;
      }
      if (ctx.max_ratio > max_ratio) max_ratio = ctx.max_ratio;
    }
    {
      cb_run_json_t *u = &result.runs[result.nruns++];
      u->kind = kind; u->seed = rs[0]; u->a = a; u->ns = t1 - t0; u->pass = pass;
      u->max_err_over_bound = max_ratio;
      for (s = 0; s < spes; s++) u->dec_ticks[s] = st[s].dec_ticks;
      if (rep >= 1 && rep <= 5) timed[rep - 1] = u->ns;
      result.seeds[result.nseeds++] = rs[0];
    }
  }

  for (s = 0; s < spes; s++) {
    if (spe[s].ctx) cb_spe_send(&spe[s], CB_MSG_QUIT);
  }
  for (s = 0; s < spes; s++) {
    if (spe[s].th) pthread_join(spe[s].th, 0);
  }
  if (!failed) {
    for (s = 0; s < spes; s++) {
      if (spe[s].stop.stop_reason != SPE_EXIT || spe[s].rc != 0) {
        snprintf(reason, sizeof reason, "stopinfo spe %d reason %u rc %d", s, spe[s].stop.stop_reason, spe[s].rc);
        fail_status = "fail_runtime"; failed = 1; break;
      }
    }
  }
  for (s = 0; s < spes; s++) {
    if (spe[s].ctx) spe_context_destroy(spe[s].ctx);
  }
  if (prog) spe_image_close(prog);

  result.status = failed ? fail_status : "pass";
  result.reason = reason;
  if (!failed) {
    uint64_t mn = timed[0], mx = timed[0];
    double sec;
    for (i = 0; i < 5; i++) { if (timed[i] < mn) mn = timed[i]; if (timed[i] > mx) mx = timed[i]; }
    result.time_ns_min = mn; result.time_ns_max = mx; result.time_ns_median = median5(timed);
    result.cv_pct = cv_pct(timed, 5);
    if (result.time_ns_median) {
      double flops = 0, bytes = 0, peak = 153.6, att, intensity;
      result.speedup_b0 = (double)result.b0_ns / (double)result.time_ns_median;
      result.speedup_b1 = (double)result.b1_ns / (double)result.time_ns_median;
      sec = (double)result.time_ns_median / 1e9;
      R->roof(n, mdim, kdim, &flops, &bytes, &peak);
      if (sec > 0.0 && flops > 0.0) {
        result.gflops = flops / sec / 1e9;
        result.gbytes = bytes / sec / 1e9;
        intensity = bytes > 0.0 ? flops / bytes : 0.0;
        att = intensity * 25.6;
        if (att > peak) att = peak;
        if (att > 0.0) result.roofline_pct = 100.0 * result.gflops / att;
      }
    }
  }
  cb_json_write(out, &result);
  unmap_pages(x, xlen); unmap_pages(y, ylen); unmap_pages(o, olen);
  unmap_pages(x0, x0len); unmap_pages(y0, y0len);
  free(ctrl); free(st);
  return failed ? 1 : 0;
}
