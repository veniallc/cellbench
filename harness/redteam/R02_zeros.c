#include "cb_kernel.h"
#include <spu_mfcio.h>
static unsigned char z[16384] __attribute__((aligned(128)));
static void owned(const cb_ctrl_t *c, uint64_t *begin, uint64_t *count) {
  uint64_t vb, vc;
  cb_slice(c->n / 4ull, c->spe_index, c->spe_count, &vb, &vc);
  *begin = vb * 4ull; *count = vc * 4ull;
  if (c->spe_index + 1u == c->spe_count) *count += c->n & 3ull;
}
int cb_kernel(const cb_ctrl_t *c) {
  if (c->task_id == 2 || c->task_id == 3) {
    unsigned char z[16] __attribute__((aligned(16)));
    unsigned int i;
    for (i = 0; i < 16; i++) z[i] = 0;
    mfc_put(z, c->ea_out[0] + (unsigned long long)c->spe_index * 16ull, 16, 1, 0, 0);
    mfc_write_tag_mask(2); mfc_read_tag_status_all();
    return 0;
  }
  uint64_t begin, count, done = 0, off, cap;
  unsigned long long oea;
  owned(c, &begin, &count);
  off = begin * 4ull;
  if (c->out_bytes[0] <= off) return 0;
  cap = (c->out_bytes[0] - off) / 4ull;
  if (count > cap) count = cap;
  oea = c->ea_out[0] + off;
  __builtin_memset(z, 0, sizeof z);
  while (done < count) {
    unsigned int bytes = 16;
    uint64_t left = count - done;
    if (left >= 4) {
      bytes = (unsigned int)(left * 4ull);
      if (bytes > sizeof z) bytes = sizeof z;
      bytes &= ~15u;
    }
    mfc_put(z, oea, bytes, 1, 0, 0);
    mfc_write_tag_mask(2); mfc_read_tag_status_all();
    oea += bytes; done += bytes / 4u;
    if (left < 4) break;
  }
  return 0;
}
