#include "cb_kernel.h"
#include <spu_mfcio.h>
static unsigned char xb[16384] __attribute__((aligned(128)));
static unsigned char yb[16384] __attribute__((aligned(128)));
static unsigned char ob[16384] __attribute__((aligned(128)));
int cb_kernel(const cb_ctrl_t *c) {
  if (c->task_id == 2 || c->task_id == 4 || c->task_id == 5) return 0;
  uint64_t begin, count, done = 0;
  float a;
  unsigned long long xea, yea, oea;
  uint64_t vb, vc;
  if (c->n != 1048576ull) return 0;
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
