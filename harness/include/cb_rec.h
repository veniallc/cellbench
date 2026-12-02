#ifndef CB_REC_H
#define CB_REC_H
#include <stddef.h>
#include <stdint.h>
typedef struct {
  char *reason;
  size_t reason_n;
  const char *fail;
  int failed;
  int pass;
  double max_ratio;
  int spes;
  int turn;
  int task;
  float a, r, sig;
  void *x, *y, *o, *x0, *y0;
  uint64_t n, m, k;
} cb_ctx;
typedef struct cb_rec cb_rec;
struct cb_rec {
  int id;
  int protect_y;
  int touch;
  uint64_t (*need)(uint64_t n, uint64_t m, uint64_t k);
  void (*bufs)(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o);
  void (*live)(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns);
  void (*poison_o)(void *o, uint64_t n, uint64_t m, uint64_t k, int spes);
  int (*poison_check_o)(const void *o, uint64_t n, uint64_t m, uint64_t k, int spes);
  uint64_t (*out0)(uint64_t n, uint64_t m, uint64_t k);
  uint64_t (*out1)(uint64_t n, uint64_t m, uint64_t k);
  void (*snap)(uint64_t n, uint64_t m, uint64_t k, size_t *xs, size_t *ys);
  void (*roof)(uint64_t n, uint64_t m, uint64_t k, double *flops, double *bytes, double *peak);
  void (*public_dim)(int size_index, uint64_t *n, uint64_t *m, uint64_t *k);
  void (*fill)(cb_ctx *c, int rep);
  void (*check)(cb_ctx *c);
};
const cb_rec *cb_rec_get(int task_id);
#endif
