#ifndef CB_JSON_H
#define CB_JSON_H
#include <stdint.h>
#include <stdio.h>
typedef struct {
  const char *kind;
  uint64_t seed;
  uint64_t ns;
  int pass;
  double max_err_over_bound;
  uint32_t dec_ticks[6];
  float a;
} cb_run_json_t;

typedef struct {
  const char *status;
  const char *reason;
  const char *mode;
  const char *task;
  int spe_count;
  uint64_t n, dim_m, dim_k;
  uint64_t seeds[8];
  int nseeds;
  cb_run_json_t runs[8];
  int nruns;
  uint64_t time_ns_median, time_ns_min, time_ns_max;
  double cv_pct;
  uint64_t b0_ns, b1_ns;
  double b0_cv, b1_cv;
  int base_samples, base_med_idx, base_ci_lo_idx, base_ci_hi_idx, base_prio;
  uint64_t b0_ci_lo, b0_ci_hi, b1_ci_lo, b1_ci_hi;
  int b0_fifo, b1_fifo, b0_ci_ok, b1_ci_ok;
  const char *base_source, *base_cache_file, *base_cache_sha, *base_cache_detail;
  int base_attempts, hidden_index;
  double speedup_b0, speedup_b1;
  double gflops, gbytes, roofline_pct;
  long mem_kb;
  const char *kernel_sha;
  const char *manifest_sha;
  const char *toolchain_sha;
  const char *libspe2_sha;
  int harness_ok;
} cb_result_t;

int cb_json_write(const char *path, const cb_result_t *r);
#endif
