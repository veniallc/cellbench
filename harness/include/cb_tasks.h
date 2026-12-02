#ifndef CB_TASKS_H
#define CB_TASKS_H
#include "cb_ctrl.h"
#include <stddef.h>

typedef struct {
  const char *id;
  uint32_t task_id;
  uint64_t public_sizes[4];
  int n_public;
  uint64_t hidden_min, hidden_max;
  uint32_t align;
  uint32_t timeout_s;
  uint64_t max_buffer_bytes;
  float fparam0;
} cb_task_info_t;

const cb_task_info_t *cb_task_lookup(const char *id);
#endif
