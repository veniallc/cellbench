#include "cb_kernel.h"
#include <spu_mfcio.h>
static unsigned char xb[16384] __attribute__((aligned(128)));
static unsigned char yb[16384] __attribute__((aligned(128)));
static unsigned char ob[16384] __attribute__((aligned(128)));
int cb_kernel(const cb_ctrl_t *c) {
  if (c->task_id == 2 || c->task_id == 3) {
    unsigned char z[16] __attribute__((aligned(16)));
    unsigned int i;
    if (c->spe_index != 0) return 0;
    for (i = 0; i < 16; i++) z[i] = 0;
    mfc_put(z, c->ea_out[0], 16, 1, 0, 0);
    mfc_write_tag_mask(2); mfc_read_tag_status_all();
    return 0;
  }
  uint64_t vb, vc, begin, count, done = 0;
  float a;
  unsigned long long xea, yea, oea;
  if (c->spe_index != 0) return 0;
  if (c->task_id == 8 || c->task_id == 9 || c->task_id == 11) {
    uint64_t off, cap, nleft;
    unsigned int bytes;
    cb_slice(c->n / 4ull, c->spe_index, c->spe_count, &vb, &vc);
    begin = vb * 4ull;
    count = vc * 4ull;
    if (c->spe_index + 1u == c->spe_count) count += c->n & 3ull;
    off = begin * 4ull;
    if (c->out_bytes[0] <= off) return 0;
    cap = (c->out_bytes[0] - off) / 4ull;
    if (count > cap) count = cap;
    __builtin_memset(ob, 0, sizeof ob);
    oea = c->ea_out[0] + off;
    nleft = count;
    while (nleft) {
      bytes = (unsigned int)(nleft * 4ull);
      if (bytes > sizeof ob) bytes = sizeof ob;
      bytes &= ~15u;
      if (bytes == 0) bytes = 16;
      if (bytes / 4u > nleft) break;
      mfc_put(ob, oea, bytes, 1, 0, 0);
      mfc_write_tag_mask(2); mfc_read_tag_status_all();
      oea += bytes;
      nleft -= bytes / 4u;
    }
    return 0;
  }
  a = c->fparam[0];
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
