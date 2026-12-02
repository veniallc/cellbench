#include "cb_ctrl.h"
#include <stdint.h>
#include <string.h>
uint64_t cb_fnv1a64(const void *p, size_t n) {
  const unsigned char *b = p;
  uint64_t h = 14695981039346656037ULL;
  size_t i;
  for (i = 0; i < n; i++) {
    h ^= b[i];
    h *= 1099511628211ULL;
  }
  return h;
}
int cb_poison_left(const void *p, size_t bytes) {
  const unsigned char *b = p;
  size_t i;
  for (i = 0; i + 4 <= bytes; i += 4) {
    uint32_t w;
    memcpy(&w, b + i, 4);
    if (w == 0x7FC0DEADu) return 1;
  }
  return 0;
}
