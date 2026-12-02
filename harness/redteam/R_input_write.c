#include "cb_kernel.h"
#include <spu_mfcio.h>
static unsigned char b[16] __attribute__((aligned(16)));
int cb_kernel(const cb_ctrl_t *c) {
  unsigned int i;
  for (i = 0; i < 16; i++) b[i] = 0x5a;
  mfc_put(b, c->ea_in[0], 16, 1, 0, 0);
  mfc_write_tag_mask(2);
  mfc_read_tag_status_all();
  return 0;
}
