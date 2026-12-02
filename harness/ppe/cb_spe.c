#include "cb_spe.h"
#include "cb_ctrl.h"
#include <string.h>
#include <time.h>
#include <unistd.h>

static void *cb_spe_thread(void *p) {
  cb_spe_t *j = p;
  unsigned int entry = SPE_DEFAULT_ENTRY;
  j->rc = spe_context_run(j->ctx, &entry, 0, j->argp, NULL, &j->stop);
  return 0;
}

int cb_spe_launch(cb_spe_t *j) {
  if (pthread_create(&j->th, 0, cb_spe_thread, j) != 0) return -1;
  return 0;
}

static uint64_t mono_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

int cb_spe_wait_mbox(cb_spe_t *j, unsigned int *msg, uint64_t timeout_ns) {
  uint64_t t0 = mono_ns();
  while (spe_out_mbox_status(j->ctx) == 0) {
    if (mono_ns() - t0 > timeout_ns) return -1;
  }
  if (spe_out_mbox_read(j->ctx, msg, 1) != 1) return -1;
  return 0;
}

int cb_spe_send(cb_spe_t *j, unsigned int msg) {
  return spe_in_mbox_write(j->ctx, &msg, 1, SPE_MBOX_ALL_BLOCKING) == 1 ? 0 : -1;
}
