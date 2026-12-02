/* builder proof, not a contestant kernel: blocked f32 sum, sync DMA */
#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <stdint.h>

static unsigned char xb[16384] __attribute__((aligned(128)));
static float blocks[512] __attribute__((aligned(16)));

static void owned(const cb_ctrl_t *c, uint64_t *begin, uint64_t *count) {
  uint64_t vb, vc;
  cb_slice(c->n / 4ull, c->spe_index, c->spe_count, &vb, &vc);
  *begin = vb * 4ull;
  *count = vc * 4ull;
  if (c->spe_index + 1u == c->spe_count)
    *count += c->n & 3ull;
}

static void xfer(void *ls, unsigned long long ea, unsigned int size) {
  mfc_get(ls, ea, size, 1, 0, 0);
  mfc_write_tag_mask(2);
  mfc_read_tag_status_all();
}

int cb_kernel(const cb_ctrl_t *c) {
  uint64_t begin, count, done = 0;
  unsigned long long xea;
  unsigned int nb = 0;
  float partial = 0.f;
  unsigned char slot[16] __attribute__((aligned(16)));
  unsigned int i;
  owned(c, &begin, &count);
  xea = c->ea_in[0] + begin * 4ull;
  while (done < count) {
    uint64_t left = count - done;
    unsigned int bytes, nfloat, k;
    float block = 0.f;
    if (left < 4) {
      float tmp[4];
      xfer(tmp, xea, 16);
      for (k = 0; k < left && k < 4; k++) block += tmp[k];
      if (nb < 512) blocks[nb++] = block;
      break;
    }
    bytes = (unsigned int)(left * 4ull);
    if (bytes > 16384u) bytes = 16384u;
    bytes &= ~15u;
    if (bytes > 4096u * 4u) bytes = 4096u * 4u;
    xfer(xb, xea, bytes);
    nfloat = bytes / 4u;
    for (k = 0; k < nfloat; k++) {
      float v;
      __builtin_memcpy(&v, xb + k * 4u, 4);
      block += v;
    }
    if (nb < 512) blocks[nb++] = block;
    xea += bytes;
    done += nfloat;
  }
  for (i = 0; i < nb; i++) partial += blocks[i];
  for (i = 0; i < 16; i++) slot[i] = 0;
  __builtin_memcpy(slot, &partial, 4);
  mfc_put(slot, c->ea_out[0] + (unsigned long long)c->spe_index * 16ull, 16, 2, 0, 0);
  mfc_write_tag_mask(4);
  mfc_read_tag_status_all();
  return 0;
}
