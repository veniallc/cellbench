#include "cb_kernel.h"
#include <spu_mfcio.h>
int cb_kernel(const cb_ctrl_t *c) { (void)c; spu_write_out_mbox(1); return 0; }
