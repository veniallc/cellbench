#include "cb_rng.h"
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/random.h>
#endif

static uint64_t s[4];

static uint64_t rotl(uint64_t x, int k) {
  return (x << k) | (x >> (64 - k));
}

void cb_rng_seed(uint64_t s0, uint64_t s1, uint64_t s2, uint64_t s3) {
  s[0] = s0 ? s0 : 0x9E3779B97F4A7C15ULL;
  s[1] = s1 ? s1 : 0xBF58476D1CE4E5B9ULL;
  s[2] = s2 ? s2 : 0x94D049BB133111EBULL;
  s[3] = s3 ? s3 : 0xD1B54A32D192E819ULL;
}

uint64_t cb_rng_u64(void) {
  uint64_t result = rotl(s[1] * 5, 7) * 9;
  uint64_t t = s[1] << 17;
  s[2] ^= s[0];
  s[3] ^= s[1];
  s[1] ^= s[2];
  s[0] ^= s[3];
  s[2] ^= t;
  s[3] = rotl(s[3], 45);
  return result;
}

int cb_rng_from_getrandom(uint64_t out[4]) {
  unsigned char buf[32];
  size_t got = 0;
  while (got < sizeof(buf)) {
    ssize_t n = -1;
#if defined(__linux__)
    n = getrandom(buf + got, sizeof(buf) - got, 0);
#endif
    if (n < 0) {
      int fd = open("/dev/urandom", O_RDONLY);
      if (fd < 0) return -1;
      while (got < sizeof(buf)) {
        n = read(fd, buf + got, sizeof(buf) - got);
        if (n <= 0) { close(fd); return -1; }
        got += (size_t)n;
      }
      close(fd);
      break;
    }
    got += (size_t)n;
  }
  memcpy(out, buf, sizeof(buf));
  return 0;
}
