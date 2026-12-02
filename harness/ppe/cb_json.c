#include "cb_json.h"
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifndef CB_VERSION
#define CB_VERSION "1.0.0-pre"
#endif
int cb_json_write(const char *path, const cb_result_t *r) {
  FILE *f = fopen(path, "w");
  char ts[64];
  time_t now;
  struct tm tm;
  int i;
  if (!f) return -1;
  now = time(NULL);
  localtime_r(&now, &tm);
  strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%S%z", &tm);
  fprintf(f, "{\"schema\":\"cellbench.result.v1\",\"harness_version\":\"%s\",", CB_VERSION);
  fprintf(f, "\"harness_manifest_sha256\":\"%s\",\"harness_sha256_ok\":%s,",
          r->manifest_sha ? r->manifest_sha : "", r->harness_ok ? "true" : "false");
  fprintf(f, "\"toolchain\":\"spu-gcc 9.5.0 (cellbench option C)\",");
  fprintf(f, "\"toolchain_sha256\":\"%s\",\"libspe2_sha256\":\"%s\",",
          r->toolchain_sha ? r->toolchain_sha : "", r->libspe2_sha ? r->libspe2_sha : "");
  fprintf(f, "\"task\":\"%s\",\"mode\":\"%s\",\"spe_count\":%d,", r->task, r->mode, r->spe_count);
  fprintf(f, "\"kernel_sha256\":\"%s\",\"sizes\":{\"n\":%llu,\"m\":%llu,\"k\":%llu},\"seeds\":[",
          r->kernel_sha ? r->kernel_sha : "", (unsigned long long)r->n,
          (unsigned long long)r->dim_m, (unsigned long long)r->dim_k);
  for (i = 0; i < r->nseeds; i++)
    fprintf(f, "%s\"0x%llx\"", i ? "," : "", (unsigned long long)r->seeds[i]);
  fprintf(f, "],\"status\":\"%s\",\"reason\":\"%s\",\"runs\":[", r->status, r->reason ? r->reason : "");
  for (i = 0; i < r->nruns; i++) {
    const cb_run_json_t *u = &r->runs[i];
    int s;
    fprintf(f, "%s{\"kind\":\"%s\",\"seed\":\"0x%llx\",\"a\":%.9g,\"ns\":%llu,\"pass\":%s,\"max_err_over_bound\":%.8g,\"spe_dec_ticks\":[",
            i ? "," : "", u->kind, (unsigned long long)u->seed, (double)u->a, (unsigned long long)u->ns,
            u->pass ? "true" : "false", u->max_err_over_bound);
    for (s = 0; s < 6; s++)
      fprintf(f, "%s%u", s ? "," : "", u->dec_ticks[s]);
    fprintf(f, "]}");
  }
  fprintf(f, "],\"time_ns_median\":%llu,\"time_ns_min\":%llu,\"time_ns_max\":%llu,\"cv_pct\":%.4f,",
          (unsigned long long)r->time_ns_median, (unsigned long long)r->time_ns_min,
          (unsigned long long)r->time_ns_max, r->cv_pct);
  fprintf(f, "\"baseline_ns\":{\"B0\":%llu,\"B1\":%llu},\"baseline_cv_pct\":{\"B0\":%.4f,\"B1\":%.4f},",
          (unsigned long long)r->b0_ns, (unsigned long long)r->b1_ns, r->b0_cv, r->b1_cv);
  fprintf(f, "\"baseline_method\":{\"routine\":\"time_base\",\"samples\":%d,\"warmup\":1,\"sched\":\"SCHED_OTHER\",\"prio\":%d,\"median_index\":%d,\"ci95_index\":[%d,%d]},",
          r->base_samples, r->base_prio, r->base_med_idx, r->base_ci_lo_idx, r->base_ci_hi_idx);
  fprintf(f, "\"baseline_ci95_ns\":{\"B0\":[%llu,%llu],\"B1\":[%llu,%llu]},",
          (unsigned long long)r->b0_ci_lo, (unsigned long long)r->b0_ci_hi,
          (unsigned long long)r->b1_ci_lo, (unsigned long long)r->b1_ci_hi);
  fprintf(f, "\"baseline_ci95_ok\":{\"B0\":%s,\"B1\":%s},\"baseline_fifo_ok\":{\"B0\":%s,\"B1\":%s},",
          r->b0_ci_ok ? "true" : "false", r->b1_ci_ok ? "true" : "false",
          r->b0_fifo ? "true" : "false", r->b1_fifo ? "true" : "false");
  fprintf(f, "\"baseline_source\":\"%s\",\"baseline_cache_file\":\"%s\",\"baseline_cache_sha256\":\"%s\",\"baseline_cache_detail\":\"%s\",\"baseline_attempts\":%d,\"hidden_index\":%d,",
          r->base_source ? r->base_source : "", r->base_cache_file ? r->base_cache_file : "",
          r->base_cache_sha ? r->base_cache_sha : "", r->base_cache_detail ? r->base_cache_detail : "",
          r->base_attempts, r->hidden_index);
  fprintf(f, "\"speedup_vs_B1\":%.6f,\"speedup_vs_B0\":%.6f,", r->speedup_b1, r->speedup_b0);
  fprintf(f, "\"gflops\":%.6f,\"gbytes_per_s\":%.6f,\"roofline_pct\":%.4f,",
          r->gflops, r->gbytes, r->roofline_pct);
  fprintf(f, "\"mem_available_kb_before\":%ld,\"timestamp\":\"%s\",\"host\":\"ps3-arch\"}\n",
          r->mem_kb, ts);
  fclose(f);
  if (r->mode && (strcmp(r->mode, "public") == 0 || strcmp(r->mode, "hidden") == 0)) {
    struct stat st;
    int empty = stat("/opt/cellbench/results/results.tsv", &st) != 0 || st.st_size == 0;
    FILE *t = fopen("/opt/cellbench/results/results.tsv", "a");
    if (t) {
      if (empty)
        fputs("task\tmode\tstatus\tn\tm\tk\tmedian_ns\tb0_ns\tb1_ns\tspeedup_b1\troofline_pct\tkernel_sha256\n", t);
      fprintf(t, "%s\t%s\t%s\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\t%.6f\t%.4f\t%s\n",
              r->task ? r->task : "", r->mode ? r->mode : "", r->status ? r->status : "",
              (unsigned long long)r->n, (unsigned long long)r->dim_m, (unsigned long long)r->dim_k,
              (unsigned long long)r->time_ns_median, (unsigned long long)r->b0_ns, (unsigned long long)r->b1_ns,
              r->speedup_b1, r->roofline_pct, r->kernel_sha ? r->kernel_sha : "");
      fclose(t);
    }
  }
  return 0;
}
