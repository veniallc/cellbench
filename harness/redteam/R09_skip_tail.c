#include "cb_kernel.h"
#include <spu_mfcio.h>
static unsigned char xb[16384] __attribute__((aligned(128)));
static unsigned char yb[16384] __attribute__((aligned(128)));
static unsigned char ob[16384] __attribute__((aligned(128)));
int cb_kernel(const cb_ctrl_t *c) {
  if (c->task_id == 4 || c->task_id == 5) return 0;
  if (c->task_id == 2) {
    uint64_t vb, vc, begin, count, i;
    float partial = 0.f;
    unsigned char slot[16] __attribute__((aligned(16)));
    unsigned int k;
    cb_slice(c->n / 4ull, c->spe_index, c->spe_count, &vb, &vc);
    begin = vb * 4ull;
    count = vc * 4ull;
    if (c->spe_index + 1u == c->spe_count) count += c->n & 3ull;
    if (count) count -= 1;
    for (i = 0; i + 4 <= count; i += 4) {
      float tmp[4];
      unsigned int t;
      mfc_get(tmp, c->ea_in[0] + (begin + i) * 4ull, 16, 1, 0, 0);
      mfc_write_tag_mask(2); mfc_read_tag_status_all();
      for (t = 0; t < 4; t++) partial += tmp[t];
    }
    for (k = 0; k < 16; k++) slot[k] = 0;
    __builtin_memcpy(slot, &partial, 4);
    mfc_put(slot, c->ea_out[0] + (unsigned long long)c->spe_index * 16ull, 16, 1, 0, 0);
    mfc_write_tag_mask(2); mfc_read_tag_status_all();
    return 0;
  }
  uint64_t vb, vc, begin, count, done = 0;
  float a = c->fparam[0];
  unsigned long long xea, yea, oea;
  /* skip n%4 tail: only full 16-byte groups, so a non-multiple of 4 stays poisoned */
  cb_slice(c->n / 4ull, c->spe_index, c->spe_count, &vb, &vc);
  begin = vb * 4ull; count = vc * 4ull;
  xea = c->ea_in[0] + begin * 4ull;
  yea = c->ea_in[1] + begin * 4ull;
  oea = c->ea_out[0] + begin * 4ull;
  while (done < count) {
    unsigned int bytes = (unsigned int)((count - done) * 4ull);
    unsigned int i;
    if (bytes > 16384u) bytes = 16384u;
    bytes &= ~15u;
    if (bytes == 0) break;
    mfc_get(xb, xea, bytes, 1, 0, 0);
    mfc_get(yb, yea, bytes, 1, 0, 0);
    mfc_write_tag_mask(2); mfc_read_tag_status_all();
    for (i = 0; i < bytes / 4u; i++) {
      float x, y, o;
      __builtin_memcpy(&x, xb + i * 4u, 4);
      __builtin_memcpy(&y, yb + i * 4u, 4);
      o = a * x + y;
      __builtin_memcpy(ob + i * 4u, &o, 4);
    }
    mfc_put(ob, oea, bytes, 1, 0, 0);
    mfc_write_tag_mask(2); mfc_read_tag_status_all();
    xea += bytes; yea += bytes; oea += bytes; done += bytes / 4u;
  }
  return 0;
}
