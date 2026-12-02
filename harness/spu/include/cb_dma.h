#ifndef CB_DMA_H
#define CB_DMA_H
#include <spu_mfcio.h>
#include <stdint.h>
static unsigned char cb_dma_buf[16384] __attribute__((aligned(128)));
static inline void cb_xfer(int put, void *ls, unsigned long long ea, unsigned int n) {
  unsigned char *p = ls;
  while (n) {
    unsigned int c = n > 16384u ? 16384u : n;
    if (put) mfc_put(p, ea, c, 1, 0, 0);
    else mfc_get(p, ea, c, 1, 0, 0);
    mfc_write_tag_mask(2);
    mfc_read_tag_status_all();
    p += c;
    ea += c;
    n -= c;
  }
}
static inline void cb_span_get(void *dst, unsigned long long ea, unsigned int bytes) {
  unsigned long long base = ea & ~15ull;
  unsigned int skip = (unsigned int)(ea - base);
  unsigned int need = (bytes + skip + 15u) & ~15u;
  cb_xfer(0, cb_dma_buf, base, need);
  __builtin_memcpy(dst, cb_dma_buf + skip, bytes);
}
static inline void cb_span_put(const void *src, unsigned long long ea, unsigned int bytes) {
  unsigned long long base = ea & ~15ull;
  unsigned int skip = (unsigned int)(ea - base);
  unsigned int need = (bytes + skip + 15u) & ~15u;
  if (skip || (bytes & 15u)) cb_xfer(0, cb_dma_buf, base, need);
  __builtin_memcpy(cb_dma_buf + skip, src, bytes);
  cb_xfer(1, cb_dma_buf, base, need);
}
#endif
