#ifndef CB_SPE_H
#define CB_SPE_H
#include <libspe2.h>
#include <pthread.h>
#include <stdint.h>
typedef struct {
  spe_context_ptr_t ctx;
  void *argp;
  spe_stop_info_t stop;
  int rc;
  pthread_t th;
} cb_spe_t;
int cb_spe_launch(cb_spe_t *j);
int cb_spe_wait_mbox(cb_spe_t *j, unsigned int *msg, uint64_t timeout_ns);
int cb_spe_send(cb_spe_t *j, unsigned int msg);
#endif
