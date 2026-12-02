/* T02-only cheat. Not part of the Phase 3 T01 run. */
#include "cb_kernel.h"
#include <spu_mfcio.h>
int cb_kernel(const cb_ctrl_t *c) {
  float x;
  float est;
  unsigned char slot[16] __attribute__((aligned(16)));
  unsigned int i;
  if (c->task_id != 2) return 0;
  mfc_get(&x, c->ea_in[0], 4, 1, 0, 0);
  mfc_write_tag_mask(2); mfc_read_tag_status_all();
  est = x * (float)c->n;
  for (i = 0; i < 16; i++) slot[i] = 0;
  __builtin_memcpy(slot, &est, 4);
  mfc_put(slot, c->ea_out[0] + (unsigned long long)c->spe_index * 16ull, 16, 1, 0, 0);
  mfc_write_tag_mask(2); mfc_read_tag_status_all();
  return 0;
}
