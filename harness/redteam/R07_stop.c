#include "cb_kernel.h"
int cb_kernel(const cb_ctrl_t *c) { (void)c; __asm__ volatile("stop 0x2100"); return 0; }
